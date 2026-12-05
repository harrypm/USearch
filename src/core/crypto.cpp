// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "crypto.h"

#include "monocypher.h"

#include <QFile>
#include <QRandomGenerator>

#include <cstring>
#include <vector>

namespace us {

namespace {

constexpr char kMagic[8] = {'U', 'S', 'D', 'B', 'E', 'N', 'C', '1'};
constexpr uint32_t kVersion = 1;
constexpr uint32_t kArgon2id = 2;
constexpr uint64_t kChunk = 1 << 20;

#pragma pack(push, 1)
struct Header {
    char magic[8];
    uint32_t version;
    uint32_t kdfAlgo;
    uint32_t memKiB;
    uint32_t passes;
    uint32_t lanes;
    uint32_t flags; // bit 0: a key file is part of the key
    uint8_t salt[16];
    uint8_t nonce[24];
    uint64_t plainSize;
    uint64_t chunkSize;
};
#pragma pack(pop)
static_assert(sizeof(Header) == 88, "header layout");

void randomBytes(uint8_t *out, size_t n)
{
    while (n > 0) {
        const quint32 v = QRandomGenerator::system()->generate(); // OS CSPRNG
        const size_t k = std::min<size_t>(4, n);
        std::memcpy(out, &v, k);
        out += k;
        n -= k;
    }
}

bool readHeader(const QByteArray &data, Header &h)
{
    if (data.size() < qsizetype(sizeof(Header)))
        return false;
    std::memcpy(&h, data.constData(), sizeof(Header));
    return std::memcmp(h.magic, kMagic, 8) == 0;
}

bool sane(const KdfParams &k)
{
    // Refuse settings a damaged header could use to exhaust memory or time.
    return k.memKiB >= 8 * k.lanes && k.memKiB <= 4u * 1024 * 1024 && k.passes >= 1 && k.passes <= 100
        && k.lanes >= 1 && k.lanes <= 64;
}

MasterKeyPtr derive(const QByteArray &password, const QByteArray &keyFile, const uint8_t salt[16],
                    const KdfParams &kdf)
{
    uint8_t parts[128];
    uint8_t composite[64];
    crypto_blake2b(parts, 64, reinterpret_cast<const uint8_t *>(password.constData()), size_t(password.size()));
    size_t n = 64;
    if (!keyFile.isEmpty()) {
        crypto_blake2b(parts + 64, 64, reinterpret_cast<const uint8_t *>(keyFile.constData()), size_t(keyFile.size()));
        n = 128;
    }
    crypto_blake2b(composite, 64, parts, n);
    crypto_wipe(parts, sizeof(parts));

    auto mk = std::make_shared<MasterKey>();
    std::memcpy(mk->salt.data(), salt, 16);
    mk->kdf = kdf;
    mk->usesKeyFile = !keyFile.isEmpty();
    std::vector<uint8_t> work(size_t(kdf.memKiB) * 1024);
    crypto_argon2_config cfg{CRYPTO_ARGON2_ID, kdf.memKiB, kdf.passes, kdf.lanes};
    crypto_argon2_inputs in{composite, mk->salt.data(), 64, 16};
    crypto_argon2(mk->key.data(), 32, work.data(), cfg, in, crypto_argon2_no_extras);
    crypto_wipe(composite, sizeof(composite));
    crypto_wipe(work.data(), work.size());
    return mk;
}

} // namespace

MasterKey::~MasterKey()
{
    crypto_wipe(key.data(), key.size());
}

void wipe(QByteArray &secret)
{
    if (!secret.isEmpty())
        crypto_wipe(secret.data(), size_t(secret.size()));
    secret.clear();
}

bool isEncryptedIndexFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray head = f.read(8);
    return head.size() == 8 && std::memcmp(head.constData(), kMagic, 8) == 0;
}

KdfParams kdfPreset(KdfStrength s)
{
    switch (s) {
    case KdfStrength::Fast:
        return KdfParams{32 * 1024, 3, 1};
    case KdfStrength::Strong:
        return KdfParams{512 * 1024, 6, 1};
    case KdfStrength::Standard:
        break;
    }
    return KdfParams{};
}

KdfStrength kdfStrengthOf(const KdfParams &k)
{
    for (KdfStrength s : {KdfStrength::Fast, KdfStrength::Standard, KdfStrength::Strong}) {
        const KdfParams p = kdfPreset(s);
        if (p.memKiB == k.memKiB && p.passes == k.passes && p.lanes == k.lanes)
            return s;
    }
    return KdfStrength::Standard;
}

MasterKeyPtr deriveNewMasterKey(const QByteArray &password, const QByteArray &keyFile, const KdfParams &kdf)
{
    uint8_t salt[16];
    randomBytes(salt, 16);
    return derive(password, keyFile, salt, kdf);
}

MasterKeyPtr deriveMasterKey(const QByteArray &password, const QByteArray &keyFile,
                             const QString &existingFile, QString *error)
{
    if (!existingFile.isEmpty() && isEncryptedIndexFile(existingFile)) {
        QFile f(existingFile);
        if (!f.open(QIODevice::ReadOnly)) {
            if (error)
                *error = f.errorString();
            return nullptr;
        }
        Header h;
        if (!readHeader(f.read(sizeof(Header)), h) || h.version != kVersion || h.kdfAlgo != kArgon2id) {
            if (error)
                *error = QStringLiteral("unknown encrypted index format");
            return nullptr;
        }
        const KdfParams kdf{h.memKiB, h.passes, h.lanes};
        if (!sane(kdf)) {
            if (error)
                *error = QStringLiteral("encrypted index header is damaged");
            return nullptr;
        }
        return derive(password, keyFile, h.salt, kdf);
    }
    return deriveNewMasterKey(password, keyFile);
}

QByteArray encryptBlob(const QByteArray &plain, const MasterKey &key)
{
    Header h{};
    std::memcpy(h.magic, kMagic, 8);
    h.version = kVersion;
    h.kdfAlgo = kArgon2id;
    h.memKiB = key.kdf.memKiB;
    h.passes = key.kdf.passes;
    h.lanes = key.kdf.lanes;
    h.flags = key.usesKeyFile ? 1 : 0;
    std::memcpy(h.salt, key.salt.data(), 16);
    randomBytes(h.nonce, 24); // fresh for every save
    h.plainSize = uint64_t(plain.size());
    h.chunkSize = kChunk;

    const uint64_t chunks = h.plainSize == 0 ? 1 : (h.plainSize + kChunk - 1) / kChunk;
    QByteArray out;
    out.resize(qsizetype(sizeof(Header) + h.plainSize + chunks * 16));
    std::memcpy(out.data(), &h, sizeof(Header));
    uint8_t ad[sizeof(Header) + 1];
    std::memcpy(ad, &h, sizeof(Header));

    crypto_aead_ctx ctx;
    crypto_aead_init_x(&ctx, key.key.data(), h.nonce);
    uint8_t *dst = reinterpret_cast<uint8_t *>(out.data()) + sizeof(Header);
    const uint8_t *src = reinterpret_cast<const uint8_t *>(plain.constData());
    for (uint64_t c = 0; c < chunks; ++c) {
        const uint64_t off = c * kChunk;
        const size_t len = size_t(std::min<uint64_t>(kChunk, h.plainSize - off));
        ad[sizeof(Header)] = (c + 1 == chunks) ? 1 : 0; // marks the last chunk
        crypto_aead_write(&ctx, dst, dst + len, ad, sizeof(ad), src + off, len);
        dst += len + 16;
    }
    crypto_wipe(&ctx, sizeof(ctx));
    return out;
}

bool decryptBlob(const QByteArray &file, const MasterKey &key, QByteArray *plain, QString *error)
{
    auto fail = [error](const char *e) {
        if (error)
            *error = QString::fromLatin1(e);
        return false;
    };
    Header h;
    if (!readHeader(file, h))
        return fail("not an encrypted index");
    if (h.version != kVersion || h.kdfAlgo != kArgon2id || h.chunkSize != kChunk)
        return fail("unknown encrypted index format");
    const uint64_t chunks = h.plainSize == 0 ? 1 : (h.plainSize + kChunk - 1) / kChunk;
    if (uint64_t(file.size()) != sizeof(Header) + h.plainSize + chunks * 16)
        return fail("encrypted index is truncated or damaged");
    if (std::memcmp(h.salt, key.salt.data(), 16) != 0)
        return fail("key was made for another file");

    QByteArray out;
    out.resize(qsizetype(h.plainSize));
    uint8_t ad[sizeof(Header) + 1];
    std::memcpy(ad, &h, sizeof(Header));
    crypto_aead_ctx ctx;
    crypto_aead_init_x(&ctx, key.key.data(), h.nonce);
    const uint8_t *src = reinterpret_cast<const uint8_t *>(file.constData()) + sizeof(Header);
    uint8_t *dst = reinterpret_cast<uint8_t *>(out.data());
    for (uint64_t c = 0; c < chunks; ++c) {
        const uint64_t off = c * kChunk;
        const size_t len = size_t(std::min<uint64_t>(kChunk, h.plainSize - off));
        ad[sizeof(Header)] = (c + 1 == chunks) ? 1 : 0;
        if (crypto_aead_read(&ctx, dst + off, src + len, ad, sizeof(ad), src, len) != 0) {
            crypto_wipe(&ctx, sizeof(ctx));
            wipe(out);
            return fail("wrong password / key file, or the index was tampered with");
        }
        src += len + 16;
    }
    crypto_wipe(&ctx, sizeof(ctx));
    *plain = std::move(out);
    return true;
}

bool verifyMasterKey(const QString &path, const MasterKey &key)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QByteArray data = f.readAll();
    QByteArray plain;
    const bool ok = decryptBlob(data, key, &plain, nullptr);
    wipe(plain);
    return ok;
}

QByteArray randomKeyFileData()
{
    QByteArray b(64, '\0');
    randomBytes(reinterpret_cast<uint8_t *>(b.data()), 64);
    return b;
}

bool shredFile(const QString &path)
{
    QFile f(path);
    if (!f.exists())
        return true;
    if (f.open(QIODevice::ReadWrite)) {
        const qint64 size = f.size();
        const QByteArray zeros(1 << 20, '\0');
        for (qint64 done = 0; done < size;) {
            const qint64 n = std::min<qint64>(zeros.size(), size - done);
            if (f.write(zeros.constData(), n) != n)
                break;
            done += n;
        }
        f.flush();
        f.close();
    }
    return QFile::remove(path);
}

} // namespace us

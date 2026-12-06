// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "crypto.h"

#include "monocypher.h"

#include <QFile>
#include <QRandomGenerator>

#include <cstring>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__)
#include <CommonCrypto/CommonCryptor.h>
#else
#include <openssl/evp.h>
#endif

namespace us {

namespace {

constexpr char kMagic[8] = {'U', 'S', 'D', 'B', 'E', 'N', 'C', '1'};
constexpr uint32_t kVersionXChaCha = 1; // XChaCha20-Poly1305
constexpr uint32_t kVersionAes = 2;     // AES-256-CTR + keyed BLAKE2b tag per chunk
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

// AES-256 block encryption (ECB, no padding) from the system crypto library.
// Counter mode is built on it below, the same on every platform.
class AesEcb {
public:
    explicit AesEcb(const uint8_t key[32])
    {
#if defined(_WIN32)
        if (BCryptOpenAlgorithmProvider(&m_alg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0)
            return;
        if (BCryptSetProperty(m_alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB,
                              sizeof(BCRYPT_CHAIN_MODE_ECB), 0) != 0)
            return;
        m_ok = BCryptGenerateSymmetricKey(m_alg, &m_key, nullptr, 0, (PUCHAR)key, 32, 0) == 0;
#elif defined(__APPLE__)
        m_ok = CCCryptorCreate(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, key, 32, nullptr, &m_ref)
            == kCCSuccess;
#else
        m_ctx = EVP_CIPHER_CTX_new();
        m_ok = m_ctx && EVP_EncryptInit_ex(m_ctx, EVP_aes_256_ecb(), nullptr, key, nullptr) == 1
            && EVP_CIPHER_CTX_set_padding(m_ctx, 0) == 1;
#endif
    }
    ~AesEcb()
    {
#if defined(_WIN32)
        if (m_key)
            BCryptDestroyKey(m_key);
        if (m_alg)
            BCryptCloseAlgorithmProvider(m_alg, 0);
#elif defined(__APPLE__)
        if (m_ref)
            CCCryptorRelease(m_ref);
#else
        if (m_ctx)
            EVP_CIPHER_CTX_free(m_ctx);
#endif
    }
    bool ok() const { return m_ok; }
    // in and out: whole 16-byte blocks.
    bool encrypt(const uint8_t *in, uint8_t *out, size_t bytes)
    {
        if (!m_ok)
            return false;
#if defined(_WIN32)
        ULONG done = 0;
        return BCryptEncrypt(m_key, (PUCHAR)in, ULONG(bytes), nullptr, nullptr, 0, out, ULONG(bytes), &done, 0) == 0
            && done == bytes;
#elif defined(__APPLE__)
        size_t done = 0;
        return CCCryptorUpdate(m_ref, in, bytes, out, bytes, &done) == kCCSuccess && done == bytes;
#else
        int done = 0;
        return EVP_EncryptUpdate(m_ctx, out, &done, in, int(bytes)) == 1 && size_t(done) == bytes;
#endif
    }

private:
    bool m_ok = false;
#if defined(_WIN32)
    BCRYPT_ALG_HANDLE m_alg = nullptr;
    BCRYPT_KEY_HANDLE m_key = nullptr;
#elif defined(__APPLE__)
    CCCryptorRef m_ref = nullptr;
#else
    EVP_CIPHER_CTX *m_ctx = nullptr;
#endif
};

// Adds n to a 128-bit big-endian counter.
void addToCounter(uint8_t ctr[16], uint64_t n)
{
    for (int i = 15; i >= 0 && n; --i) {
        const uint64_t sum = uint64_t(ctr[i]) + (n & 0xFF);
        ctr[i] = uint8_t(sum);
        n = (n >> 8) + (sum >> 8);
    }
}

// Separate keys for AES and the tag, both from the master key.
void aesSubkeys(const MasterKey &key, uint8_t enc[32], uint8_t mac[32])
{
    static const char kEnc[] = "USearch index AES-256 key";
    static const char kMac[] = "USearch index BLAKE2b tag key";
    crypto_blake2b_keyed(enc, 32, key.key.data(), 32, reinterpret_cast<const uint8_t *>(kEnc), sizeof(kEnc) - 1);
    crypto_blake2b_keyed(mac, 32, key.key.data(), 32, reinterpret_cast<const uint8_t *>(kMac), sizeof(kMac) - 1);
}

// 16-byte tag over header, chunk number, last-chunk flag and the encrypted chunk.
void aesTag(const uint8_t macKey[32], const uint8_t *header, size_t headerSize, uint64_t chunk, bool last,
            const uint8_t *cipher, size_t len, uint8_t tag[16])
{
    uint8_t meta[9];
    for (int i = 0; i < 8; ++i)
        meta[i] = uint8_t(chunk >> (8 * i));
    meta[8] = last ? 1 : 0;
    crypto_blake2b_ctx ctx;
    crypto_blake2b_keyed_init(&ctx, 16, macKey, 32);
    crypto_blake2b_update(&ctx, header, headerSize);
    crypto_blake2b_update(&ctx, meta, sizeof(meta));
    crypto_blake2b_update(&ctx, cipher, len);
    crypto_blake2b_final(&ctx, tag);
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

bool aes256Ctr(const uint8_t key[32], const uint8_t iv[16], uint64_t firstBlock, uint8_t *data, size_t len)
{
    AesEcb aes(key);
    if (!aes.ok())
        return false;
    uint8_t ctr[16];
    std::memcpy(ctr, iv, 16);
    addToCounter(ctr, firstBlock);
    constexpr size_t kBatch = 64 * 1024; // counters encrypted per call
    std::vector<uint8_t> counters(kBatch), stream(kBatch);
    for (size_t done = 0; done < len;) {
        const size_t n = std::min(kBatch, len - done);
        const size_t blocks = (n + 15) / 16;
        for (size_t b = 0; b < blocks; ++b) {
            std::memcpy(&counters[b * 16], ctr, 16);
            addToCounter(ctr, 1);
        }
        if (!aes.encrypt(counters.data(), stream.data(), blocks * 16))
            return false;
        for (size_t i = 0; i < n; ++i)
            data[done + i] ^= stream[i];
        done += n;
    }
    crypto_wipe(stream.data(), stream.size());
    return true;
}

Cipher cipherOfFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return Cipher::XChaCha20;
    Header h;
    if (readHeader(f.read(sizeof(Header)), h) && h.version == kVersionAes)
        return Cipher::Aes256;
    return Cipher::XChaCha20;
}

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
        if (!readHeader(f.read(sizeof(Header)), h) || (h.version != kVersionXChaCha && h.version != kVersionAes)
            || h.kdfAlgo != kArgon2id) {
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

QByteArray encryptBlob(const QByteArray &plain, const MasterKey &key, Cipher cipher)
{
    const bool aes = cipher == Cipher::Aes256;
    Header h{};
    std::memcpy(h.magic, kMagic, 8);
    h.version = aes ? kVersionAes : kVersionXChaCha;
    h.kdfAlgo = kArgon2id;
    h.memKiB = key.kdf.memKiB;
    h.passes = key.kdf.passes;
    h.lanes = key.kdf.lanes;
    h.flags = key.usesKeyFile ? 1 : 0;
    std::memcpy(h.salt, key.salt.data(), 16);
    randomBytes(h.nonce, 24); // fresh for every save (AES uses the first 16 bytes as its counter)
    h.plainSize = uint64_t(plain.size());
    h.chunkSize = kChunk;

    const uint64_t chunks = h.plainSize == 0 ? 1 : (h.plainSize + kChunk - 1) / kChunk;
    QByteArray out;
    out.resize(qsizetype(sizeof(Header) + h.plainSize + chunks * 16));
    std::memcpy(out.data(), &h, sizeof(Header));
    uint8_t *dst = reinterpret_cast<uint8_t *>(out.data()) + sizeof(Header);
    const uint8_t *src = reinterpret_cast<const uint8_t *>(plain.constData());

    if (aes) {
        uint8_t encKey[32], macKey[32];
        aesSubkeys(key, encKey, macKey);
        bool ok = true;
        for (uint64_t c = 0; c < chunks; ++c) {
            const uint64_t off = c * kChunk;
            const size_t len = size_t(std::min<uint64_t>(kChunk, h.plainSize - off));
            if (len)
                std::memcpy(dst, src + off, len);
            ok = ok && aes256Ctr(encKey, h.nonce, off / 16, dst, len);
            aesTag(macKey, reinterpret_cast<const uint8_t *>(&h), sizeof(Header), c, c + 1 == chunks, dst, len,
                   dst + len);
            dst += len + 16;
        }
        crypto_wipe(encKey, 32);
        crypto_wipe(macKey, 32);
        if (!ok) {
            wipe(out);
            return QByteArray(); // the system AES failed: nothing is written
        }
        return out;
    }

    uint8_t ad[sizeof(Header) + 1];
    std::memcpy(ad, &h, sizeof(Header));
    crypto_aead_ctx ctx;
    crypto_aead_init_x(&ctx, key.key.data(), h.nonce);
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
    if ((h.version != kVersionXChaCha && h.version != kVersionAes) || h.kdfAlgo != kArgon2id
        || h.chunkSize != kChunk)
        return fail("unknown encrypted index format");
    const uint64_t chunks = h.plainSize == 0 ? 1 : (h.plainSize + kChunk - 1) / kChunk;
    if (uint64_t(file.size()) != sizeof(Header) + h.plainSize + chunks * 16)
        return fail("encrypted index is truncated or damaged");
    if (std::memcmp(h.salt, key.salt.data(), 16) != 0)
        return fail("key was made for another file");

    QByteArray out;
    out.resize(qsizetype(h.plainSize));
    const uint8_t *src = reinterpret_cast<const uint8_t *>(file.constData()) + sizeof(Header);
    uint8_t *dst = reinterpret_cast<uint8_t *>(out.data());

    if (h.version == kVersionAes) {
        uint8_t encKey[32], macKey[32];
        aesSubkeys(key, encKey, macKey);
        const uint8_t *head = reinterpret_cast<const uint8_t *>(file.constData());
        bool ok = true;
        // Every tag is checked before anything is decrypted (encrypt-then-MAC).
        const uint8_t *p = src;
        for (uint64_t c = 0; c < chunks && ok; ++c) {
            const size_t len = size_t(std::min<uint64_t>(kChunk, h.plainSize - c * kChunk));
            uint8_t tag[16];
            aesTag(macKey, head, sizeof(Header), c, c + 1 == chunks, p, len, tag);
            ok = crypto_verify16(tag, p + len) == 0;
            p += len + 16;
        }
        if (!ok) {
            crypto_wipe(encKey, 32);
            crypto_wipe(macKey, 32);
            wipe(out);
            return fail("wrong password / key file, or the index was tampered with");
        }
        for (uint64_t c = 0; c < chunks && ok; ++c) {
            const uint64_t off = c * kChunk;
            const size_t len = size_t(std::min<uint64_t>(kChunk, h.plainSize - off));
            if (len)
                std::memcpy(dst + off, src, len);
            ok = aes256Ctr(encKey, h.nonce, off / 16, dst + off, len);
            src += len + 16;
        }
        crypto_wipe(encKey, 32);
        crypto_wipe(macKey, 32);
        if (!ok) {
            wipe(out);
            return fail("AES-256 is not available on this system");
        }
        *plain = std::move(out);
        return true;
    }

    uint8_t ad[sizeof(Header) + 1];
    std::memcpy(ad, &h, sizeof(Header));
    crypto_aead_ctx ctx;
    crypto_aead_init_x(&ctx, key.key.data(), h.nonce);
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

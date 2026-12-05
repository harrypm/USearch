// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "database.h"

#include <QFile>
#include <QSaveFile>

#include <cstring>

namespace us {

namespace {

constexpr char kMagic[8] = {'U', 'S', 'D', 'B', '\r', '\n', 0x1A, 0};
constexpr uint32_t kVersion = 2; // 2: flags field
constexpr uint64_t kFlagPartial = 1; // saved while the first scan was still running

struct Header {
    char magic[8];
    uint32_t version;
    uint32_t entrySize;
    uint64_t entries;
    uint64_t namesBytes;
    uint64_t foldedBytes;
    uint64_t roots;
    int64_t builtAtMs;
    uint64_t fileCount;
    uint64_t folderCount;
    char fingerprint[32];
    uint64_t flags;
};

template<typename T>
void putVec(QByteArray &out, const std::vector<T> &v)
{
    out.append(reinterpret_cast<const char *>(v.data()), qsizetype(v.size() * sizeof(T)));
}

template<typename T>
bool getVec(const char *&p, const char *end, std::vector<T> &v, uint64_t count)
{
    const uint64_t bytes = count * sizeof(T);
    if (uint64_t(end - p) < bytes)
        return false;
    v.resize(size_t(count));
    if (bytes)
        std::memcpy(v.data(), p, size_t(bytes));
    p += bytes;
    return true;
}

QByteArray serialize(const Index &ix, const QByteArray &fp)
{
    Header h{};
    std::memcpy(h.magic, kMagic, sizeof(kMagic));
    h.version = kVersion;
    h.entrySize = sizeof(Entry);
    h.entries = ix.entries.size();
    h.namesBytes = ix.names.size();
    h.foldedBytes = ix.folded.size();
    h.roots = ix.roots.size();
    h.builtAtMs = ix.builtAtMs;
    h.fileCount = ix.fileCount;
    h.folderCount = ix.folderCount;
    h.flags = ix.partial ? kFlagPartial : 0;
    std::memcpy(h.fingerprint, fp.constData(), size_t(std::min<qsizetype>(fp.size(), 32)));
    QByteArray out;
    out.reserve(qsizetype(sizeof(h) + h.entries * (sizeof(Entry) + 4) + h.namesBytes + h.foldedBytes + h.roots * 4));
    out.append(reinterpret_cast<const char *>(&h), sizeof(h));
    putVec(out, ix.entries);
    out.append(ix.names.data(), qsizetype(ix.names.size()));
    out.append(ix.folded.data(), qsizetype(ix.folded.size()));
    putVec(out, ix.byName);
    putVec(out, ix.roots);
    return out;
}

std::shared_ptr<Index> parse(const QByteArray &data, const QByteArray &fp, QString *error)
{
    auto fail = [error](const QString &e) -> std::shared_ptr<Index> {
        if (error)
            *error = e;
        return nullptr;
    };
    Header h{};
    if (data.size() < qsizetype(sizeof(h)))
        return fail(QStringLiteral("not an index file"));
    std::memcpy(&h, data.constData(), sizeof(h));
    if (std::memcmp(h.magic, kMagic, sizeof(kMagic)) != 0)
        return fail(QStringLiteral("not an index file"));
    if (h.version != kVersion || h.entrySize != sizeof(Entry))
        return fail(QStringLiteral("index file from another version"));
    if (!fp.isEmpty()) {
        char want[32] = {0};
        std::memcpy(want, fp.constData(), size_t(std::min<qsizetype>(fp.size(), 32)));
        if (std::memcmp(want, h.fingerprint, 32) != 0)
            return fail(QStringLiteral("index built with other settings"));
    }
    const uint64_t expect = sizeof(Header) + h.entries * sizeof(Entry) + h.namesBytes
        + h.foldedBytes + h.entries * 4 + h.roots * 4;
    if (uint64_t(data.size()) != expect || h.entries > 0xFFFFFFF0ULL)
        return fail(QStringLiteral("index file is damaged"));
    auto ix = std::make_shared<Index>();
    const char *p = data.constData() + sizeof(Header);
    const char *end = data.constData() + data.size();
    bool ok = getVec(p, end, ix->entries, h.entries);
    ix->names.assign(p, size_t(h.namesBytes));
    p += h.namesBytes;
    ix->folded.assign(p, size_t(h.foldedBytes));
    p += h.foldedBytes;
    ok = ok && getVec(p, end, ix->byName, h.entries);
    ok = ok && getVec(p, end, ix->roots, h.roots);
    if (!ok)
        return fail(QStringLiteral("index file is damaged"));
    // Bounds check so a damaged file can never index out of range.
    for (size_t i = 0; i < ix->entries.size(); ++i) {
        const Entry &e = ix->entries[i];
        if (uint64_t(e.nameOff) + e.nameLen > h.namesBytes
            || uint64_t(e.foldOff) + e.foldLen > h.foldedBytes
            || (e.parent != kNoParent && e.parent >= i))
            return fail(QStringLiteral("index file is damaged"));
    }
    for (uint32_t id : ix->byName) {
        if (id >= h.entries)
            return fail(QStringLiteral("index file is damaged"));
    }
    for (uint32_t id : ix->roots) {
        if (id >= h.entries)
            return fail(QStringLiteral("index file is damaged"));
    }
    ix->builtAtMs = h.builtAtMs;
    ix->fileCount = h.fileCount;
    ix->folderCount = h.folderCount;
    ix->partial = (h.flags & kFlagPartial) != 0;
    return ix;
}

} // namespace

bool saveIndex(const Index &ix, const QString &file, const QByteArray &fp, QString *error,
               const MasterKey *key)
{
    QByteArray data = serialize(ix, fp);
    if (key) {
        QByteArray enc = encryptBlob(data, *key);
        wipe(data); // no plain copy left behind in memory
        data = std::move(enc);
    }
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size()) {
        if (error)
            *error = f.errorString();
        f.cancelWriting();
        return false;
    }
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

std::shared_ptr<Index> loadIndex(const QString &file, const QByteArray &fp, QString *error,
                                 const MasterKey *key)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("no index file");
        return nullptr;
    }
    QByteArray data = f.readAll();
    f.close();
    if (data.startsWith("USDBENC1")) {
        if (!key) {
            if (error)
                *error = QStringLiteral("index is encrypted (locked)");
            return nullptr;
        }
        QByteArray plain;
        if (!decryptBlob(data, *key, &plain, error))
            return nullptr;
        auto ix = parse(plain, fp, error);
        wipe(plain);
        return ix;
    }
    return parse(data, fp, error);
}

} // namespace us

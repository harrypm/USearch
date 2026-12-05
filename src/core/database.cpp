// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "database.h"

#include <QFile>
#include <QSaveFile>

#include <cstring>

namespace us {

namespace {

constexpr char kMagic[8] = {'U', 'S', 'D', 'B', '\r', '\n', 0x1A, 0};
constexpr uint32_t kVersion = 1;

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
};

template<typename T>
bool writeVec(QSaveFile &f, const std::vector<T> &v)
{
    const qint64 bytes = qint64(v.size() * sizeof(T));
    return bytes == 0 || f.write(reinterpret_cast<const char *>(v.data()), bytes) == bytes;
}

template<typename T>
bool readVec(QFile &f, std::vector<T> &v, uint64_t count)
{
    v.resize(size_t(count));
    const qint64 bytes = qint64(count * sizeof(T));
    return bytes == 0 || f.read(reinterpret_cast<char *>(v.data()), bytes) == bytes;
}

} // namespace

bool saveIndex(const Index &ix, const QString &file, const QByteArray &fp, QString *error)
{
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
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
    std::memcpy(h.fingerprint, fp.constData(), size_t(std::min<qsizetype>(fp.size(), 32)));
    bool ok = f.write(reinterpret_cast<const char *>(&h), sizeof(h)) == qint64(sizeof(h));
    ok = ok && writeVec(f, ix.entries);
    ok = ok && f.write(ix.names.data(), qint64(ix.names.size())) == qint64(ix.names.size());
    ok = ok && f.write(ix.folded.data(), qint64(ix.folded.size())) == qint64(ix.folded.size());
    ok = ok && writeVec(f, ix.byName);
    ok = ok && writeVec(f, ix.roots);
    if (!ok) {
        f.cancelWriting();
        if (error)
            *error = f.errorString();
        return false;
    }
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

std::shared_ptr<Index> loadIndex(const QString &file, const QByteArray &fp, QString *error)
{
    auto fail = [error](const QString &e) -> std::shared_ptr<Index> {
        if (error)
            *error = e;
        return nullptr;
    };
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("no index file"));
    Header h{};
    if (f.read(reinterpret_cast<char *>(&h), sizeof(h)) != qint64(sizeof(h))
        || std::memcmp(h.magic, kMagic, sizeof(kMagic)) != 0)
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
    if (uint64_t(f.size()) != expect || h.entries > 0xFFFFFFF0ULL)
        return fail(QStringLiteral("index file is damaged"));
    auto ix = std::make_shared<Index>();
    bool ok = readVec(f, ix->entries, h.entries);
    ix->names.resize(size_t(h.namesBytes));
    ix->folded.resize(size_t(h.foldedBytes));
    ok = ok && f.read(ix->names.data(), qint64(h.namesBytes)) == qint64(h.namesBytes);
    ok = ok && f.read(ix->folded.data(), qint64(h.foldedBytes)) == qint64(h.foldedBytes);
    ok = ok && readVec(f, ix->byName, h.entries);
    ok = ok && readVec(f, ix->roots, h.roots);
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
    return ix;
}

} // namespace us

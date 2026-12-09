// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "database.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <cstdio>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace us {

// ---------------------------------------------------------------- MappedFile

struct MappedRegistry {
    static std::mutex &mutex()
    {
        static std::mutex m;
        return m;
    }
    static std::vector<MappedFile *> &live()
    {
        static std::vector<MappedFile *> v;
        return v;
    }
};

namespace {

QString canonical(const QString &path)
{
    QString p = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#if defined(_WIN32) || defined(__APPLE__)
    p = p.toLower();
#endif
    return p;
}

} // namespace

std::shared_ptr<MappedFile> MappedFile::open(const QString &path, QString *error)
{
    auto fail = [error](const QString &e) -> std::shared_ptr<MappedFile> {
        if (error)
            *error = e;
        return nullptr;
    };
    std::shared_ptr<MappedFile> m(new MappedFile);
    m->m_path = path;
#ifdef _WIN32
    const QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    // FILE_SHARE_DELETE: lets a new index file take this name while it is mapped.
    HANDLE f = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return fail(QStringLiteral("no index file"));
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(f, &size) || size.QuadPart <= 0) {
        CloseHandle(f);
        return fail(QStringLiteral("index file is empty"));
    }
    HANDLE section = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!section) {
        CloseHandle(f);
        return fail(QStringLiteral("cannot map the index file"));
    }
    const void *view = MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0);
    if (!view) {
        CloseHandle(section);
        CloseHandle(f);
        return fail(QStringLiteral("cannot map the index file"));
    }
    m->m_file = f;
    m->m_section = section;
    m->m_data = static_cast<const char *>(view);
    m->m_size = size_t(size.QuadPart);
#else
    const QByteArray native = QFile::encodeName(path);
    const int fd = ::open(native.constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return fail(QStringLiteral("no index file"));
    struct stat st {};
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        return fail(QStringLiteral("index file is empty"));
    }
    void *view = mmap(nullptr, size_t(st.st_size), PROT_READ, MAP_SHARED, fd, 0);
    ::close(fd); // the mapping keeps the file; renaming over it is fine on POSIX
    if (view == MAP_FAILED)
        return fail(QStringLiteral("cannot map the index file"));
    m->m_data = static_cast<const char *>(view);
    m->m_size = size_t(st.st_size);
#endif
    std::lock_guard<std::mutex> l(MappedRegistry::mutex());
    MappedRegistry::live().push_back(m.get());
    return m;
}

MappedFile::~MappedFile()
{
    {
        std::lock_guard<std::mutex> l(MappedRegistry::mutex());
        auto &v = MappedRegistry::live();
        v.erase(std::remove(v.begin(), v.end(), this), v.end());
    }
#ifdef _WIN32
    if (m_data)
        UnmapViewOfFile(m_data);
    if (m_section)
        CloseHandle(m_section);
    if (m_file)
        CloseHandle(m_file);
#else
    if (m_data)
        munmap(const_cast<char *>(m_data), m_size);
#endif
    if (m_retired) {
        // The moved-aside copy nobody reads any more.
        if (m_shred)
            shredFile(m_path);
        else
            QFile::remove(m_path);
    }
}

bool MappedFile::releasePath(const QString &path, bool shred)
{
#ifndef _WIN32
    if (!shred)
        return true; // POSIX: renaming over a mapped file is fine, the old one lives on unseen
#endif
    static std::atomic<int> counter{0};
    const QString want = canonical(path);
    std::lock_guard<std::mutex> l(MappedRegistry::mutex());
    for (MappedFile *m : MappedRegistry::live()) {
        if (m->m_retired || canonical(m->m_path) != want)
            continue;
        const QString aside = path + QStringLiteral(".old-%1-%2")
                                         .arg(QCoreApplication::applicationPid())
                                         .arg(++counter);
#ifdef _WIN32
        const QString from = QDir::toNativeSeparators(QFileInfo(m->m_path).absoluteFilePath());
        const QString to = QDir::toNativeSeparators(QFileInfo(aside).absoluteFilePath());
        if (!MoveFileExW(reinterpret_cast<LPCWSTR>(from.utf16()), reinterpret_cast<LPCWSTR>(to.utf16()), 0))
            return false;
#else
        if (::rename(QFile::encodeName(m->m_path).constData(), QFile::encodeName(aside).constData()) != 0)
            return false;
#endif
        m->m_path = aside;
        m->m_retired = true;
        m->m_shred = shred;
    }
    return true;
}

void MappedFile::removeLeftovers(const QString &path)
{
    const QFileInfo fi(path);
    QDir dir = fi.absoluteDir();
    const QStringList old = dir.entryList({fi.fileName() + QStringLiteral(".old-*")}, QDir::Files);
    for (const QString &name : old)
        QFile::remove(dir.filePath(name)); // fails harmlessly if another copy still reads it
}

// ---------------------------------------------------------------- file format

namespace {

constexpr char kMagic[8] = {'U', 'S', 'D', 'B', '\r', '\n', 0x1A, 0};
// 2: flags field. 3: every section starts on an 8-byte boundary, so the file can
// be read in place (memory-mapped).
constexpr uint32_t kVersion = 3;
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
static_assert(sizeof(Header) % 8 == 0, "sections must stay aligned");

uint64_t pad8(uint64_t n, uint32_t version)
{
    return version >= 3 ? (n + 7) & ~uint64_t(7) : n;
}

// Section offsets of a file with this header.
struct Layout {
    uint64_t entries, names, folded, byName, roots, end;
};

Layout layoutOf(const Header &h, uint32_t version)
{
    Layout L;
    L.entries = sizeof(Header);
    L.names = L.entries + h.entries * sizeof(Entry);
    L.folded = L.names + pad8(h.namesBytes, version);
    L.byName = L.folded + pad8(h.foldedBytes, version);
    L.roots = L.byName + pad8(h.entries * 4, version);
    L.end = L.roots + pad8(h.roots * 4, version);
    return L;
}

Header headerFor(const Index &ix, const QByteArray &fp, uint64_t entries, uint64_t namesBytes,
                 uint64_t foldedBytes)
{
    Header h{};
    std::memcpy(h.magic, kMagic, sizeof(kMagic));
    h.version = kVersion;
    h.entrySize = sizeof(Entry);
    h.entries = entries;
    h.namesBytes = namesBytes;
    h.foldedBytes = foldedBytes;
    h.roots = ix.roots.size();
    h.builtAtMs = ix.builtAtMs;
    h.fileCount = ix.fileCount;
    h.folderCount = ix.folderCount;
    h.flags = ix.partial ? kFlagPartial : 0;
    std::memcpy(h.fingerprint, fp.constData(), size_t(std::min<qsizetype>(fp.size(), 32)));
    return h;
}

// Writes the file in pieces (no full copy in memory). write(data, bytes) returns false on error.
// An index with live-update changes is compacted on the way: deleted entries are
// dropped, ids renumbered (parents still first) and names packed again.
template<typename Write>
bool writeIndex(const Index &ix, const QByteArray &fp, Write write)
{
    static const char zeros[8] = {0};
    auto pad = [&](uint64_t bytes) {
        const uint64_t p = pad8(bytes, kVersion) - bytes;
        return p == 0 || write(zeros, p);
    };
    auto section = [&](const void *data, uint64_t bytes) {
        return (bytes == 0 || write(static_cast<const char *>(data), bytes)) && pad(bytes);
    };
    const Entry *contiguous = ix.entries.contiguous();
    if (!ix.layered() && contiguous) {
        const Header h = headerFor(ix, fp, ix.entries.size(), ix.names.baseSize(), ix.folded.baseSize());
        return write(reinterpret_cast<const char *>(&h), sizeof(h))
            && section(contiguous, h.entries * sizeof(Entry))
            && section(ix.names.base(), h.namesBytes)
            && section(ix.folded.base(), h.foldedBytes)
            && section(ix.byName.data(), h.entries * 4)
            && section(ix.roots.data(), h.roots * 4);
    }

    const size_t n = ix.size();
    std::vector<uint32_t> remap(n, kNoParent);
    uint64_t live = 0, nameBytes = 0, foldBytes = 0;
    for (size_t i = 0; i < n; ++i) {
        const Entry &e = ix.entries[i];
        if (e.flags & kIsDeleted)
            continue;
        remap[i] = uint32_t(live++);
        nameBytes += e.nameLen;
        foldBytes += e.foldLen;
    }
    const Header h = headerFor(ix, fp, live, nameBytes, foldBytes);
    if (!write(reinterpret_cast<const char *>(&h), sizeof(h)))
        return false;

    std::vector<Entry> ebuf;
    ebuf.reserve(16384);
    auto flushEntries = [&] {
        const bool ok = ebuf.empty() || write(reinterpret_cast<const char *>(ebuf.data()), ebuf.size() * sizeof(Entry));
        ebuf.clear();
        return ok;
    };
    uint32_t nameOff = 0, foldOff = 0;
    for (size_t i = 0; i < n; ++i) {
        Entry e = ix.entries[i];
        if (e.flags & kIsDeleted)
            continue;
        e.parent = e.parent == kNoParent ? kNoParent : remap[e.parent];
        e.nameOff = nameOff;
        e.foldOff = foldOff;
        nameOff += e.nameLen;
        foldOff += e.foldLen;
        ebuf.push_back(e);
        if (ebuf.size() == ebuf.capacity() && !flushEntries())
            return false;
    }
    if (!flushEntries() || !pad(live * sizeof(Entry)))
        return false;

    std::string sbuf;
    sbuf.reserve(1 << 20);
    auto flushText = [&] {
        const bool ok = sbuf.empty() || write(sbuf.data(), sbuf.size());
        sbuf.clear();
        return ok;
    };
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t i = 0; i < n; ++i) {
            if (ix.entries[i].flags & kIsDeleted)
                continue;
            sbuf.append(pass == 0 ? ix.name(uint32_t(i)) : ix.foldedName(uint32_t(i)));
            if (sbuf.size() >= (1 << 20) && !flushText())
                return false;
        }
        if (!flushText() || !pad(pass == 0 ? nameBytes : foldBytes))
            return false;
    }

    std::vector<uint32_t> ibuf;
    ibuf.reserve(65536);
    bool ok = true;
    auto flushIds = [&] {
        ok = ok && (ibuf.empty() || write(reinterpret_cast<const char *>(ibuf.data()), ibuf.size() * 4));
        ibuf.clear();
        return ok;
    };
    ix.forEachByName([&](uint32_t id) {
        ibuf.push_back(remap[id]);
        if (ibuf.size() == ibuf.capacity())
            flushIds();
    });
    if (!flushIds() || !pad(live * 4))
        return false;
    for (uint32_t r : ix.roots)
        ibuf.push_back(remap[r]);
    return flushIds() && pad(h.roots * 4);
}

// Checks every offset so a damaged file can never index out of range.
bool inRange(const Index &ix)
{
    const uint64_t n = ix.entries.size();
    for (size_t i = 0; i < n; ++i) {
        const Entry &e = ix.entries[i];
        if (uint64_t(e.nameOff) + e.nameLen > ix.names.size()
            || uint64_t(e.foldOff) + e.foldLen > ix.folded.size()
            || (e.parent != kNoParent && e.parent >= i) || (e.flags & kIsDeleted))
            return false;
    }
    for (uint32_t id : ix.byName) {
        if (id >= n)
            return false;
    }
    for (uint32_t id : ix.roots) {
        if (id >= n)
            return false;
    }
    return true;
}

// data stays valid while mapped is alive (mapped null: data is copied).
std::shared_ptr<Index> parse(const char *data, size_t size, const QByteArray &fp, QString *error,
                             std::shared_ptr<const MappedFile> mapped)
{
    auto fail = [error](const QString &e) -> std::shared_ptr<Index> {
        if (error)
            *error = e;
        return nullptr;
    };
    Header h{};
    if (size < sizeof(h))
        return fail(QStringLiteral("not an index file"));
    std::memcpy(&h, data, sizeof(h));
    if (std::memcmp(h.magic, kMagic, sizeof(kMagic)) != 0)
        return fail(QStringLiteral("not an index file"));
    if ((h.version != 2 && h.version != 3) || h.entrySize != sizeof(Entry))
        return fail(QStringLiteral("index file from another version"));
    if (!fp.isEmpty()) {
        char want[32] = {0};
        std::memcpy(want, fp.constData(), size_t(std::min<qsizetype>(fp.size(), 32)));
        if (std::memcmp(want, h.fingerprint, 32) != 0)
            return fail(QStringLiteral("index built with other settings"));
    }
    if (h.entries > 0xFFFFFFF0ULL || h.namesBytes > (uint64_t(1) << 40) || h.foldedBytes > (uint64_t(1) << 40)
        || h.roots > h.entries)
        return fail(QStringLiteral("index file is damaged"));
    const Layout L = layoutOf(h, h.version);
    if (uint64_t(size) != L.end)
        return fail(QStringLiteral("index file is damaged"));
    // Older files are not aligned: copy them. (mapped stays alive until this function
    // returns either way, since data may point into it.)
    const bool inPlace = mapped && h.version >= 3;

    auto ix = std::make_shared<Index>();
    if (inPlace) {
        ix->entries.bindBase(reinterpret_cast<const Entry *>(data + L.entries), size_t(h.entries));
        ix->names.bindBase(data + L.names, size_t(h.namesBytes));
        ix->folded.bindBase(data + L.folded, size_t(h.foldedBytes));
        ix->byName.bind(reinterpret_cast<const uint32_t *>(data + L.byName), size_t(h.entries));
        ix->roots.bind(reinterpret_cast<const uint32_t *>(data + L.roots), size_t(h.roots));
        ix->mapped = std::move(mapped);
    } else {
        auto st = std::make_shared<IndexStorage>();
        st->entries.resize(size_t(h.entries));
        if (h.entries)
            std::memcpy(st->entries.data(), data + L.entries, size_t(h.entries * sizeof(Entry)));
        st->names.assign(data + L.names, size_t(h.namesBytes));
        st->folded.assign(data + L.folded, size_t(h.foldedBytes));
        st->byName.resize(size_t(h.entries));
        if (h.entries)
            std::memcpy(st->byName.data(), data + L.byName, size_t(h.entries * 4));
        st->roots.resize(size_t(h.roots));
        if (h.roots)
            std::memcpy(st->roots.data(), data + L.roots, size_t(h.roots * 4));
        ix->bindStorage(std::move(st));
    }
    if (!inRange(*ix))
        return fail(QStringLiteral("index file is damaged"));
    ix->builtAtMs = h.builtAtMs;
    ix->fileCount = h.fileCount;
    ix->folderCount = h.folderCount;
    ix->partial = (h.flags & kFlagPartial) != 0;
    return ix;
}

} // namespace

bool saveIndex(const Index &ix, const QString &file, const QByteArray &fp, QString *error,
               const MasterKey *key, Cipher cipher)
{
    auto failWith = [error](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly))
        return failWith(f.errorString());
    bool ok;
    if (key) {
        QByteArray plain;
        plain.reserve(qsizetype(sizeof(Header) + ix.dataBytes() + 64));
        writeIndex(ix, fp, [&plain](const char *d, uint64_t n) {
            plain.append(d, qsizetype(n));
            return true;
        });
        QByteArray enc = encryptBlob(plain, *key, cipher);
        wipe(plain); // no plain copy left behind in memory
        if (enc.isEmpty()) {
            f.cancelWriting();
            return failWith(QStringLiteral("encryption failed (AES-256 not available?)"));
        }
        ok = f.write(enc) == enc.size();
    } else {
        ok = writeIndex(ix, fp, [&f](const char *d, uint64_t n) { return f.write(d, qint64(n)) == qint64(n); });
    }
    if (!ok) {
        const QString e = f.errorString();
        f.cancelWriting();
        return failWith(e);
    }
    // A mapped copy of the old file (this process) must not block the rename. An
    // encrypted file replacing a plain one: the plain copy is overwritten once released.
    if (!MappedFile::releasePath(file, key != nullptr)) {
        f.cancelWriting();
        return failWith(QStringLiteral("the old index file is in use"));
    }
    if (!f.commit())
        return failWith(f.errorString());
    return true;
}

std::shared_ptr<Index> loadIndex(const QString &file, const QByteArray &fp, QString *error,
                                 const MasterKey *key, LoadMode mode)
{
    if (mode == LoadMode::Mapped && !isEncryptedIndexFile(file)) {
        QString mapError;
        if (auto m = MappedFile::open(file, &mapError)) {
            const char *data = m->data();
            const size_t size = m->size();
            return parse(data, size, fp, error, std::move(m));
        }
        if (!QFile::exists(file)) {
            if (error)
                *error = mapError;
            return nullptr;
        }
        // Mapping failed (unusual file system): read it into memory instead.
    }
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("no index file");
        return nullptr;
    }
    QByteArray data = f.readAll();
    f.close();
    if (data.startsWith("USDBENC")) {
        if (!key) {
            if (error)
                *error = QStringLiteral("index is encrypted (locked)");
            return nullptr;
        }
        QByteArray plain;
        if (!decryptBlob(data, *key, &plain, error))
            return nullptr;
        auto ix = parse(plain.constData(), size_t(plain.size()), fp, error, nullptr);
        wipe(plain);
        return ix;
    }
    return parse(data.constData(), size_t(data.size()), fp, error, nullptr);
}

} // namespace us

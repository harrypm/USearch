// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "scanner.h"

#include "ntfs_mft.h"
#include "platform.h"

#include <QFileInfo>

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace us {

bool wildcardMatch(std::string_view p, std::string_view t)
{
    size_t pi = 0, ti = 0, starP = std::string_view::npos, starT = 0;
    auto charLen = [](unsigned char c) -> size_t {
        if (c < 0x80)
            return 1;
        if ((c >> 5) == 0x6)
            return 2;
        if ((c >> 4) == 0xE)
            return 3;
        if ((c >> 3) == 0x1E)
            return 4;
        return 1;
    };
    while (ti < t.size()) {
        if (pi < p.size() && p[pi] == '*') {
            starP = pi++;
            starT = ti;
        } else if (pi < p.size() && p[pi] == '?') {
            ++pi;
            ti += charLen((unsigned char)t[ti]);
        } else if (pi < p.size() && p[pi] == t[ti]) {
            ++pi;
            ++ti;
        } else if (starP != std::string_view::npos) {
            pi = starP + 1;
            starT += charLen((unsigned char)t[starT]);
            ti = starT;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == '*')
        ++pi;
    return pi == p.size();
}

Scanner::Scanner(const IndexConfig &config, const std::atomic<bool> *cancel, Progress progress)
    : m_config(config)
    , m_cancel(cancel)
    , m_progress(std::move(progress))
{
    for (const QString &p : config.excludePaths) {
        if (p.trimmed().isEmpty())
            continue;
#if defined(_WIN32) || defined(__APPLE__)
        m_excludePaths.push_back(foldCase(normalizePath(p))); // case-insensitive file systems
#else
        m_excludePaths.push_back(normalizePath(p));
#endif
    }
    const std::vector<std::string> roots = config.nativeRoots();
    for (const std::string &r : roots) {
        for (const std::string &o : roots) {
            if (isInsidePath(r, o)) {
#if defined(_WIN32) || defined(__APPLE__)
                m_innerRoots.push_back(foldCase(r));
#else
                m_innerRoots.push_back(r);
#endif
                break;
            }
        }
    }
    for (const QString &n : config.excludeNames) {
        for (const QString &part : n.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            const QByteArray b = part.trimmed().toUtf8();
            if (!b.isEmpty())
                m_excludeNames.push_back(foldCase(std::string_view(b.constData(), size_t(b.size()))));
        }
    }
}

bool Scanner::hasExcludes() const
{
    return m_config.excludeHidden || !m_excludeNames.empty() || !m_excludePaths.empty() || !m_innerRoots.empty();
}

bool Scanner::isExcluded(const std::string &fullPath, const FsItem &item) const
{
    if (m_config.excludeHidden && item.hidden)
        return true;
    if (!m_excludeNames.empty()) {
        const std::string f = item.folded.empty() ? foldCase(item.name) : item.folded;
        for (const std::string &pat : m_excludeNames) {
            if (wildcardMatch(pat, f))
                return true;
        }
    }
    if (item.dir && (!m_excludePaths.empty() || !m_innerRoots.empty())) {
#if defined(_WIN32) || defined(__APPLE__)
        const std::string f = foldCase(fullPath);
#else
        const std::string &f = fullPath;
#endif
        for (const std::string &ex : m_excludePaths) {
            if (f == ex)
                return true;
        }
        for (const std::string &r : m_innerRoots) {
            if (f == r)
                return true; // indexed as its own root
        }
    }
    return false;
}

std::shared_ptr<Index> Scanner::scanAll()
{
    IndexBuilder b;
    m_mftRoots.clear();
    m_notes.clear();
    std::vector<std::string> roots = m_config.nativeRoots();
#ifdef _WIN32
    if (m_config.useNtfsMft) {
        // Master file table reads take seconds per drive: do them first so those
        // drives are searchable while the slow folder walks are still running.
        auto isNtfs = [](const std::string &r) {
            if (!isDriveRoot(r))
                return false;
            std::wstring w = toWide(r);
            if (w.empty() || w.back() != L'\\')
                w.push_back(L'\\');
            wchar_t fs[MAX_PATH + 1] = {};
            return GetVolumeInformationW(w.c_str(), nullptr, 0, nullptr, nullptr, nullptr, fs, MAX_PATH + 1)
                && std::wstring(fs) == L"NTFS";
        };
        std::stable_partition(roots.begin(), roots.end(), isNtfs);
    }
#endif
    std::vector<uint32_t> sorted; // every id so far, in name order
    size_t done = 0;
    auto rootFinished = [&] {
        ++done;
        if (cancelled())
            return;
        mergeByName(b.current(), sorted);
        if (m_rootDone && done < roots.size())
            m_rootDone(b.snapshot(sorted), done, roots.size());
    };
    for (const std::string &root : roots) {
        if (cancelled())
            return nullptr;
        FsItem st;
        const bool exists = statPath(root, st);
        const uint32_t rid = b.addRoot(root, exists ? st.mtime : 0);
        if (!exists) {
            m_notes.push_back(root + ": not found");
            rootFinished();
            continue;
        }
#ifdef _WIN32
        if (m_config.useNtfsMft && isDriveRoot(root)) {
            std::string why;
            const size_t before = b.count();
            if (MftReader::scanVolume(root, b, rid, *this, m_cancel, &why)) {
                m_mftRoots.push_back(root);
                m_notes.push_back(root + ": NTFS master file table, "
                                  + std::to_string(b.count() - before) + " entries");
                rootFinished();
                continue;
            }
            m_notes.push_back(root + ": folder walk (" + why + ")");
        } else {
            m_notes.push_back(root + ": folder walk");
        }
#else
        m_notes.push_back(root + ": folder walk");
#endif
        scanInto(b, rid, root);
        rootFinished();
    }
    if (cancelled())
        return nullptr;
    if (m_progress)
        m_progress(b.count(), std::string());
    mergeByName(b.current(), sorted);
    return b.finish(&sorted);
}

void Scanner::scanInto(IndexBuilder &b, uint32_t dirId, const std::string &path)
{
    // Phase 1: list folders on several threads (the disk and the OS cache do the
    // waiting, so this scales well on SSDs and network shares).
    // Phase 2: add everything to the builder on this thread, parents first.
    struct Node {
        std::string path;
        std::vector<FsItem> items;
        std::vector<std::pair<size_t, std::unique_ptr<Node>>> subs; // item index -> folder
    };
    auto root = std::make_unique<Node>();
    root->path = path;

    std::mutex mu;
    std::condition_variable cv;
    std::vector<Node *> queue{root.get()};
    size_t active = 0;
    std::atomic<size_t> listed{0};
    std::string lastPath;

    auto worker = [&]() {
        std::vector<FsItem> items;
        for (;;) {
            Node *n;
            {
                std::unique_lock<std::mutex> l(mu);
                cv.wait(l, [&] { return !queue.empty() || active == 0 || cancelled(); });
                if (queue.empty() || cancelled())
                    return;
                n = queue.back();
                queue.pop_back();
                ++active;
            }
            items.clear();
            listDir(n->path, items);
            if (m_config.testDelayMsPerFolder > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(m_config.testDelayMsPerFolder));
            std::vector<Node *> found;
            const bool checkExcludes = hasExcludes();
            for (FsItem &it : items) {
                foldInto(it.name, it.folded);
                const bool descend = it.dir && !it.link;
                std::string full;
                if (descend || checkExcludes)
                    full = joinPath(n->path, it.name);
                if (checkExcludes && isExcluded(full, it))
                    continue;
                n->items.push_back(std::move(it));
                if (descend) {
                    auto child = std::make_unique<Node>();
                    child->path = std::move(full);
                    found.push_back(child.get());
                    n->subs.emplace_back(n->items.size() - 1, std::move(child));
                }
            }
            listed.fetch_add(n->items.size(), std::memory_order_relaxed);
            {
                std::lock_guard<std::mutex> l(mu);
                queue.insert(queue.end(), found.begin(), found.end());
                --active;
                lastPath = n->path;
            }
            cv.notify_all();
        }
    };

    unsigned threads = std::min(16u, std::max(2u, std::thread::hardware_concurrency())); // 16 measured best on NVMe
    if (const char *env = std::getenv("USEARCH_SCAN_THREADS"))
        threads = std::max(1, std::atoi(env));
    if (m_config.testDelayMsPerFolder > 0)
        threads = 1; // keep test timing predictable
    std::vector<std::thread> pool;
    for (unsigned i = 0; i < threads; ++i)
        pool.emplace_back(worker);
    {
        std::unique_lock<std::mutex> l(mu);
        while (!(queue.empty() && active == 0) && !cancelled()) {
            cv.wait_for(l, std::chrono::milliseconds(150));
            if (m_progress) {
                const std::string where = lastPath;
                l.unlock();
                m_progress(b.count() + listed.load(), where);
                l.lock();
            }
        }
    }
    cv.notify_all();
    for (std::thread &t : pool)
        t.join();
    if (cancelled())
        return;

    struct Pending {
        Node *node;
        uint32_t id;
    };
    std::vector<Pending> stack{{root.get(), dirId}};
    while (!stack.empty()) {
        Pending cur = stack.back();
        stack.pop_back();
        size_t s = 0;
        for (size_t k = 0; k < cur.node->items.size(); ++k) {
            const FsItem &it = cur.node->items[k];
            const uint8_t flags = uint8_t((it.dir ? kIsDir : 0) | (it.hidden ? kIsHidden : 0));
            const uint32_t id = b.addFolded(cur.id, it.name, it.folded, flags, it.size, it.mtime);
            if (s < cur.node->subs.size() && cur.node->subs[s].first == k)
                stack.push_back({cur.node->subs[s++].second.get(), id});
        }
        cur.node->items = std::vector<FsItem>(); // free as we go
    }
}

#ifdef _WIN32

static int64_t fileTimeToUnix(const FILETIME &ft)
{
    const uint64_t t = (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    if (t < 116444736000000000ULL)
        return 0;
    return int64_t((t - 116444736000000000ULL) / 10000000ULL);
}

bool Scanner::listDir(const std::string &path, std::vector<FsItem> &out)
{
    const std::wstring pattern = toLongWidePath(joinPath(path, "*"));
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch,
                                nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    do {
        const wchar_t *n = fd.cFileName;
        if (n[0] == L'.' && (n[1] == 0 || (n[1] == L'.' && n[2] == 0)))
            continue;
        FsItem it;
        it.name = fromWide(n);
        it.dir = fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
        it.hidden = fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            // Junctions and symlinks are listed but not followed. Cloud
            // placeholders (OneDrive) are reparse points too and are followed.
            it.link = fd.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT
                || fd.dwReserved0 == IO_REPARSE_TAG_SYMLINK;
        }
        it.size = it.dir ? 0 : int64_t((uint64_t(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow);
        it.mtime = fileTimeToUnix(fd.ftLastWriteTime);
        out.push_back(std::move(it));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return true;
}

bool Scanner::statPath(const std::string &path, FsItem &out)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(toLongWidePath(path).c_str(), GetFileExInfoStandard, &d))
        return false;
    out.name = path;
    out.dir = d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
    out.hidden = d.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN;
    out.size = out.dir ? 0 : int64_t((uint64_t(d.nFileSizeHigh) << 32) | d.nFileSizeLow);
    out.mtime = fileTimeToUnix(d.ftLastWriteTime);
    return true;
}

#else

bool Scanner::listDir(const std::string &path, std::vector<FsItem> &out)
{
    DIR *d = opendir(path.c_str());
    if (!d)
        return false;
    const int fd = dirfd(d);
    while (struct dirent *de = readdir(d)) {
        const char *n = de->d_name;
        if (n[0] == '.' && (n[1] == 0 || (n[1] == '.' && n[2] == 0)))
            continue;
        struct stat st;
        FsItem it;
#ifdef __APPLE__
        it.name = toNfc(n); // macOS file systems hand out decomposed (NFD) names
#else
        it.name = n;
#endif
        it.hidden = n[0] == '.';
        if (fstatat(fd, n, &st, AT_SYMLINK_NOFOLLOW) == 0) {
            it.dir = S_ISDIR(st.st_mode);
            it.link = S_ISLNK(st.st_mode);
            it.size = it.dir ? 0 : int64_t(st.st_size);
            it.mtime = int64_t(st.st_mtime);
#ifdef __APPLE__
            if (st.st_flags & UF_HIDDEN)
                it.hidden = true;
#endif
        } else {
#ifdef DT_DIR
            it.dir = de->d_type == DT_DIR;
#endif
        }
        out.push_back(std::move(it));
    }
    closedir(d);
    return true;
}

bool Scanner::statPath(const std::string &path, FsItem &out)
{
    struct stat st;
    if (lstat(path.c_str(), &st) != 0)
        return false;
    out.name = path;
    out.dir = S_ISDIR(st.st_mode);
    out.link = S_ISLNK(st.st_mode);
    out.size = out.dir ? 0 : int64_t(st.st_size);
    out.mtime = int64_t(st.st_mtime);
    return true;
}

#endif

} // namespace us

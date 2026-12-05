// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef _WIN32

#include "ntfs_mft.h"

#include "platform.h"
#include "scanner.h"

#include <windows.h>

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace us {

namespace {

template<typename T>
T rd(const uint8_t *p)
{
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}

struct Run {
    int64_t lcn;
    int64_t clusters;
};

struct Rec {
    uint32_t parent = 0xFFFFFFFFu;
    uint32_t nameOff = 0;   // into names[pool]
    uint32_t foldOff = 0;   // into folds[pool]
    uint16_t nameLen = 0;
    uint16_t foldLen = 0;
    uint8_t pool = 0;       // which parser thread's string pools hold the name
    uint8_t namePrio = 255; // 0 Win32, 1 POSIX, 2 DOS, 255 none
    uint8_t inUse = 0;
    uint8_t dir = 0;
    uint32_t attrs = 0;
    int64_t size = -1;
    int64_t mtime = 0;
};

int64_t ntTimeToUnix(uint64_t t)
{
    if (t < 116444736000000000ULL)
        return 0;
    return int64_t((t - 116444736000000000ULL) / 10000000ULL);
}

bool readAt(HANDLE h, int64_t off, void *buf, DWORD len)
{
    LARGE_INTEGER li;
    li.QuadPart = off;
    if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN))
        return false;
    DWORD got = 0;
    return ReadFile(h, buf, len, &got, nullptr) && got == len;
}

bool applyFixup(uint8_t *rec, uint32_t recSize)
{
    if (std::memcmp(rec, "FILE", 4) != 0)
        return false;
    const uint16_t usaOff = rd<uint16_t>(rec + 4);
    const uint16_t usaCount = rd<uint16_t>(rec + 6);
    if (usaCount < 2 || usaOff + usaCount * 2u > recSize)
        return false;
    const uint32_t stride = recSize / (usaCount - 1u);
    const uint16_t usn = rd<uint16_t>(rec + usaOff);
    for (uint32_t i = 1; i < usaCount; ++i) {
        uint8_t *end = rec + i * stride - 2;
        if (rd<uint16_t>(end) != usn)
            return false;
        std::memcpy(end, rec + usaOff + i * 2, 2);
    }
    return true;
}

bool decodeRuns(const uint8_t *p, const uint8_t *end, std::vector<Run> &runs)
{
    int64_t lcn = 0;
    while (p < end && *p) {
        const int lenSize = *p & 0xF;
        const int offSize = *p >> 4;
        ++p;
        if (p + lenSize + offSize > end || lenSize == 0 || lenSize > 8 || offSize > 8)
            return false;
        int64_t len = 0;
        for (int i = 0; i < lenSize; ++i)
            len |= int64_t(p[i]) << (8 * i);
        p += lenSize;
        if (offSize == 0) {
            runs.push_back({-1, len}); // sparse
            continue;
        }
        int64_t off = 0;
        for (int i = 0; i < offSize; ++i)
            off |= int64_t(p[i]) << (8 * i);
        if (p[offSize - 1] & 0x80)
            off -= int64_t(1) << (8 * offSize); // sign extend
        p += offSize;
        lcn += off;
        runs.push_back({lcn, len});
    }
    return !runs.empty();
}

// Parses one fixed-up record; fills the target Rec (the base record).
struct Pools {
    std::string names;
    std::string folds;
};

void parseRecord(const uint8_t *rec, uint32_t recSize, Rec &r, Pools &pool, uint8_t poolId, bool isBase)
{
    const uint16_t flags = rd<uint16_t>(rec + 0x16);
    if (isBase) {
        r.inUse = (flags & 1) ? 1 : 0;
        r.dir = (flags & 2) ? 1 : 0;
    }
    uint32_t off = rd<uint16_t>(rec + 0x14);
    wchar_t wbuf[256];
    while (off + 16 <= recSize) {
        const uint8_t *a = rec + off;
        const uint32_t type = rd<uint32_t>(a);
        if (type == 0xFFFFFFFFu)
            break;
        const uint32_t len = rd<uint32_t>(a + 4);
        if (len < 16 || off + len > recSize)
            break;
        const uint8_t nonResident = a[8];
        const uint8_t nameLength = a[9];
        if (type == 0x10 && !nonResident) { // $STANDARD_INFORMATION
            const uint16_t vo = rd<uint16_t>(a + 0x14);
            if (vo + 0x24u <= len) {
                r.mtime = ntTimeToUnix(rd<uint64_t>(a + vo + 0x08));
                r.attrs = rd<uint32_t>(a + vo + 0x20);
            }
        } else if (type == 0x30 && !nonResident) { // $FILE_NAME
            const uint16_t vo = rd<uint16_t>(a + 0x14);
            if (vo + 0x42u <= len) {
                const uint8_t *v = a + vo;
                const uint8_t nchars = v[0x40];
                const uint8_t ns = v[0x41];
                const uint8_t prio = (ns == 1 || ns == 3) ? 0 : (ns == 0 ? 1 : 2);
                if (prio < r.namePrio && vo + 0x42u + nchars * 2u <= len) {
                    std::memcpy(wbuf, v + 0x42, nchars * 2u);
                    const std::string utf8 = fromWide(wbuf, nchars);
                    r.parent = uint32_t(rd<uint64_t>(v) & 0xFFFFFFFFFFFFULL);
                    r.pool = poolId;
                    r.nameOff = uint32_t(pool.names.size());
                    r.nameLen = uint16_t(utf8.size());
                    pool.names += utf8;
                    r.foldOff = uint32_t(pool.folds.size());
                    foldInto(utf8, pool.folds); // folded here, on the parser threads
                    r.foldLen = uint16_t(pool.folds.size() - r.foldOff);
                    r.namePrio = prio;
                }
            }
        } else if (type == 0x80 && nameLength == 0) { // unnamed $DATA
            if (!nonResident) {
                r.size = rd<uint32_t>(a + 0x10);
            } else if (rd<uint64_t>(a + 0x10) == 0 && len >= 0x40) {
                r.size = int64_t(rd<uint64_t>(a + 0x30));
            }
        }
        off += len;
    }
}

} // namespace

bool MftReader::scanVolume(const std::string &root, IndexBuilder &b, uint32_t rootId,
                           const Scanner &scanner, const std::atomic<bool> *cancel,
                           std::string *why)
{
    auto fail = [why](const std::string &w) {
        if (why)
            *why = w;
        return false;
    };
    wchar_t fsName[MAX_PATH + 1] = {0};
    const std::wstring wroot = toWide(root);
    if (!GetVolumeInformationW(wroot.c_str(), nullptr, 0, nullptr, nullptr, nullptr, fsName,
                               MAX_PATH))
        return fail("cannot query volume");
    if (std::wstring(fsName) != L"NTFS")
        return fail("not NTFS");

    const std::wstring dev = L"\\\\.\\" + toWide(root.substr(0, 2));
    HANDLE vol = CreateFileW(dev.c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING, 0, nullptr);
    if (vol == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        return fail(e == ERROR_ACCESS_DENIED ? "needs administrator"
                                             : "cannot open volume, error " + std::to_string(e));
    }
    struct Closer {
        HANDLE h;
        ~Closer() { CloseHandle(h); }
    } closer{vol};

    std::vector<uint8_t> boot(4096);
    if (!readAt(vol, 0, boot.data(), DWORD(boot.size())))
        return fail("cannot read boot sector");
    if (std::memcmp(boot.data() + 3, "NTFS    ", 8) != 0)
        return fail("bad boot sector");
    const uint32_t bps = rd<uint16_t>(boot.data() + 0x0B);
    const uint32_t spc = boot[0x0D];
    const int64_t clusterSize = int64_t(bps) * spc;
    const int64_t mftLcn = rd<int64_t>(boot.data() + 0x30);
    const int8_t cpr = int8_t(boot[0x40]);
    const uint32_t recSize = cpr > 0 ? uint32_t(cpr * clusterSize) : (1u << (-cpr));
    if (bps < 512 || clusterSize <= 0 || recSize < 1024 || recSize > 65536)
        return fail("unexpected NTFS geometry");

    // Record 0 is $MFT itself; its $DATA runs say where the whole table is.
    const uint32_t firstRead = std::max<uint32_t>(recSize, bps);
    std::vector<uint8_t> rec0(firstRead);
    if (!readAt(vol, mftLcn * clusterSize, rec0.data(), firstRead) || !applyFixup(rec0.data(), recSize))
        return fail("cannot read $MFT record");
    std::vector<Run> runs;
    int64_t mftBytes = 0;
    {
        uint32_t off = rd<uint16_t>(rec0.data() + 0x14);
        while (off + 16 <= recSize) {
            const uint8_t *a = rec0.data() + off;
            const uint32_t type = rd<uint32_t>(a);
            const uint32_t len = rd<uint32_t>(a + 4);
            if (type == 0xFFFFFFFFu || len < 16 || off + len > recSize)
                break;
            if (type == 0x80 && a[8] && a[9] == 0) {
                mftBytes = int64_t(rd<uint64_t>(a + 0x30));
                decodeRuns(a + rd<uint16_t>(a + 0x20), a + len, runs);
                break;
            }
            off += len;
        }
    }
    if (runs.empty() || mftBytes <= 0)
        return fail("cannot decode $MFT runs");

    const uint64_t recCount = uint64_t(mftBytes) / recSize;
    if (recCount > 0xFFFFFFF0ULL)
        return fail("volume too large");
    std::vector<Rec> recs(static_cast<size_t>(recCount));

    // Pipeline: this thread reads the table in large sequential chunks while
    // parser threads fix up and decode records. Each base record belongs to one
    // chunk, so parsers never write the same Rec; extension records (rare) are
    // copied aside and merged afterwards.
    const unsigned parsers = std::min(8u, std::max(1u, std::thread::hardware_concurrency()));
    std::vector<Pools> pools(parsers + 1);
    const int64_t chunkBytes = std::max<int64_t>((int64_t(8) << 20) / clusterSize * clusterSize, clusterSize);
    struct Chunk {
        std::vector<uint8_t> buf;
        int64_t bytes = 0;
        uint64_t firstRec = 0;
    };
    std::vector<std::unique_ptr<Chunk>> freeList;
    for (unsigned i = 0; i < parsers * 2; ++i) {
        auto c = std::make_unique<Chunk>();
        c->buf.resize(size_t(chunkBytes));
        freeList.push_back(std::move(c));
    }
    std::deque<std::unique_ptr<Chunk>> full;
    std::mutex mu;
    std::condition_variable cv;
    bool readDone = false;
    std::vector<std::vector<std::pair<uint32_t, std::vector<uint8_t>>>> ext(parsers);

    auto parser = [&](unsigned id) {
        for (;;) {
            std::unique_ptr<Chunk> c;
            {
                std::unique_lock<std::mutex> l(mu);
                cv.wait(l, [&] { return !full.empty() || readDone; });
                if (full.empty())
                    return;
                c = std::move(full.front());
                full.pop_front();
            }
            uint64_t recNo = c->firstRec;
            for (int64_t p = 0; p + recSize <= c->bytes && recNo < recCount; p += recSize, ++recNo) {
                uint8_t *r = c->buf.data() + p;
                if (!applyFixup(r, recSize))
                    continue;
                const uint64_t base = rd<uint64_t>(r + 0x20) & 0xFFFFFFFFFFFFULL;
                if (base == 0)
                    parseRecord(r, recSize, recs[size_t(recNo)], pools[id], uint8_t(id), true);
                else if (base < recCount)
                    ext[id].emplace_back(uint32_t(base), std::vector<uint8_t>(r, r + recSize));
            }
            {
                std::lock_guard<std::mutex> l(mu);
                freeList.push_back(std::move(c));
            }
            cv.notify_all();
        }
    };
    std::vector<std::thread> pool;
    for (unsigned i = 0; i < parsers; ++i)
        pool.emplace_back(parser, i);

    std::string readError;
    uint64_t recNo = 0;
    for (const Run &run : runs) {
        int64_t done = 0;
        const int64_t runBytes = run.clusters * clusterSize;
        while (done < runBytes && recNo < recCount && readError.empty()) {
            if (cancel && cancel->load()) {
                readError = "cancelled";
                break;
            }
            std::unique_ptr<Chunk> c;
            {
                std::unique_lock<std::mutex> l(mu);
                cv.wait(l, [&] { return !freeList.empty(); });
                c = std::move(freeList.back());
                freeList.pop_back();
            }
            const int64_t n = std::min<int64_t>(chunkBytes, runBytes - done);
            if (run.lcn < 0)
                std::memset(c->buf.data(), 0, size_t(n));
            else if (!readAt(vol, run.lcn * clusterSize + done, c->buf.data(), DWORD(n)))
                readError = "read error in $MFT";
            c->bytes = n;
            c->firstRec = recNo;
            recNo += uint64_t(n / recSize);
            done += n;
            {
                std::lock_guard<std::mutex> l(mu);
                full.push_back(std::move(c));
            }
            cv.notify_all();
        }
    }
    {
        std::lock_guard<std::mutex> l(mu);
        readDone = true;
    }
    cv.notify_all();
    for (std::thread &t : pool)
        t.join();
    if (!readError.empty())
        return fail(readError);
    for (auto &list : ext) {
        for (auto &e : list)
            parseRecord(e.second.data(), recSize, recs[e.first], pools[parsers], uint8_t(parsers), false);
    }

    // Child lists (counting sort by parent).
    constexpr uint32_t kRoot = 5;
    constexpr uint32_t kExtend = 11;
    const uint32_t n = uint32_t(recs.size());
    std::vector<uint32_t> start(size_t(n) + 1, 0);
    auto valid = [&](uint32_t i) {
        const Rec &r = recs[i];
        return r.inUse && r.namePrio != 255 && r.parent < n && r.parent != i && i != kRoot
            && !(i < 16) && i != kExtend;
    };
    for (uint32_t i = 0; i < n; ++i) {
        if (valid(i))
            ++start[recs[i].parent + 1];
    }
    for (uint32_t i = 0; i < n; ++i)
        start[i + 1] += start[i];
    std::vector<uint32_t> kids(start[n]);
    {
        std::vector<uint32_t> fill(start.begin(), start.end() - 1);
        for (uint32_t i = 0; i < n; ++i) {
            if (valid(i))
                kids[fill[recs[i].parent]++] = i;
        }
    }

    struct Pending {
        uint32_t rec;
        uint32_t id;
        std::string path; // only kept when exclude rules need it
    };
    const bool checkExcludes = scanner.hasExcludes();
    std::vector<Pending> stack;
    stack.push_back({kRoot, rootId, root});
    FsItem item;
    while (!stack.empty()) {
        if (cancel && cancel->load())
            return fail("cancelled");
        Pending cur = std::move(stack.back());
        stack.pop_back();
        for (uint32_t k = start[cur.rec]; k < start[cur.rec + 1]; ++k) {
            const uint32_t c = kids[k];
            const Rec &r = recs[c];
            const Pools &pl = pools[r.pool];
            const std::string_view name(pl.names.data() + r.nameOff, r.nameLen);
            const std::string_view folded(pl.folds.data() + r.foldOff, r.foldLen);
            const bool hidden = r.attrs & FILE_ATTRIBUTE_HIDDEN;
            const int64_t size = r.dir ? 0 : std::max<int64_t>(0, r.size);
            std::string full;
            if (checkExcludes) {
                item.name.assign(name);
                item.folded.assign(folded);
                item.dir = r.dir;
                item.hidden = hidden;
                if (r.dir)
                    full = joinPath(cur.path, name);
                if (scanner.isExcluded(full, item))
                    continue;
            }
            const uint8_t flags = uint8_t((r.dir ? kIsDir : 0) | (hidden ? kIsHidden : 0));
            const uint32_t id = b.addFolded(cur.id, name, folded, flags, size, r.mtime);
            if (r.dir)
                stack.push_back({c, id, std::move(full)});
        }
    }
    return true;
}

} // namespace us

#endif

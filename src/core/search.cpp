// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "search.h"

#include <string_view>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

namespace us {

void sortResults(const Index &ix, std::vector<uint32_t> &ids, SortKey key, bool desc)
{
    switch (key) {
    case SortKey::Name:
        if (desc)
            std::reverse(ids.begin(), ids.end());
        return;
    case SortKey::Size:
        std::stable_sort(ids.begin(), ids.end(), [&](uint32_t a, uint32_t b) {
            const int64_t x = ix.entries[a].size, y = ix.entries[b].size;
            return desc ? x > y : x < y;
        });
        return;
    case SortKey::Modified:
        std::stable_sort(ids.begin(), ids.end(), [&](uint32_t a, uint32_t b) {
            const int64_t x = ix.entries[a].mtime, y = ix.entries[b].mtime;
            return desc ? x > y : x < y;
        });
        return;
    case SortKey::Type:
        std::stable_sort(ids.begin(), ids.end(), [&](uint32_t a, uint32_t b) {
            // Folders first, then by extension.
            const bool da = ix.isDir(a), db = ix.isDir(b);
            if (da != db)
                return desc ? db : da;
            const int c = ix.foldedExtension(a).compare(ix.foldedExtension(b));
            return desc ? c > 0 : c < 0;
        });
        return;
    case SortKey::Path: {
        // Rank the distinct parent folders once, then sort by rank.
        std::vector<uint32_t> parents;
        parents.reserve(ids.size() / 4 + 1);
        std::vector<uint8_t> seen(ix.size(), 0);
        for (uint32_t id : ids) {
            const uint32_t p = ix.entries[id].parent;
            if (p != kNoParent && !seen[p]) {
                seen[p] = 1;
                parents.push_back(p);
            }
        }
        std::vector<std::string> paths(parents.size());
        for (size_t k = 0; k < parents.size(); ++k)
            ix.appendPath(parents[k], paths[k], true);
        std::vector<uint32_t> order(parents.size());
        for (size_t k = 0; k < order.size(); ++k)
            order[k] = uint32_t(k);
        std::sort(order.begin(), order.end(),
                  [&](uint32_t a, uint32_t b) { return paths[a] < paths[b]; });
        std::vector<uint32_t> rank(ix.size(), 0);
        for (size_t r = 0; r < order.size(); ++r)
            rank[parents[order[r]]] = uint32_t(r + 1);
        std::stable_sort(ids.begin(), ids.end(), [&](uint32_t a, uint32_t b) {
            const uint32_t pa = ix.entries[a].parent, pb = ix.entries[b].parent;
            const uint32_t x = pa == kNoParent ? 0 : rank[pa];
            const uint32_t y = pb == kNoParent ? 0 : rank[pb];
            return desc ? x > y : x < y;
        });
        return;
    }
    }
}

std::vector<uint32_t> resolvePaths(const Index &ix, const std::vector<std::string> &paths)
{
    std::vector<uint32_t> out;
    std::string candidate;
    for (const std::string &p : paths) {
        size_t cut = p.size();
        while (cut > 0 && (p[cut - 1] == kSep || p[cut - 1] == '/'))
            --cut;
        const size_t slash = p.find_last_of(kSep == '/' ? "/" : "\\/", cut ? cut - 1 : 0);
        if (slash == std::string::npos || cut == 0)
            continue; // a root or nothing: roots are never results
        const std::string folded = foldCase(std::string_view(p).substr(slash + 1, cut - slash - 1));
        const std::string_view want(p.data(), cut);
        auto lo = std::lower_bound(ix.byName.begin(), ix.byName.end(), folded,
                                   [&ix](uint32_t id, const std::string &f) { return ix.foldedName(id) < f; });
        uint32_t found = kNoParent;
        for (auto it = lo; it != ix.byName.end() && ix.foldedName(*it) == folded; ++it) {
            candidate.clear();
            ix.appendPath(*it, candidate, false);
            if (candidate == want) {
                found = *it;
                break;
            }
#if defined(_WIN32) || defined(__APPLE__)
            if (found == kNoParent && foldCase(candidate) == foldCase(want))
                found = *it; // same path in another case; keep looking for an exact one
#endif
        }
        if (found != kNoParent)
            out.push_back(found);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

void groupDuplicates(const Index &ix, uint8_t mode, std::vector<uint32_t> &ids,
                     std::vector<uint32_t> &group, size_t *groups, int64_t *extraCopyBytes)
{
    const bool byName = mode & kDupeName;
    const bool bySize = mode & kDupeSize;
    // Size only: files only (a folder's size is the total of its contents, never a copy).
    auto same = [&](uint32_t a, uint32_t b) {
        if (ix.isDir(a) != ix.isDir(b))
            return false;
        if (bySize && ix.entries[a].size != ix.entries[b].size)
            return false;
        return !byName || ix.foldedName(a) == ix.foldedName(b);
    };
    auto mix = [](uint64_t x) {
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdULL;
        x ^= x >> 33;
        x *= 0xc4ceb9fe1a85ec53ULL;
        return x ^ (x >> 33);
    };
    // (hash, position) for every candidate; equal keys end up next to each other.
    std::vector<std::pair<uint64_t, uint32_t>> hp;
    hp.reserve(ids.size());
    for (uint32_t pos = 0; pos < ids.size(); ++pos) {
        const uint32_t id = ids[pos];
        if (!byName && ix.isDir(id))
            continue;
        uint64_t h = ix.isDir(id) ? 0x9e3779b97f4a7c15ULL : 0;
        if (bySize)
            h ^= mix(uint64_t(ix.entries[id].size) + 0x632be59bd9b4e019ULL);
        if (byName)
            h ^= mix(std::hash<std::string_view>{}(ix.foldedName(id)));
        hp.emplace_back(h, pos);
    }
    std::sort(hp.begin(), hp.end());
    // Within each run of equal hashes, split by the real key (a hash match is not
    // trusted). Members of a class of 2 or more are kept as (first position, position).
    std::vector<std::pair<uint32_t, uint32_t>> kept;
    std::vector<uint32_t> firstOf;
    int64_t extra = 0;
    for (size_t i = 0; i < hp.size();) {
        size_t j = i + 1;
        while (j < hp.size() && hp[j].first == hp[i].first)
            ++j;
        if (j - i >= 2) {
            // Usually one class per run; positions in a run are ascending.
            std::vector<size_t> classes; // index into hp of each class's first member
            firstOf.assign(j - i, 0);
            for (size_t k = i; k < j; ++k) {
                size_t c = 0;
                while (c < classes.size() && !same(ids[hp[classes[c]].second], ids[hp[k].second]))
                    ++c;
                if (c == classes.size())
                    classes.push_back(k);
                firstOf[k - i] = uint32_t(c);
            }
            for (size_t c = 0; c < classes.size(); ++c) {
                size_t members = 0;
                for (size_t k = i; k < j; ++k)
                    members += firstOf[k - i] == c;
                if (members < 2)
                    continue;
                const uint32_t first = hp[classes[c]].second;
                if (bySize && !ix.isDir(ids[first])) // folders: their files are counted already
                    extra += ix.entries[ids[first]].size * int64_t(members - 1);
                for (size_t k = i; k < j; ++k) {
                    if (firstOf[k - i] == c)
                        kept.emplace_back(first, hp[k].second);
                }
            }
        }
        i = j;
    }
    // Groups in the order of their first member, members in the incoming order.
    std::sort(kept.begin(), kept.end());
    std::vector<uint32_t> out(kept.size());
    group.resize(kept.size());
    uint32_t g = 0;
    for (size_t k = 0; k < kept.size(); ++k) {
        if (k > 0 && kept[k].first != kept[k - 1].first)
            ++g;
        group[k] = g;
        out[k] = ids[kept[k].second];
    }
    ids.swap(out);
    *groups = kept.empty() ? 0 : size_t(g) + 1;
    *extraCopyBytes = bySize ? extra : 0;
}

SearchResult runSearch(const IndexPtr &index, const Query &query, SortKey key, bool desc,
                       const std::function<bool()> &cancelled, int threads,
                       const std::vector<uint32_t> *pinned)
{
    const auto t0 = std::chrono::steady_clock::now();
    SearchResult res;
    res.index = index;
    if (!index)
        return res;
    const Index &ix = *index;
    const size_t n = ix.byName.size();

    if (query.matchesEverything()) {
        res.ids.reserve(n);
        for (uint32_t id : ix.byName) {
            if (!(ix.entries[id].flags & kIsRoot))
                res.ids.push_back(id);
        }
    } else {
        if (threads <= 0)
            threads = int(std::max(1u, std::thread::hardware_concurrency()));
        if (n < 20000)
            threads = 1;
        const size_t chunk = 16384;
        const size_t chunks = (n + chunk - 1) / chunk;
        std::vector<std::vector<uint32_t>> parts(chunks);
        std::atomic<size_t> next{0};
        std::atomic<bool> stop{false};
        auto worker = [&]() {
            MatchScratch scratch;
            for (;;) {
                const size_t c = next.fetch_add(1);
                if (c >= chunks || stop.load(std::memory_order_relaxed))
                    return;
                if (cancelled && cancelled()) {
                    stop = true;
                    return;
                }
                const size_t end = std::min(n, (c + 1) * chunk);
                std::vector<uint32_t> &out = parts[c];
                for (size_t k = c * chunk; k < end; ++k) {
                    const uint32_t id = ix.byName[k];
                    if (!(ix.entries[id].flags & kIsRoot) && query.matches(ix, id, scratch))
                        out.push_back(id);
                }
            }
        };
        const int t = int(std::min<size_t>(size_t(threads), std::max<size_t>(1, chunks)));
        std::vector<std::thread> pool;
        for (int i = 1; i < t; ++i)
            pool.emplace_back(worker);
        worker();
        for (std::thread &th : pool)
            th.join();
        if (stop) {
            res.cancelled = true;
            return res;
        }
        size_t total = 0;
        for (const auto &p : parts)
            total += p.size();
        res.ids.reserve(total);
        for (const auto &p : parts)
            res.ids.insert(res.ids.end(), p.begin(), p.end());
    }
    if (cancelled && cancelled()) {
        res.cancelled = true;
        return res;
    }
    auto isPinned = [pinned](uint32_t id) {
        return pinned && std::binary_search(pinned->begin(), pinned->end(), id);
    };
    if (query.pinnedOnly()) {
        res.ids.erase(std::remove_if(res.ids.begin(), res.ids.end(), [&](uint32_t id) { return !isPinned(id); }),
                      res.ids.end());
    }
    sortResults(ix, res.ids, key, desc);
    if (query.dupeMode()) {
        groupDuplicates(ix, query.dupeMode(), res.ids, res.group, &res.groups, &res.extraCopyBytes);
    } else if (pinned && !pinned->empty()) {
        // Pinned entries first, each part keeping the chosen sort order.
        auto mid = std::stable_partition(res.ids.begin(), res.ids.end(), isPinned);
        res.pinned = size_t(mid - res.ids.begin());
    }
    for (uint32_t id : res.ids) {
        if (ix.isDir(id))
            ++res.folders;
        else
            ++res.files;
    }
    res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return res;
}

} // namespace us

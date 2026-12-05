// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "search.h"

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

SearchResult runSearch(const IndexPtr &index, const Query &query, SortKey key, bool desc,
                       const std::function<bool()> &cancelled, int threads)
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
    sortResults(ix, res.ids, key, desc);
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

// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "update.h"

#include <algorithm>
#include <unordered_map>

namespace us {

namespace {

bool sameName(const Index &ix, uint32_t i, std::string_view comp, const std::string &foldedComp)
{
    if (ix.name(i) == comp)
        return true;
#if defined(_WIN32) || defined(__APPLE__)
    // Case-insensitive file systems.
    return ix.foldedName(i) == foldedComp;
#else
    (void)foldedComp;
    return false;
#endif
}

bool isSep(char c)
{
    return c == '/' || c == kSep;
}

} // namespace

std::shared_ptr<Index> applyRefresh(const Index &old, const std::vector<RefreshRequest> &requests,
                                    Scanner &scanner, size_t *foldersReRead)
{
    const uint32_t n = uint32_t(old.size());
    std::vector<uint32_t> start(size_t(n) + 1, 0);
    for (uint32_t i = 0; i < n; ++i) {
        if (old.entries[i].parent != kNoParent)
            ++start[old.entries[i].parent + 1];
    }
    for (uint32_t i = 0; i < n; ++i)
        start[i + 1] += start[i];
    std::vector<uint32_t> kids(start[n]);
    {
        std::vector<uint32_t> fill(start.begin(), start.end() - 1);
        for (uint32_t i = 0; i < n; ++i) {
            if (old.entries[i].parent != kNoParent)
                kids[fill[old.entries[i].parent]++] = i;
        }
    }

    // 0 = copy, 1 = re-read this folder, 2 = re-read everything below it.
    std::vector<uint8_t> mark(n, 0);
    for (const RefreshRequest &req : requests) {
        const std::string &p = req.path;
        for (uint32_t r : old.roots) {
            const std::string_view rn = old.name(r);
            bool prefix = p.size() >= rn.size() && p.compare(0, rn.size(), rn) == 0;
#if defined(_WIN32) || defined(__APPLE__)
            if (!prefix && p.size() >= rn.size())
                prefix = foldCase(std::string_view(p).substr(0, rn.size())) == old.foldedName(r);
#endif
            if (!prefix)
                continue;
            std::string_view rest = std::string_view(p).substr(rn.size());
            if (!rest.empty() && !isSep(rest.front()) && !isSep(rn.back()))
                continue;
            uint32_t cur = r;
            bool exact = true;
            while (!rest.empty()) {
                while (!rest.empty() && isSep(rest.front()))
                    rest.remove_prefix(1);
                if (rest.empty())
                    break;
                size_t end = 0;
                while (end < rest.size() && !isSep(rest[end]))
                    ++end;
                const std::string_view comp = rest.substr(0, end);
                rest.remove_prefix(end);
                const std::string fc = foldCase(comp);
                uint32_t found = kNoParent;
                for (uint32_t k = start[cur]; k < start[cur + 1]; ++k) {
                    if (sameName(old, kids[k], comp, fc)) {
                        found = kids[k];
                        break;
                    }
                }
                if (found == kNoParent || !old.isDir(found)) {
                    // Not indexed yet (new folder) or a file: re-read the parent.
                    exact = false;
                    break;
                }
                cur = found;
            }
            const uint8_t want = (exact && req.recursive) ? 2 : 1;
            if (mark[cur] < want)
                mark[cur] = want;
            break;
        }
    }

    IndexBuilder b;
    // Old id -> new id for entries copied unchanged; everything else is "fresh".
    std::vector<uint32_t> oldToNew(n, kNoParent);
    struct Pending {
        uint32_t oldId;
        uint32_t newId;
        std::string path;
    };
    std::vector<Pending> stack;
    std::vector<FsItem> items;
    size_t reread = 0;
    for (uint32_t r : old.roots) {
        const uint32_t nr = b.addRoot(old.name(r), old.entries[r].mtime);
        oldToNew[r] = nr;
        stack.push_back({r, nr, std::string(old.name(r))});
        while (!stack.empty()) {
            if (scanner.cancelled())
                return nullptr;
            Pending cur = std::move(stack.back());
            stack.pop_back();
            const uint8_t m = mark[cur.oldId];
            if (m == 2) {
                ++reread;
                scanner.scanInto(b, cur.newId, cur.path);
                continue;
            }
            if (m == 1) {
                ++reread;
                std::unordered_map<std::string_view, uint32_t> byName;
                byName.reserve(start[cur.oldId + 1] - start[cur.oldId]);
                for (uint32_t k = start[cur.oldId]; k < start[cur.oldId + 1]; ++k)
                    byName.emplace(old.name(kids[k]), kids[k]);
                items.clear();
                Scanner::listDir(cur.path, items);
                const std::vector<FsItem> list = std::move(items);
                for (const FsItem &it : list) {
                    std::string full = joinPath(cur.path, it.name);
                    if (scanner.isExcluded(full, it))
                        continue;
                    const uint32_t id = b.add(cur.newId, it.name, it.dir, it.size, it.mtime, it.hidden);
                    if (!it.dir || it.link)
                        continue;
                    auto f = byName.find(it.name);
                    if (f != byName.end() && old.isDir(f->second))
                        stack.push_back({f->second, id, std::move(full)});
                    else
                        scanner.scanInto(b, id, full); // new folder: read all of it
                }
                continue;
            }
            for (uint32_t k = start[cur.oldId]; k < start[cur.oldId + 1]; ++k) {
                const uint32_t c = kids[k];
                const Entry &e = old.entries[c];
                const uint32_t id = b.addFolded(cur.newId, old.name(c), old.foldedName(c),
                                                uint8_t(e.flags & ~kIsRoot),
                                                (e.flags & kIsDir) ? 0 : e.size, e.mtime);
                oldToNew[c] = id;
                if (e.flags & kIsDir)
                    stack.push_back({c, id, joinPath(cur.path, old.name(c))});
            }
        }
    }
    if (foldersReRead)
        *foldersReRead = reread;

    // Name order without re-sorting everything: the copied entries keep the old
    // order; only the fresh ones are sorted, then the two lists are merged.
    const Index &cur = b.current();
    const size_t total = cur.size();
    std::vector<uint8_t> copied(total, 0);
    std::vector<uint32_t> kept;
    kept.reserve(total);
    for (uint32_t id : old.byName) {
        const uint32_t m = oldToNew[id];
        if (m != kNoParent) {
            kept.push_back(m);
            copied[m] = 1;
        }
    }
    std::vector<uint32_t> fresh;
    for (uint32_t i = 0; i < total; ++i) {
        if (!copied[i])
            fresh.push_back(i);
    }
    sortByName(cur, fresh);
    std::vector<uint32_t> order(total);
    std::merge(kept.begin(), kept.end(), fresh.begin(), fresh.end(), order.begin(),
               [&cur](uint32_t a, uint32_t b) {
                   const int c = cur.foldedName(a).compare(cur.foldedName(b));
                   if (c != 0)
                       return c < 0;
                   return cur.name(a) < cur.name(b);
               });
    return b.finish(&order);
}

} // namespace us

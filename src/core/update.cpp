// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "update.h"

#include <algorithm>
#include <chrono>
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
    // Children of every live entry (CSR arrays, 8 bytes per entry, freed at the end).
    const uint32_t n = uint32_t(old.size());
    std::vector<uint32_t> start(size_t(n) + 1, 0);
    for (uint32_t i = 0; i < n; ++i) {
        const Entry &e = old.entries[i];
        if (e.parent != kNoParent && !(e.flags & kIsDeleted))
            ++start[e.parent + 1];
    }
    for (uint32_t i = 0; i < n; ++i)
        start[i + 1] += start[i];
    std::vector<uint32_t> kids(start[n]);
    {
        std::vector<uint32_t> fill(start.begin(), start.end() - 1);
        for (uint32_t i = 0; i < n; ++i) {
            const Entry &e = old.entries[i];
            if (e.parent != kNoParent && !(e.flags & kIsDeleted))
                kids[fill[e.parent]++] = i;
        }
    }

    // 0 = unchanged, 1 = re-read this folder, 2 = re-read everything below it.
    std::vector<uint8_t> mark(n, 0);
    for (const RefreshRequest &req : requests) {
        const std::string &p = req.path;
        // The deepest root holding the path: a root inside another root (a drive under
        // "/") is skipped by the outer one, so only the inner one has the folder.
        uint32_t best = kNoParent;
        for (uint32_t r : old.roots) {
            const std::string_view rn = old.name(r);
            bool prefix = p.size() >= rn.size() && p.compare(0, rn.size(), rn) == 0;
#if defined(_WIN32) || defined(__APPLE__)
            if (!prefix && p.size() >= rn.size())
                prefix = foldCase(std::string_view(p).substr(0, rn.size())) == old.foldedName(r);
#endif
            if (!prefix)
                continue;
            const std::string_view after = std::string_view(p).substr(rn.size());
            if (!after.empty() && !isSep(after.front()) && !isSep(rn.back()))
                continue;
            if (best == kNoParent || rn.size() > old.name(best).size())
                best = r;
        }
        for (uint32_t r : {best}) {
            if (r == kNoParent)
                break;
            std::string_view rest = std::string_view(p).substr(old.name(r).size());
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

    // The new index shares every block with the old one; only what changes is copied.
    std::shared_ptr<Index> ix = old.derive();
    std::vector<uint32_t> added; // ids appended by this update
    size_t reread = 0;

    auto addToFolders = [&ix](uint32_t folder, int64_t delta) {
        if (delta == 0)
            return;
        for (uint32_t a = folder; a != kNoParent; a = ix->entries[a].parent)
            ix->entries.mutableAt(a).size += delta;
    };
    auto appendEntry = [&](uint32_t parent, std::string_view name, std::string_view foldedName, uint8_t flags,
                           int64_t size, int64_t mtime) {
        Entry e;
        e.parent = parent;
        e.nameLen = uint16_t(std::min<size_t>(name.size(), 0xFFFF));
        e.foldLen = uint16_t(std::min<size_t>(foldedName.size(), 0xFFFF));
        e.nameOff = ix->names.append(name.substr(0, e.nameLen));
        e.foldOff = ix->folded.append(foldedName.substr(0, e.foldLen));
        e.flags = flags;
        e.size = size;
        e.mtime = mtime;
        const uint32_t id = ix->entries.append(e);
        added.push_back(id);
        if (flags & kIsDir)
            ++ix->folderCount;
        else
            ++ix->fileCount;
        return id;
    };
    // Marks c and everything below it deleted and takes its size off its folders.
    auto removeTree = [&](uint32_t c) {
        addToFolders(old.entries[c].parent, -ix->entries[c].size);
        std::vector<uint32_t> todo{c};
        while (!todo.empty()) {
            const uint32_t x = todo.back();
            todo.pop_back();
            Entry &e = ix->entries.mutableAt(x);
            if (e.flags & kIsDeleted)
                continue;
            e.flags |= kIsDeleted;
            ++ix->deleted;
            if (e.flags & kIsDir)
                --ix->folderCount;
            else
                --ix->fileCount;
            for (uint32_t k = start[x]; k < start[x + 1]; ++k)
                todo.push_back(kids[k]);
        }
    };
    // Adds a new file or folder (a folder is read completely) under parent.
    auto addItem = [&](uint32_t parent, const FsItem &it, const std::string &full) -> bool {
        std::string folded;
        foldInto(it.name, folded);
        const uint8_t flags = uint8_t((it.dir ? kIsDir : 0) | (it.hidden ? kIsHidden : 0));
        const uint32_t id = appendEntry(parent, it.name, folded, flags, it.dir ? 0 : it.size, it.mtime);
        int64_t total = it.dir ? 0 : it.size;
        if (it.dir && !it.link) {
            IndexBuilder tb;
            const uint32_t r = tb.addRoot(full, it.mtime);
            scanner.scanInto(tb, r, full);
            if (scanner.cancelled())
                return false;
            std::shared_ptr<Index> sub = tb.finish(); // sums the folder sizes
            const uint32_t first = uint32_t(ix->size()); // id of sub entry 1
            for (uint32_t j = 1; j < sub->size(); ++j) {
                const Entry &se = sub->entries[j];
                const uint32_t parentId = se.parent == r ? id : first + (se.parent - 1);
                appendEntry(parentId, sub->name(j), sub->foldedName(j), uint8_t(se.flags & ~kIsRoot), se.size,
                            se.mtime);
            }
            total = sub->entries[r].size;
            ix->entries.mutableAt(id).size = total;
        }
        addToFolders(parent, total);
        return true;
    };

    // Re-read the marked folders. Lower ids first: a folder before anything inside it.
    struct Job {
        uint32_t id;
        std::string path;
        bool recursive;
    };
    std::vector<Job> jobs;
    std::vector<FsItem> items;
    std::unordered_map<std::string, uint32_t> byKey;
    for (uint32_t f = 0; f < n; ++f) {
        if (!mark[f])
            continue;
        bool covered = false; // inside a folder that is re-read completely anyway
        for (uint32_t a = old.entries[f].parent; a != kNoParent && !covered; a = old.entries[a].parent)
            covered = mark[a] == 2;
        if (covered)
            continue;
        jobs.push_back({f, old.path(f), mark[f] == 2});
        while (!jobs.empty()) {
            if (scanner.cancelled())
                return nullptr;
            Job job = std::move(jobs.back());
            jobs.pop_back();
            if (ix->isDeleted(job.id))
                continue; // gone: removed while its parent was re-read
            ++reread;
            items.clear();
            Scanner::listDir(job.path, items);
            const std::vector<FsItem> list = std::move(items);

            // What the index holds for this folder now.
            const uint32_t k0 = start[job.id], k1 = start[job.id + 1];
            std::vector<uint8_t> seen(k1 - k0, 0);
            byKey.clear();
            for (uint32_t k = k0; k < k1; ++k) {
#if defined(_WIN32) || defined(__APPLE__)
                byKey.emplace(std::string(old.foldedName(kids[k])), k - k0); // case-insensitive names
#else
                byKey.emplace(std::string(old.name(kids[k])), k - k0);
#endif
            }
            for (const FsItem &it : list) {
                std::string full = joinPath(job.path, it.name);
                if (scanner.isExcluded(full, it))
                    continue;
#if defined(_WIN32) || defined(__APPLE__)
                auto f = byKey.find(foldCase(it.name));
#else
                auto f = byKey.find(it.name);
#endif
                if (f == byKey.end() || seen[f->second]) {
                    if (!addItem(job.id, it, full))
                        return nullptr;
                    continue;
                }
                seen[f->second] = 1;
                const uint32_t c = kids[k0 + f->second];
                const Entry &e = ix->entries[c];
                const bool wasDir = e.flags & kIsDir;
                if (wasDir != it.dir || old.name(c) != it.name) {
                    // Now a file instead of a folder (or the other way round), or renamed
                    // in case only: replace it.
                    removeTree(c);
                    if (!addItem(job.id, it, full))
                        return nullptr;
                    continue;
                }
                const uint8_t flags = uint8_t((e.flags & ~kIsHidden) | (it.hidden ? kIsHidden : 0));
                if (!wasDir) {
                    if (e.size != it.size || e.mtime != it.mtime || e.flags != flags) {
                        const int64_t delta = it.size - e.size;
                        Entry &m = ix->entries.mutableAt(c);
                        m.size = it.size;
                        m.mtime = it.mtime;
                        m.flags = flags;
                        addToFolders(m.parent, delta);
                    }
                    continue;
                }
                if (e.mtime != it.mtime || e.flags != flags) {
                    Entry &m = ix->entries.mutableAt(c);
                    m.mtime = it.mtime;
                    m.flags = flags;
                }
                if (job.recursive && !it.link)
                    jobs.push_back({c, std::move(full), true});
            }
            for (uint32_t k = k0; k < k1; ++k) {
                if (!seen[k - k0])
                    removeTree(kids[k]);
            }
        }
    }
    if (foldersReRead)
        *foldersReRead = reread;

    // New entries in name order, merged into the ones earlier updates added.
    if (!added.empty()) {
        sortByName(*ix, added);
        auto merged = std::make_shared<std::vector<uint32_t>>();
        const std::vector<uint32_t> none;
        const std::vector<uint32_t> &before = old.fresh ? *old.fresh : none;
        merged->resize(before.size() + added.size());
        std::merge(before.begin(), before.end(), added.begin(), added.end(), merged->begin(),
                   [&ix](uint32_t a, uint32_t b) { return ix->nameLess(a, b); });
        ix->fresh = std::move(merged);
    }
    ix->builtAtMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();
    return ix;
}

} // namespace us

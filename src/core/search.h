// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "index.h"
#include "query.h"

#include <QString>

#include <functional>
#include <vector>

namespace us {

enum class SortKey { Name = 0, Path = 1, Size = 2, Modified = 3, Type = 4 };

struct SearchResult {
    IndexPtr index;             // the snapshot the ids refer to; keeps it alive
    std::vector<uint32_t> ids;
    uint64_t files = 0;
    uint64_t folders = 0;
    double ms = 0;
    bool cancelled = false;
    size_t pinned = 0;            // the first `pinned` ids are pinned entries
    // Duplicate searches: group[k] is the duplicate group of ids[k]; groups sit together.
    std::vector<uint32_t> group;
    size_t groups = 0;
    int64_t extraCopyBytes = 0;   // same-size groups: bytes taken by all copies but one
};

// Searches one snapshot with all cores. Results come back sorted.
// cancelled() is polled; when it returns true the result is marked cancelled.
// pinned: ids of pinned entries, sorted ascending. Matching pinned entries go first.
SearchResult runSearch(const IndexPtr &index, const Query &query, SortKey key, bool descending,
                       const std::function<bool()> &cancelled = {}, int threads = 0,
                       const std::vector<uint32_t> *pinned = nullptr);

// Entry ids for full native paths (missing paths are skipped), sorted ascending.
// Uses the name order, so it is fast on any index size.
std::vector<uint32_t> resolvePaths(const Index &ix, const std::vector<std::string> &paths);

// Keeps the ids that have a duplicate (by DupeFlags) among ids and groups them:
// groups are ordered by their first member in the incoming order, members keep it too.
void groupDuplicates(const Index &ix, uint8_t mode, std::vector<uint32_t> &ids,
                     std::vector<uint32_t> &group, size_t *groups, int64_t *extraCopyBytes);

// Re-sorts ids of a result (ids must currently be in name order for stable ties).
void sortResults(const Index &ix, std::vector<uint32_t> &ids, SortKey key, bool descending);

} // namespace us

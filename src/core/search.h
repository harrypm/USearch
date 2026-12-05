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
};

// Searches one snapshot with all cores. Results come back sorted.
// cancelled() is polled; when it returns true the result is marked cancelled.
SearchResult runSearch(const IndexPtr &index, const Query &query, SortKey key, bool descending,
                       const std::function<bool()> &cancelled = {}, int threads = 0);

// Re-sorts ids of a result (ids must currently be in name order for stable ties).
void sortResults(const Index &ix, std::vector<uint32_t> &ids, SortKey key, bool descending);

} // namespace us

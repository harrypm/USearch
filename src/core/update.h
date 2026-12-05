// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "index.h"
#include "scanner.h"

#include <string>
#include <vector>

namespace us {

// "Something in this folder changed." Watchers produce these.
struct RefreshRequest {
    std::string path;       // native folder path
    bool recursive = false; // rescan everything below it, not just its direct children
};

// Builds a new index from old, re-reading only the requested folders.
// Folders that no longer exist are re-read from their nearest existing parent.
// Returns null if cancelled.
std::shared_ptr<Index> applyRefresh(const Index &old, const std::vector<RefreshRequest> &requests,
                                    Scanner &scanner, size_t *foldersReRead = nullptr);

} // namespace us

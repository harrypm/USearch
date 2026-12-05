// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Duplicate check by content. Candidates (for example the groups of a dupe:
// search) are split by size, then by a BLAKE2b hash of the first 64 KiB, and
// only files that still match are hashed in full. Files that cannot be read
// are reported and left out.
#pragma once

#include "index.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace us {

struct ContentCheckProgress {
    std::atomic<uint64_t> bytesDone{0};
    std::atomic<uint64_t> bytesTotal{0}; // most that can be read (start + whole of each file)
    std::atomic<uint32_t> filesDone{0};
    std::atomic<uint32_t> filesTotal{0};
};

struct ContentCheckResult {
    std::vector<std::vector<uint32_t>> groups; // files with identical contents, 2 or more each
    std::vector<std::string> unreadable;       // paths that could not be read
    uint64_t bytesRead = 0;
    bool cancelled = false;
};

// candidates: groups of entry ids that may be duplicates (folders are ignored).
// Groups come back in the order of their first member; members keep their order.
ContentCheckResult groupByContent(const Index &ix, const std::vector<std::vector<uint32_t>> &candidates,
                                  ContentCheckProgress *progress = nullptr,
                                  const std::atomic<bool> *cancel = nullptr);

} // namespace us

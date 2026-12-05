// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Reads an NTFS volume's master file table directly, the way Everything does.
// Needs administrator rights; callers fall back to a folder walk without them.
#pragma once

#ifdef _WIN32

#include "index.h"

#include <atomic>
#include <string>

namespace us {

class Scanner;

class MftReader {
public:
    // root is a drive root like "C:\". Adds the whole volume below rootId.
    // Returns false (with a reason) if the volume cannot be read this way.
    static bool scanVolume(const std::string &root, IndexBuilder &b, uint32_t rootId,
                           const Scanner &scanner, const std::atomic<bool> *cancel,
                           std::string *why);
};

} // namespace us

#endif

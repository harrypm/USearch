// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "config.h"
#include "index.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace us {

struct FsItem {
    std::string name;
    std::string folded; // filled by the scanner's worker threads
    bool dir = false;
    bool hidden = false;
    bool link = false; // symlink / junction: listed, never followed
    int64_t size = 0;
    int64_t mtime = 0;
};

// Wildcard match ('*' any run, '?' one UTF-8 character) over the whole text.
bool wildcardMatch(std::string_view pattern, std::string_view text);

class Scanner {
public:
    using Progress = std::function<void(size_t entries, const std::string &where)>;
    // Called after each root except the last, with a searchable copy of the roots
    // finished so far (Index::partial is set), and how many roots are done of all.
    using RootDone = std::function<void(std::shared_ptr<Index> partial, size_t done, size_t total)>;

    Scanner(const IndexConfig &config, const std::atomic<bool> *cancel, Progress progress = {});

    // Scans every root. Returns null if cancelled. On Windows, drives that can be
    // read from the NTFS master file table go first (seconds each), folder walks after.
    std::shared_ptr<Index> scanAll();
    void setRootDone(RootDone cb) { m_rootDone = std::move(cb); }

    // Adds everything below path (recursively) as children of dirId.
    void scanInto(IndexBuilder &b, uint32_t dirId, const std::string &path);

    // Lists one folder. Returns false if it cannot be read.
    static bool listDir(const std::string &path, std::vector<FsItem> &out);
    static bool statPath(const std::string &path, FsItem &out);

    bool isExcluded(const std::string &fullPath, const FsItem &item) const;
    // False when no exclude rule is set (lets fast paths skip building paths).
    bool hasExcludes() const;
    bool cancelled() const { return m_cancel && m_cancel->load(std::memory_order_relaxed); }

    // Roots that were read from the NTFS master file table in the last scanAll.
    const std::vector<std::string> &mftRoots() const { return m_mftRoots; }
    // Human-readable summary of how each root was scanned.
    const std::vector<std::string> &notes() const { return m_notes; }

private:
    IndexConfig m_config;
    // Roots inside another root: the outer walk skips them, they are scanned once, as
    // their own location (e.g. "/" and a drive in /media/<user>, or "C:\" and "C:\Users").
    std::vector<std::string> m_innerRoots;
    std::vector<std::string> m_excludePaths;
    std::vector<std::string> m_excludeNames; // folded patterns
    const std::atomic<bool> *m_cancel;
    Progress m_progress;
    RootDone m_rootDone;
    std::vector<std::string> m_mftRoots;
    std::vector<std::string> m_notes;
};

} // namespace us

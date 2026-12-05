// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The index is a flat array of entries with parent links, the same idea
// FSearch uses: no per-file heap objects, names in one shared string pool.
// An Index is immutable once built. Updates build a new Index and swap it in,
// so searches never wait for a scan.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace us {

constexpr uint32_t kNoParent = 0xFFFFFFFFu;

#ifdef _WIN32
constexpr char kSep = '\\';
#else
constexpr char kSep = '/';
#endif

enum EntryFlags : uint8_t {
    kIsDir = 1,
    kIsHidden = 2,
    kIsRoot = 4,
};

struct Entry {
    uint32_t parent = kNoParent; // always lower index than this entry
    uint32_t nameOff = 0;        // offset into Index::names
    uint32_t foldOff = 0;        // offset into Index::folded
    uint16_t nameLen = 0;
    uint16_t foldLen = 0;
    uint8_t flags = 0;
    int64_t size = 0;            // files: bytes, folders: total of their contents
    int64_t mtime = 0;           // seconds since 1970-01-01 UTC
};

// Case folding used for case-insensitive matching (UTF-8 in, UTF-8 out).
std::string foldCase(std::string_view utf8);
// Appends the folded form of utf8 to out (no temporary for plain ASCII).
void foldInto(std::string_view utf8, std::string &out);

class Index {
public:
    std::vector<Entry> entries;
    std::string names;
    std::string folded;
    std::vector<uint32_t> byName; // entry ids sorted by folded name
    std::vector<uint32_t> roots;
    int64_t builtAtMs = 0;
    uint64_t fileCount = 0;
    uint64_t folderCount = 0;
    // True while a scan is still running: only the roots finished so far are in it.
    bool partial = false;

    size_t size() const { return entries.size(); }
    std::string_view name(uint32_t i) const {
        const Entry &e = entries[i];
        return std::string_view(names.data() + e.nameOff, e.nameLen);
    }
    std::string_view foldedName(uint32_t i) const {
        const Entry &e = entries[i];
        return std::string_view(folded.data() + e.foldOff, e.foldLen);
    }
    bool isDir(uint32_t i) const { return entries[i].flags & kIsDir; }

    // Full native path of entry i.
    std::string path(uint32_t i) const;
    // Path of the folder containing entry i ("" for a root).
    std::string parentPath(uint32_t i) const;
    // Appends the full path to out, using folded names when folded is true.
    void appendPath(uint32_t i, std::string &out, bool foldedNames) const;
    // Extension of entry i, folded, without the dot ("" for folders and none).
    std::string_view foldedExtension(uint32_t i) const;
    // Entry id for a full native path, or kNoParent.
    uint32_t find(std::string_view path) const;
};

using IndexPtr = std::shared_ptr<const Index>;

// Builds an Index. Parents must be added before their children.
class IndexBuilder {
public:
    IndexBuilder();
    uint32_t addRoot(std::string_view path, int64_t mtime);
    uint32_t add(uint32_t parent, std::string_view name, bool dir, int64_t size,
                 int64_t mtime, bool hidden);
    // Same as add, with the folded name already known (used when copying).
    uint32_t addFolded(uint32_t parent, std::string_view name, std::string_view foldedName,
                       uint8_t flags, int64_t size, int64_t mtime);
    size_t count() const { return m_index->entries.size(); }
    // The index being built (entries and names so far; byName not set yet).
    const Index &current() const { return *m_index; }
    // Sums folder sizes, sorts by name and returns the finished index.
    // presorted: an already name-sorted id list (live updates merge the old order).
    std::shared_ptr<Index> finish(std::vector<uint32_t> *presorted = nullptr);
    // A finished copy of everything added so far, marked partial; the builder carries on.
    // sorted: every id so far in name order (see mergeByName).
    std::shared_ptr<Index> snapshot(const std::vector<uint32_t> &sorted) const;

private:
    std::shared_ptr<Index> m_index;
};

// Sorts entry ids by folded name, then name (stable), on all cores.
void sortByName(const Index &ix, std::vector<uint32_t> &ids);

// Sorts the ids from sorted.size() up to ix.size() by name and merges them into
// sorted, so sorted then holds every id in name order. Used to publish each root
// as soon as it is scanned without re-sorting the roots before it.
void mergeByName(const Index &ix, std::vector<uint32_t> &sorted);

// Unicode NFC form of a UTF-8 string (unchanged when it is plain ASCII).
std::string toNfc(std::string_view utf8);

// Joins a directory path and a name with the native separator.
std::string joinPath(std::string_view dir, std::string_view name);

} // namespace us

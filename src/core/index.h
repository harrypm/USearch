// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The index is a flat array of entries with parent links, the same idea
// FSearch uses: no per-file heap objects, names in one shared string pool.
// An Index is immutable once published. Every change makes a new Index and swaps
// it in, so searches never wait for a scan.
//
// Entry ids are stable between live updates: a live update marks removed entries
// deleted, adds new ones at the end and copies only the blocks of entries it
// changes (copy-on-write). Everything else is shared with the index before it,
// which may be read straight from the index file (memory-mapped). Saving writes
// a compacted file again (see database.h).
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <stdexcept>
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
    kIsDeleted = 8, // removed by a live update; dropped when the index is next saved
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

// Read-only view of an array (in memory owned elsewhere, or in a mapped file).
template<typename T>
class ArrayView {
public:
    const T *begin() const { return m_p; }
    const T *end() const { return m_p + m_n; }
    const T *data() const { return m_p; }
    size_t size() const { return m_n; }
    bool empty() const { return m_n == 0; }
    const T &operator[](size_t i) const { return m_p[i]; }
    const T &back() const { return m_p[m_n - 1]; }
    const T &at(size_t i) const
    {
        if (i >= m_n)
            throw std::out_of_range("ArrayView::at");
        return m_p[i];
    }
    std::vector<T> toVector() const { return std::vector<T>(begin(), end()); }
    void bind(const T *p, size_t n)
    {
        m_p = p;
        m_n = n;
    }
    friend bool operator==(const ArrayView &a, const ArrayView &b)
    {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
    }
    friend bool operator==(const ArrayView &a, const std::vector<T> &b)
    {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
    }

private:
    const T *m_p = nullptr;
    size_t m_n = 0;
};

// The entries, in blocks of 4096. A block points into the base array (owned
// storage or the mapped index file) or is a private copy made by a live update.
// A derived table shares every block; writing copies a block first.
class EntryTable {
public:
    static constexpr unsigned kShift = 12;
    static constexpr size_t kBlock = size_t(1) << kShift;

    const Entry &operator[](size_t i) const { return m_blocks[i >> kShift][i & (kBlock - 1)]; }
    size_t size() const { return m_n; }
    bool empty() const { return m_n == 0; }

    // Every block points into p (n entries), nothing private.
    void bindBase(const Entry *p, size_t n);
    // The base array, when no block has been copied or added (one contiguous array).
    const Entry *contiguous() const { return m_private == 0 && m_n == m_baseN ? m_base : nullptr; }
    size_t privateBlocks() const { return m_private; }
    size_t privateBytes() const { return m_private * kBlock * sizeof(Entry); }

    // For a live update, before the new index is published:
    EntryTable derived() const;   // shares every block, writes copy
    Entry &mutableAt(size_t i);   // copies the block holding i once
    uint32_t append(const Entry &e);

private:
    void makeWritable(size_t block);

    std::vector<const Entry *> m_blocks;
    std::vector<std::shared_ptr<std::vector<Entry>>> m_own; // private copy of a block, or null
    std::vector<uint8_t> m_writable; // block copied by this table (not shared yet)
    const Entry *m_base = nullptr;
    size_t m_baseN = 0;
    size_t m_n = 0;
    size_t m_private = 0;
};

// A name pool: the base (owned storage or mapped file) plus names added by live
// updates (offsets from baseSize() on).
class NamePool {
public:
    std::string_view view(uint32_t off, uint32_t len) const
    {
        if (off < m_baseN)
            return std::string_view(m_base + off, len);
        return std::string_view(m_tail->data() + (off - m_baseN), len);
    }
    size_t size() const { return m_baseN + tailSize(); }
    size_t tailSize() const { return m_tail ? m_tail->size() : 0; }
    const char *base() const { return m_base; }
    size_t baseSize() const { return m_baseN; }
    void bindBase(const char *p, size_t n);

    // For a live update, before the new index is published:
    NamePool derived() const;
    uint32_t append(std::string_view s);

private:
    const char *m_base = nullptr;
    size_t m_baseN = 0;
    std::shared_ptr<std::string> m_tail;
    bool m_tailWritable = false;
};

// The arrays of an index built or loaded into memory.
struct IndexStorage {
    std::vector<Entry> entries;
    std::string names;
    std::string folded;
    std::vector<uint32_t> byName;
    std::vector<uint32_t> roots;
    size_t bytes() const
    {
        return entries.capacity() * sizeof(Entry) + names.capacity() + folded.capacity()
            + (byName.capacity() + roots.capacity()) * sizeof(uint32_t);
    }
};

// Keeps a memory-mapped index file open while an Index reads from it.
class MappedFile;

class Index {
public:
    Index() = default;
    Index(const Index &) = delete; // use derive(): the arrays are shared, not copied
    Index &operator=(const Index &) = delete;

    EntryTable entries;
    NamePool names;
    NamePool folded;
    ArrayView<uint32_t> byName; // base entries in name order (deleted ones included: skip them)
    // Entries added by live updates, in name order (deleted ones included: skip them).
    std::shared_ptr<const std::vector<uint32_t>> fresh;
    ArrayView<uint32_t> roots;

    // What the base arrays live in: one of these is set.
    std::shared_ptr<const IndexStorage> storage;
    std::shared_ptr<const MappedFile> mapped;
    void bindStorage(std::shared_ptr<const IndexStorage> st);

    int64_t builtAtMs = 0;
    uint64_t fileCount = 0;
    uint64_t folderCount = 0;
    uint64_t deleted = 0; // entries marked kIsDeleted
    // True while a scan is still running: only the roots finished so far are in it.
    bool partial = false;

    size_t size() const { return entries.size(); }
    // Entries that are not deleted (what a saved copy holds).
    size_t liveCount() const { return size_t(entries.size() - deleted); }
    bool isDeleted(uint32_t i) const { return entries[i].flags & kIsDeleted; }
    std::string_view name(uint32_t i) const
    {
        const Entry &e = entries[i];
        return names.view(e.nameOff, e.nameLen);
    }
    std::string_view foldedName(uint32_t i) const
    {
        const Entry &e = entries[i];
        return folded.view(e.foldOff, e.foldLen);
    }
    bool isDir(uint32_t i) const { return entries[i].flags & kIsDir; }

    // Read in place from the index file (most of it is not in process memory).
    bool isMapped() const { return mapped != nullptr; }
    // Has live-update changes on top of its base (saving compacts them).
    bool layered() const
    {
        return deleted || (fresh && !fresh->empty()) || entries.privateBlocks() || names.tailSize()
            || folded.tailSize();
    }
    // Bytes of index data, wherever it lives.
    size_t dataBytes() const;
    // Bytes this index holds in process memory (small for a mapped index).
    size_t memoryBytes() const;
    // Bytes of live-update changes held in memory on top of the base.
    size_t changeBytes() const;

    // A new index sharing everything with this one, for a live update to change.
    std::shared_ptr<Index> derive() const;

    // Every entry that is not deleted, in name order (base order merged with fresh).
    template<typename F>
    void forEachByName(F &&f) const;
    // True if a comes before b in name order (folded name, then name).
    bool nameLess(uint32_t a, uint32_t b) const
    {
        const int c = foldedName(a).compare(foldedName(b));
        if (c != 0)
            return c < 0;
        return name(a) < name(b);
    }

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

template<typename F>
void Index::forEachByName(F &&f) const
{
    static const std::vector<uint32_t> none;
    const std::vector<uint32_t> &add = fresh ? *fresh : none;
    size_t a = 0, b = 0;
    while (a < byName.size() || b < add.size()) {
        uint32_t id;
        // Equal names: the base entry first (it has the lower id), like a full sort.
        if (b == add.size() || (a < byName.size() && !nameLess(add[b], byName[a])))
            id = byName[a++];
        else
            id = add[b++];
        if (!(entries[id].flags & kIsDeleted))
            f(id);
    }
}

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
    size_t count() const { return m_st->entries.size(); }
    // The index being built (entries and names so far; byName not set yet).
    // Valid until the next add.
    const Index &current();
    // Sums folder sizes, sorts by name and returns the finished index.
    // presorted: an already name-sorted id list.
    std::shared_ptr<Index> finish(std::vector<uint32_t> *presorted = nullptr);
    // A finished copy of everything added so far, marked partial; the builder carries on.
    // sorted: every id so far in name order (see mergeByName).
    std::shared_ptr<Index> snapshot(const std::vector<uint32_t> &sorted) const;

private:
    std::shared_ptr<IndexStorage> m_st;
    Index m_view; // current()
};

// A compacted copy of ix that lives entirely in memory: no deleted entries, no
// changes on top (used to leave a mapped file, and to compact in memory).
std::shared_ptr<Index> copyToMemory(const Index &ix);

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

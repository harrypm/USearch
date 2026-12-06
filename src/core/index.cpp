// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "index.h"

#include <QString>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>

namespace us {

std::string foldCase(std::string_view s)
{
    bool ascii = true;
    for (unsigned char c : s) {
        if (c >= 0x80) {
            ascii = false;
            break;
        }
    }
    if (ascii) {
        std::string out(s);
        for (char &c : out) {
            if (c >= 'A' && c <= 'Z')
                c = char(c + 32);
        }
        return out;
    }
    // NFC so decomposed names (macOS) and composed typing (everywhere) compare equal.
    const QByteArray b = QString::fromUtf8(s.data(), qsizetype(s.size()))
                             .normalized(QString::NormalizationForm_C)
                             .toCaseFolded()
                             .toUtf8();
    return std::string(b.constData(), size_t(b.size()));
}

void foldInto(std::string_view s, std::string &out)
{
    const size_t start = out.size();
    out.append(s.data(), s.size());
    for (size_t i = start; i < out.size(); ++i) {
        const unsigned char c = (unsigned char)out[i];
        if (c >= 0x80) {
            out.resize(start);
            out += foldCase(s);
            return;
        }
        if (c >= 'A' && c <= 'Z')
            out[i] = char(c + 32);
    }
}

std::string toNfc(std::string_view s)
{
    for (unsigned char c : s) {
        if (c >= 0x80) {
            const QByteArray b = QString::fromUtf8(s.data(), qsizetype(s.size()))
                                     .normalized(QString::NormalizationForm_C)
                                     .toUtf8();
            return std::string(b.constData(), size_t(b.size()));
        }
    }
    return std::string(s);
}

std::string joinPath(std::string_view dir, std::string_view name)
{
    std::string out;
    out.reserve(dir.size() + name.size() + 1);
    out.append(dir);
    if (!out.empty() && out.back() != kSep && out.back() != '/')
        out.push_back(kSep);
    out.append(name);
    return out;
}

void Index::appendPath(uint32_t i, std::string &out, bool foldedNames) const
{
    uint32_t chain[512];
    int n = 0;
    for (uint32_t c = i; c != kNoParent && n < 512; c = entries[c].parent)
        chain[n++] = c;
    for (int k = n - 1; k >= 0; --k) {
        const std::string_view part = foldedNames ? foldedName(chain[k]) : name(chain[k]);
        if (k != n - 1 && !out.empty() && out.back() != kSep && out.back() != '/')
            out.push_back(kSep);
        out.append(part);
    }
}

std::string Index::path(uint32_t i) const
{
    std::string out;
    appendPath(i, out, false);
    return out;
}

std::string Index::parentPath(uint32_t i) const
{
    const uint32_t p = entries[i].parent;
    if (p == kNoParent)
        return std::string();
    return path(p);
}

std::string_view Index::foldedExtension(uint32_t i) const
{
    if (isDir(i))
        return {};
    const std::string_view n = foldedName(i);
    const size_t dot = n.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 == n.size())
        return {};
    return n.substr(dot + 1);
}

uint32_t Index::find(std::string_view p) const
{
    for (uint32_t r : roots) {
        const std::string_view rn = name(r);
        if (p.size() < rn.size() || p.compare(0, rn.size(), rn) != 0)
            continue;
        std::string_view rest = p.substr(rn.size());
        if (!rest.empty() && rest.front() != kSep && rest.front() != '/' && rn.back() != kSep
            && rn.back() != '/')
            continue;
        uint32_t cur = r;
        while (!rest.empty()) {
            while (!rest.empty() && (rest.front() == kSep || rest.front() == '/'))
                rest.remove_prefix(1);
            if (rest.empty())
                break;
            size_t end = rest.find_first_of(kSep == '/' ? "/" : "\\/");
            const std::string_view comp = rest.substr(0, end);
            rest = end == std::string_view::npos ? std::string_view() : rest.substr(end);
            uint32_t found = kNoParent;
            // Children always have a higher id than their parent.
            for (uint32_t c = cur + 1; c < entries.size(); ++c) {
                if (entries[c].parent == cur && !(entries[c].flags & kIsDeleted) && name(c) == comp) {
                    found = c;
                    break;
                }
            }
            if (found == kNoParent)
                return kNoParent;
            cur = found;
        }
        return cur;
    }
    return kNoParent;
}

// ---------------------------------------------------------------- EntryTable

void EntryTable::bindBase(const Entry *p, size_t n)
{
    m_base = p;
    m_baseN = n;
    m_n = n;
    const size_t blocks = (n + kBlock - 1) / kBlock;
    m_blocks.resize(blocks);
    for (size_t k = 0; k < blocks; ++k)
        m_blocks[k] = p + k * kBlock;
    m_own.assign(blocks, nullptr);
    m_writable.assign(blocks, 0);
    m_private = 0;
}

EntryTable EntryTable::derived() const
{
    EntryTable t = *this;
    t.m_writable.assign(m_writable.size(), 0); // every block is shared now
    return t;
}

void EntryTable::makeWritable(size_t k)
{
    if (m_writable[k])
        return;
    const size_t len = std::min(kBlock, m_n - k * kBlock);
    auto v = std::make_shared<std::vector<Entry>>();
    v->reserve(kBlock); // appends never move it
    v->assign(m_blocks[k], m_blocks[k] + len);
    if (!m_own[k])
        ++m_private;
    m_own[k] = v;
    m_blocks[k] = v->data();
    m_writable[k] = 1;
}

Entry &EntryTable::mutableAt(size_t i)
{
    const size_t k = i >> kShift;
    makeWritable(k);
    return (*m_own[k])[i & (kBlock - 1)];
}

uint32_t EntryTable::append(const Entry &e)
{
    const size_t i = m_n;
    const size_t k = i >> kShift;
    if (k == m_blocks.size()) {
        auto v = std::make_shared<std::vector<Entry>>();
        v->reserve(kBlock);
        m_blocks.push_back(v->data());
        m_own.push_back(v);
        m_writable.push_back(1);
        ++m_private;
    } else {
        makeWritable(k); // the last block, partly filled
    }
    m_own[k]->push_back(e);
    m_blocks[k] = m_own[k]->data();
    ++m_n;
    return uint32_t(i);
}

// ---------------------------------------------------------------- NamePool

void NamePool::bindBase(const char *p, size_t n)
{
    m_base = p;
    m_baseN = n;
    m_tail.reset();
    m_tailWritable = false;
}

NamePool NamePool::derived() const
{
    NamePool p = *this;
    p.m_tailWritable = false;
    return p;
}

uint32_t NamePool::append(std::string_view s)
{
    if (!m_tailWritable) {
        // Copy the names added so far (an older index still reads the old copy).
        auto t = std::make_shared<std::string>();
        if (m_tail) {
            t->reserve(m_tail->size() + 64 * 1024);
            t->assign(*m_tail);
        }
        m_tail = t;
        m_tailWritable = true;
    }
    const uint32_t off = uint32_t(m_baseN + m_tail->size());
    m_tail->append(s.data(), s.size());
    return off;
}

// ---------------------------------------------------------------- Index

void Index::bindStorage(std::shared_ptr<const IndexStorage> st)
{
    entries.bindBase(st->entries.data(), st->entries.size());
    names.bindBase(st->names.data(), st->names.size());
    folded.bindBase(st->folded.data(), st->folded.size());
    byName.bind(st->byName.data(), st->byName.size());
    roots.bind(st->roots.data(), st->roots.size());
    fresh.reset();
    deleted = 0;
    mapped.reset();
    storage = std::move(st);
}

size_t Index::dataBytes() const
{
    return entries.size() * sizeof(Entry) + names.size() + folded.size()
        + (byName.size() + (fresh ? fresh->size() : 0) + roots.size()) * sizeof(uint32_t);
}

size_t Index::changeBytes() const
{
    return entries.privateBytes() + names.tailSize() + folded.tailSize()
        + (fresh ? fresh->size() * sizeof(uint32_t) : 0);
}

size_t Index::memoryBytes() const
{
    return (storage ? storage->bytes() : 0) + changeBytes();
}

std::shared_ptr<Index> Index::derive() const
{
    auto ix = std::make_shared<Index>();
    ix->entries = entries.derived();
    ix->names = names.derived();
    ix->folded = folded.derived();
    ix->byName = byName;
    ix->fresh = fresh;
    ix->roots = roots;
    ix->storage = storage;
    ix->mapped = mapped;
    ix->builtAtMs = builtAtMs;
    ix->fileCount = fileCount;
    ix->folderCount = folderCount;
    ix->deleted = deleted;
    ix->partial = partial;
    return ix;
}

// ---------------------------------------------------------------- IndexBuilder

IndexBuilder::IndexBuilder()
    : m_st(std::make_shared<IndexStorage>())
{
}

const Index &IndexBuilder::current()
{
    // byName is not set while building; the rest is what has been added so far.
    m_view.entries.bindBase(m_st->entries.data(), m_st->entries.size());
    m_view.names.bindBase(m_st->names.data(), m_st->names.size());
    m_view.folded.bindBase(m_st->folded.data(), m_st->folded.size());
    m_view.roots.bind(m_st->roots.data(), m_st->roots.size());
    return m_view;
}

uint32_t IndexBuilder::addRoot(std::string_view path, int64_t mtime)
{
    const std::string f = foldCase(path);
    const uint32_t id = addFolded(kNoParent, path, f, kIsDir | kIsRoot, 0, mtime);
    m_st->roots.push_back(id);
    return id;
}

uint32_t IndexBuilder::add(uint32_t parent, std::string_view name, bool dir, int64_t size,
                           int64_t mtime, bool hidden)
{
    IndexStorage &st = *m_st;
    Entry e;
    e.parent = parent;
    e.nameOff = uint32_t(st.names.size());
    e.nameLen = uint16_t(std::min<size_t>(name.size(), 0xFFFF));
    st.names.append(name.data(), e.nameLen);
    e.foldOff = uint32_t(st.folded.size());
    foldInto(name.substr(0, e.nameLen), st.folded); // no temporary string
    e.foldLen = uint16_t(std::min<size_t>(st.folded.size() - e.foldOff, 0xFFFF));
    st.folded.resize(e.foldOff + e.foldLen);
    e.flags = uint8_t((dir ? kIsDir : 0) | (hidden ? kIsHidden : 0));
    e.size = dir ? 0 : size;
    e.mtime = mtime;
    st.entries.push_back(e);
    return uint32_t(st.entries.size() - 1);
}

uint32_t IndexBuilder::addFolded(uint32_t parent, std::string_view name,
                                 std::string_view foldedName, uint8_t flags, int64_t size,
                                 int64_t mtime)
{
    IndexStorage &st = *m_st;
    Entry e;
    e.parent = parent;
    e.nameOff = uint32_t(st.names.size());
    e.nameLen = uint16_t(std::min<size_t>(name.size(), 0xFFFF));
    e.foldOff = uint32_t(st.folded.size());
    e.foldLen = uint16_t(std::min<size_t>(foldedName.size(), 0xFFFF));
    e.flags = flags;
    e.size = (flags & kIsDir) ? 0 : size;
    e.mtime = mtime;
    st.names.append(name.data(), e.nameLen);
    st.folded.append(foldedName.data(), e.foldLen);
    st.entries.push_back(e);
    return uint32_t(st.entries.size() - 1);
}

void sortByName(const Index &ix, std::vector<uint32_t> &ids)
{
    // Stable, so equal names keep id order. Sorted in parallel chunks, then merged.
    auto less = [&ix](uint32_t a, uint32_t b) { return ix.nameLess(a, b); };
    const size_t n = ids.size();
    size_t parts = std::min<size_t>(16, std::max(1u, std::thread::hardware_concurrency()));
    if (n < 100000)
        parts = 1;
    std::vector<size_t> bounds(parts + 1);
    for (size_t k = 0; k <= parts; ++k)
        bounds[k] = n * k / parts;
    {
        std::vector<std::thread> pool;
        for (size_t k = 1; k < parts; ++k)
            pool.emplace_back([&, k] { std::stable_sort(ids.begin() + long(bounds[k]), ids.begin() + long(bounds[k + 1]), less); });
        std::stable_sort(ids.begin(), ids.begin() + long(bounds[1]), less);
        for (std::thread &t : pool)
            t.join();
    }
    std::vector<uint32_t> tmp(n);
    while (bounds.size() > 2) {
        std::vector<size_t> next;
        std::vector<std::thread> pool;
        for (size_t k = 0; k + 1 < bounds.size(); k += 2) {
            next.push_back(bounds[k]);
            if (k + 2 < bounds.size()) {
                const size_t lo = bounds[k], mid = bounds[k + 1], hi = bounds[k + 2];
                pool.emplace_back([&, lo, mid, hi] {
                    std::merge(ids.begin() + long(lo), ids.begin() + long(mid), ids.begin() + long(mid),
                               ids.begin() + long(hi), tmp.begin() + long(lo), less);
                });
            } else {
                const size_t lo = bounds[k], hi = bounds[k + 1];
                std::copy(ids.begin() + long(lo), ids.begin() + long(hi), tmp.begin() + long(lo));
            }
        }
        next.push_back(bounds.back());
        for (std::thread &t : pool)
            t.join();
        ids.swap(tmp);
        bounds.swap(next);
    }
}

void mergeByName(const Index &ix, std::vector<uint32_t> &sorted)
{
    const size_t done = sorted.size();
    const size_t n = ix.size();
    if (done >= n)
        return;
    std::vector<uint32_t> fresh(n - done);
    for (size_t i = done; i < n; ++i)
        fresh[i - done] = uint32_t(i);
    sortByName(ix, fresh);
    // Same order as sortByName over all ids: folded name, then name, then id
    // (every id already in sorted is lower than every fresh one).
    std::vector<uint32_t> out(n);
    std::merge(sorted.begin(), sorted.end(), fresh.begin(), fresh.end(), out.begin(),
               [&ix](uint32_t a, uint32_t b) { return ix.nameLess(a, b); });
    sorted.swap(out);
}

namespace {

// Children have higher ids than parents, so one backwards pass sums folders.
void sumFolders(IndexStorage &st, uint64_t &files, uint64_t &folders)
{
    std::vector<Entry> &entries = st.entries;
    for (size_t i = entries.size(); i-- > 0;) {
        const Entry &e = entries[i];
        if (e.parent != kNoParent)
            entries[e.parent].size += e.size;
        if (e.flags & kIsDir) {
            if (!(e.flags & kIsRoot))
                ++folders;
        } else {
            ++files;
        }
    }
}

int64_t nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // namespace

std::shared_ptr<Index> copyToMemory(const Index &src)
{
    // Compacts: deleted entries are dropped and ids renumbered (parents stay first).
    const size_t n = src.size();
    std::vector<uint32_t> remap(n, kNoParent);
    uint32_t live = 0;
    size_t nameBytes = 0, foldBytes = 0;
    for (size_t i = 0; i < n; ++i) {
        const Entry &e = src.entries[i];
        if (e.flags & kIsDeleted)
            continue;
        remap[i] = live++;
        nameBytes += e.nameLen;
        foldBytes += e.foldLen;
    }
    auto st = std::make_shared<IndexStorage>();
    st->entries.reserve(live);
    st->names.reserve(nameBytes);
    st->folded.reserve(foldBytes);
    for (size_t i = 0; i < n; ++i) {
        Entry e = src.entries[i];
        if (e.flags & kIsDeleted)
            continue;
        const std::string_view nm = src.names.view(e.nameOff, e.nameLen);
        const std::string_view fd = src.folded.view(e.foldOff, e.foldLen);
        e.parent = e.parent == kNoParent ? kNoParent : remap[e.parent];
        e.nameOff = uint32_t(st->names.size());
        e.foldOff = uint32_t(st->folded.size());
        st->names.append(nm.data(), nm.size());
        st->folded.append(fd.data(), fd.size());
        st->entries.push_back(e);
    }
    st->byName.reserve(live);
    src.forEachByName([&](uint32_t id) { st->byName.push_back(remap[id]); });
    st->roots.reserve(src.roots.size());
    for (uint32_t r : src.roots)
        st->roots.push_back(remap[r]);
    auto ix = std::make_shared<Index>();
    ix->bindStorage(std::move(st));
    ix->builtAtMs = src.builtAtMs;
    ix->fileCount = src.fileCount;
    ix->folderCount = src.folderCount;
    ix->partial = src.partial;
    return ix;
}

std::shared_ptr<Index> IndexBuilder::snapshot(const std::vector<uint32_t> &sorted) const
{
    const IndexStorage &src = *m_st;
    auto st = std::make_shared<IndexStorage>();
    st->entries = src.entries;
    st->names = src.names;
    st->folded = src.folded;
    st->roots = src.roots;
    st->byName.assign(sorted.begin(), sorted.begin() + long(std::min(sorted.size(), src.entries.size())));
    auto ix = std::make_shared<Index>();
    sumFolders(*st, ix->fileCount, ix->folderCount);
    ix->bindStorage(std::move(st));
    ix->partial = true;
    ix->builtAtMs = nowMs();
    return ix;
}

std::shared_ptr<Index> IndexBuilder::finish(std::vector<uint32_t> *presorted)
{
    IndexStorage &st = *m_st;
    const size_t n = st.entries.size();
    auto ix = std::make_shared<Index>();
    sumFolders(st, ix->fileCount, ix->folderCount);
    if (presorted && presorted->size() == n) {
        st.byName = std::move(*presorted);
    } else {
        std::vector<uint32_t> order(n);
        for (size_t i = 0; i < n; ++i)
            order[i] = uint32_t(i);
        sortByName(current(), order);
        st.byName = std::move(order);
    }
    st.names.shrink_to_fit();
    st.folded.shrink_to_fit();
    st.entries.shrink_to_fit();
    ix->bindStorage(m_st);
    ix->builtAtMs = nowMs();
    m_st = std::make_shared<IndexStorage>();
    return ix;
}

} // namespace us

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
                if (entries[c].parent == cur && name(c) == comp) {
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

IndexBuilder::IndexBuilder()
    : m_index(std::make_shared<Index>())
{
}

uint32_t IndexBuilder::addRoot(std::string_view path, int64_t mtime)
{
    const std::string f = foldCase(path);
    const uint32_t id = addFolded(kNoParent, path, f, kIsDir | kIsRoot, 0, mtime);
    m_index->roots.push_back(id);
    return id;
}

uint32_t IndexBuilder::add(uint32_t parent, std::string_view name, bool dir, int64_t size,
                           int64_t mtime, bool hidden)
{
    Index &ix = *m_index;
    Entry e;
    e.parent = parent;
    e.nameOff = uint32_t(ix.names.size());
    e.nameLen = uint16_t(std::min<size_t>(name.size(), 0xFFFF));
    ix.names.append(name.data(), e.nameLen);
    e.foldOff = uint32_t(ix.folded.size());
    foldInto(name.substr(0, e.nameLen), ix.folded); // no temporary string
    e.foldLen = uint16_t(std::min<size_t>(ix.folded.size() - e.foldOff, 0xFFFF));
    ix.folded.resize(e.foldOff + e.foldLen);
    e.flags = uint8_t((dir ? kIsDir : 0) | (hidden ? kIsHidden : 0));
    e.size = dir ? 0 : size;
    e.mtime = mtime;
    ix.entries.push_back(e);
    return uint32_t(ix.entries.size() - 1);
}

uint32_t IndexBuilder::addFolded(uint32_t parent, std::string_view name,
                                 std::string_view foldedName, uint8_t flags, int64_t size,
                                 int64_t mtime)
{
    Index &ix = *m_index;
    Entry e;
    e.parent = parent;
    e.nameOff = uint32_t(ix.names.size());
    e.nameLen = uint16_t(std::min<size_t>(name.size(), 0xFFFF));
    e.foldOff = uint32_t(ix.folded.size());
    e.foldLen = uint16_t(std::min<size_t>(foldedName.size(), 0xFFFF));
    e.flags = flags;
    e.size = (flags & kIsDir) ? 0 : size;
    e.mtime = mtime;
    ix.names.append(name.data(), e.nameLen);
    ix.folded.append(foldedName.data(), e.foldLen);
    ix.entries.push_back(e);
    return uint32_t(ix.entries.size() - 1);
}

void sortByName(const Index &ix, std::vector<uint32_t> &ids)
{
    // Stable, so equal names keep id order. Sorted in parallel chunks, then merged.
    auto less = [&ix](uint32_t a, uint32_t b) {
        const int c = ix.foldedName(a).compare(ix.foldedName(b));
        if (c != 0)
            return c < 0;
        return ix.name(a) < ix.name(b);
    };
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
    auto less = [&ix](uint32_t a, uint32_t b) {
        const int c = ix.foldedName(a).compare(ix.foldedName(b));
        if (c != 0)
            return c < 0;
        return ix.name(a) < ix.name(b);
    };
    std::vector<uint32_t> out(n);
    std::merge(sorted.begin(), sorted.end(), fresh.begin(), fresh.end(), out.begin(), less);
    sorted.swap(out);
}

std::shared_ptr<Index> IndexBuilder::snapshot(const std::vector<uint32_t> &sorted) const
{
    const Index &src = *m_index;
    auto ix = std::make_shared<Index>();
    ix->entries = src.entries;
    ix->names = src.names;
    ix->folded = src.folded;
    ix->roots = src.roots;
    ix->byName = sorted;
    ix->byName.resize(std::min(sorted.size(), src.entries.size()));
    const size_t n = ix->entries.size();
    for (size_t i = n; i-- > 0;) {
        const Entry &e = ix->entries[i];
        if (e.parent != kNoParent)
            ix->entries[e.parent].size += e.size;
        if (e.flags & kIsDir) {
            if (!(e.flags & kIsRoot))
                ++ix->folderCount;
        } else {
            ++ix->fileCount;
        }
    }
    ix->partial = true;
    ix->builtAtMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();
    return ix;
}

std::shared_ptr<Index> IndexBuilder::finish(std::vector<uint32_t> *presorted)
{
    Index &ix = *m_index;
    const size_t n = ix.entries.size();
    // Children have higher ids than parents, so one backwards pass sums folders.
    for (size_t i = n; i-- > 0;) {
        const Entry &e = ix.entries[i];
        if (e.parent != kNoParent)
            ix.entries[e.parent].size += e.size;
        if (e.flags & kIsDir) {
            if (!(e.flags & kIsRoot))
                ++ix.folderCount;
        } else {
            ++ix.fileCount;
        }
    }
    if (presorted && presorted->size() == n) {
        ix.byName = std::move(*presorted);
    } else {
        ix.byName.resize(n);
        for (size_t i = 0; i < n; ++i)
            ix.byName[i] = uint32_t(i);
        sortByName(ix, ix.byName);
    }
    ix.builtAtMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                       .count();
    ix.names.shrink_to_fit();
    ix.folded.shrink_to_fit();
    ix.entries.shrink_to_fit();
    auto out = m_index;
    m_index = std::make_shared<Index>();
    return out;
}

} // namespace us

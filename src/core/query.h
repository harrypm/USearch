// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Query syntax (FSearch / Everything style):
//   foo bar          both (AND)          foo | bar, foo OR bar   either
//   !foo, NOT foo    not                 ( ... )                 grouping
//   "a b"            literal with spaces *.mp4, img_??.jpg       wildcards (whole name)
//   a/b or a\b       matches the full path
//   ext:mp4;mkv  file:  folder:  size:>1mb  size:10kb..2mb  size:large
//   dm:today  dm:2024  dm:2024-05  dm:>2024-01-01  dm:2024-01..2024-03
//   path:  nopath:  case:  nocase:  regex:  exact:  parent:<folder>
//   dupe:  dupe:name  dupe:size   only entries that have duplicates (default: same name and size)
//   pinned:                       only pinned entries
// A result filter (SearchOptions::filter, see resultFilters()) is ANDed with the query.
#pragma once

#include "index.h"

#include <QString>

#include <memory>
#include <string>
#include <vector>

namespace us {

struct SearchOptions {
    bool matchCase = false;
    bool matchPath = false;
    bool regex = false; // the whole query is one regular expression
    // Result filter (View > Show Filter), e.g. "ext:mp3;flac" or "folder:". Parsed on its
    // own with the normal syntax and ANDed with the query, so it also works in regex mode.
    QString filter;
};

// The result filters of the filter drop-down, as in FSearch: All, Folders, Files,
// Applications, Archives, Audio, Documents, Pictures, Videos.
struct ResultFilter {
    QString id;    // stable key for the settings, e.g. "audio"
    QString name;  // English name (the GUI translates it)
    QString query; // empty for "all"
};
const std::vector<ResultFilter> &resultFilters();
// The query of a filter id ("" for "all" or an unknown id).
QString resultFilterQuery(const QString &id);

// Per-thread scratch space for matching.
struct MatchScratch {
    std::string path;
    uint32_t pathFor = kNoParent;
    bool pathFolded = false;
    std::string parent;
    uint32_t parentFor = kNoParent;
    bool parentFolded = false;
    QString text;
};

struct QueryNode;

// What makes two entries duplicates (dupe: keyword).
enum DupeFlags : uint8_t { kDupeName = 1, kDupeSize = 2 };

class Query {
public:
    Query();
    ~Query();
    static std::shared_ptr<const Query> parse(const QString &text, const SearchOptions &opt,
                                              QString *error = nullptr);
    bool matchesEverything() const;
    // DupeFlags from a dupe: term (0 = not a duplicate search).
    uint8_t dupeMode() const { return m_dupe; }
    // True when the query has a pinned: term.
    bool pinnedOnly() const { return m_pinnedOnly; }
    bool matches(const Index &ix, uint32_t i, MatchScratch &s) const;
    // Readable form of the parsed tree (used by tests).
    std::string describe() const;

private:
    std::unique_ptr<QueryNode> m_root;
    uint8_t m_dupe = 0;
    bool m_pinnedOnly = false;
};

using QueryPtr = std::shared_ptr<const Query>;

// Helpers shared with the GUI and CLI.
bool parseSizeFilter(const QString &s, int64_t *lo, int64_t *hi);
bool parseDateFilter(const QString &s, int64_t *lo, int64_t *hi);
QString formatSize(int64_t bytes);

} // namespace us

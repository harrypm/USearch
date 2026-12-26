// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "query.h"

#include "scanner.h"

#include <QDate>
#include <QDateTime>
#include <QLocale>
#include <QRegularExpression>

#include <climits>
#include <vector>

namespace us {

struct QueryNode {
    enum Kind { And, Or, Not, Text, Wild, Regex, Ext, Files, Folders, Size, Date, Parent, True, False };
    Kind kind = True;
    std::vector<std::unique_ptr<QueryNode>> kids;
    std::string text;
    bool caseSensitive = false;
    bool onPath = false;
    std::vector<std::string> exts;
    int64_t lo = LLONG_MIN;
    int64_t hi = LLONG_MAX;
    QRegularExpression re;
};

namespace {

std::string toStd(const QString &s)
{
    const QByteArray b = s.toUtf8();
    return std::string(b.constData(), size_t(b.size()));
}

using NodePtr = std::unique_ptr<QueryNode>;

NodePtr make(QueryNode::Kind k)
{
    auto n = std::make_unique<QueryNode>();
    n->kind = k;
    return n;
}

struct Token {
    enum Type { Word, LParen, RParen, Or, Not } type;
    QString text;
    int quotedFrom = INT_MAX; // index in text where quoted characters begin
};

std::vector<Token> tokenize(const QString &q)
{
    std::vector<Token> out;
    int depth = 0;
    int i = 0;
    const int n = int(q.size());
    while (i < n) {
        const QChar c = q.at(i);
        if (c.isSpace()) {
            ++i;
            continue;
        }
        if (c == QLatin1Char('(')) {
            out.push_back({Token::LParen, {}, INT_MAX});
            ++depth;
            ++i;
            continue;
        }
        if (c == QLatin1Char(')') && depth > 0) {
            out.push_back({Token::RParen, {}, INT_MAX});
            --depth;
            ++i;
            continue;
        }
        if (c == QLatin1Char('|')) {
            out.push_back({Token::Or, {}, INT_MAX});
            ++i;
            continue;
        }
        if (c == QLatin1Char('!')) {
            out.push_back({Token::Not, {}, INT_MAX});
            ++i;
            continue;
        }
        Token t{Token::Word, {}, INT_MAX};
        bool quoted = false;
        while (i < n) {
            const QChar d = q.at(i);
            if (d == QLatin1Char('"')) {
                quoted = !quoted;
                if (t.quotedFrom == INT_MAX)
                    t.quotedFrom = int(t.text.size());
                ++i;
                continue;
            }
            if (!quoted && (d.isSpace() || d == QLatin1Char('|')))
                break;
            if (!quoted && d == QLatin1Char(')') && depth > 0)
                break;
            t.text += d;
            ++i;
        }
        if (t.quotedFrom == INT_MAX) {
            if (t.text == QLatin1String("OR")) {
                out.push_back({Token::Or, {}, INT_MAX});
                continue;
            }
            if (t.text == QLatin1String("AND"))
                continue;
            if (t.text == QLatin1String("NOT")) {
                out.push_back({Token::Not, {}, INT_MAX});
                continue;
            }
        }
        out.push_back(t);
    }
    return out;
}

struct Flags {
    bool matchCase;
    bool matchPath;
    bool regex = false;
    bool exact = false;
};

bool hasPathSep(const QString &s)
{
#ifdef _WIN32
    return s.contains(QLatin1Char('/')) || s.contains(QLatin1Char('\\'));
#else
    return s.contains(QLatin1Char('/'));
#endif
}

NodePtr textTerm(QString s, const Flags &f, QString *err)
{
    s = s.normalized(QString::NormalizationForm_C);
    const bool onPath = f.matchPath || (!f.regex && hasPathSep(s));
#ifdef _WIN32
    if (onPath && !f.regex)
        s.replace(QLatin1Char('/'), QLatin1Char('\\'));
#endif
    if (f.regex) {
        auto n = make(QueryNode::Regex);
        n->onPath = onPath;
        n->re = QRegularExpression(s, f.matchCase ? QRegularExpression::NoPatternOption
                                                  : QRegularExpression::CaseInsensitiveOption);
        if (!n->re.isValid()) {
            if (err)
                *err = QStringLiteral("Bad regex: %1").arg(n->re.errorString());
            return make(QueryNode::False);
        }
        n->re.optimize();
        n->text = toStd(s);
        return n;
    }
    if (s.isEmpty())
        return make(QueryNode::True);
    const bool wild = f.exact || s.contains(QLatin1Char('*')) || s.contains(QLatin1Char('?'));
    auto n = make(wild ? QueryNode::Wild : QueryNode::Text);
    n->onPath = onPath;
    n->caseSensitive = f.matchCase;
    n->text = f.matchCase ? toStd(s) : foldCase(toStd(s));
    return n;
}

NodePtr andOf(NodePtr a, NodePtr b)
{
    auto n = make(QueryNode::And);
    n->kids.push_back(std::move(a));
    n->kids.push_back(std::move(b));
    return n;
}

NodePtr wordTerm(const Token &t, const SearchOptions &opt, QString *err)
{
    Flags f{opt.matchCase, opt.matchPath};
    QString s = t.text;
    int quotedFrom = t.quotedFrom;
    // Modifier and function prefixes, e.g. case:path:foo or ext:mp4.
    for (;;) {
        const int colon = int(s.indexOf(QLatin1Char(':')));
        if (colon <= 0 || colon >= quotedFrom)
            break;
        const QString key = s.left(colon).toLower();
        const QString arg = s.mid(colon + 1);
        auto consume = [&]() {
            s = arg;
            quotedFrom = quotedFrom == INT_MAX ? INT_MAX : quotedFrom - colon - 1;
        };
        if (key == QLatin1String("case")) {
            f.matchCase = true;
            consume();
        } else if (key == QLatin1String("nocase")) {
            f.matchCase = false;
            consume();
        } else if (key == QLatin1String("path")) {
            f.matchPath = true;
            consume();
        } else if (key == QLatin1String("nopath")) {
            f.matchPath = false;
            consume();
        } else if (key == QLatin1String("regex")) {
            f.regex = true;
            consume();
        } else if (key == QLatin1String("exact") || key == QLatin1String("wfn")) {
            f.exact = true;
            consume();
        } else if (key == QLatin1String("ext")) {
            auto n = make(QueryNode::Ext);
            for (const QString &e : arg.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
                QString x = e.trimmed();
                if (x.startsWith(QLatin1Char('.')))
                    x.remove(0, 1);
                if (!x.isEmpty())
                    n->exts.push_back(foldCase(toStd(x)));
            }
            return n;
        } else if (key == QLatin1String("file") || key == QLatin1String("files")) {
            consume();
            NodePtr t2 = make(QueryNode::Files);
            return s.isEmpty() ? std::move(t2) : andOf(std::move(t2), textTerm(s, f, err));
        } else if (key == QLatin1String("folder") || key == QLatin1String("folders")) {
            consume();
            NodePtr t2 = make(QueryNode::Folders);
            return s.isEmpty() ? std::move(t2) : andOf(std::move(t2), textTerm(s, f, err));
        } else if (key == QLatin1String("size")) {
            auto n = make(QueryNode::Size);
            if (!parseSizeFilter(arg, &n->lo, &n->hi)) {
                if (err)
                    *err = QStringLiteral("Bad size filter: %1").arg(arg);
                return make(QueryNode::False);
            }
            return n;
        } else if (key == QLatin1String("dm") || key == QLatin1String("datemodified")) {
            auto n = make(QueryNode::Date);
            if (!parseDateFilter(arg, &n->lo, &n->hi)) {
                if (err)
                    *err = QStringLiteral("Bad date filter: %1").arg(arg);
                return make(QueryNode::False);
            }
            return n;
        } else if (key == QLatin1String("parent") || key == QLatin1String("infolder")) {
            auto n = make(QueryNode::Parent);
            const std::string p = normalizePath(arg);
            n->caseSensitive = f.matchCase;
            n->text = f.matchCase ? p : foldCase(p);
            return n;
        } else {
            break; // "C:" or "12:30" etc. are plain text
        }
    }
    return textTerm(s, f, err);
}

class Parser {
public:
    Parser(std::vector<Token> t, const SearchOptions &o, QString *e)
        : toks(std::move(t))
        , opt(o)
        , err(e)
    {
    }
    NodePtr parseOr()
    {
        auto n = make(QueryNode::Or);
        n->kids.push_back(parseAnd());
        while (pos < toks.size() && toks[pos].type == Token::Or) {
            ++pos;
            n->kids.push_back(parseAnd());
        }
        return n->kids.size() == 1 ? std::move(n->kids[0]) : std::move(n);
    }
    NodePtr parseAnd()
    {
        auto n = make(QueryNode::And);
        while (pos < toks.size() && toks[pos].type != Token::Or && toks[pos].type != Token::RParen)
            n->kids.push_back(parseUnary());
        if (n->kids.empty())
            return make(QueryNode::True);
        return n->kids.size() == 1 ? std::move(n->kids[0]) : std::move(n);
    }
    NodePtr parseUnary()
    {
        const Token &t = toks[pos++];
        if (t.type == Token::Not) {
            auto n = make(QueryNode::Not);
            if (pos < toks.size() && toks[pos].type != Token::Or && toks[pos].type != Token::RParen)
                n->kids.push_back(parseUnary());
            else
                n->kids.push_back(make(QueryNode::False)); // trailing "!" matches everything
            return n;
        }
        if (t.type == Token::LParen) {
            NodePtr inner = parseOr();
            if (pos < toks.size() && toks[pos].type == Token::RParen)
                ++pos;
            return inner;
        }
        return wordTerm(t, opt, err);
    }
    std::vector<Token> toks;
    size_t pos = 0;
    SearchOptions opt;
    QString *err;
};

const std::string &pathOf(const Index &ix, uint32_t i, MatchScratch &s, bool folded)
{
    if (s.pathFor != i || s.pathFolded != folded) {
        s.path.clear();
        ix.appendPath(i, s.path, folded);
        s.pathFor = i;
        s.pathFolded = folded;
    }
    return s.path;
}

bool eval(const QueryNode &n, const Index &ix, uint32_t i, MatchScratch &s)
{
    switch (n.kind) {
    case QueryNode::And:
        for (const auto &k : n.kids) {
            if (!eval(*k, ix, i, s))
                return false;
        }
        return true;
    case QueryNode::Or:
        for (const auto &k : n.kids) {
            if (eval(*k, ix, i, s))
                return true;
        }
        return false;
    case QueryNode::Not:
        return !eval(*n.kids[0], ix, i, s);
    case QueryNode::Text: {
        const std::string_view hay = n.onPath
            ? std::string_view(pathOf(ix, i, s, !n.caseSensitive))
            : (n.caseSensitive ? ix.name(i) : ix.foldedName(i));
        return hay.find(n.text) != std::string_view::npos;
    }
    case QueryNode::Wild: {
        const std::string_view hay = n.onPath
            ? std::string_view(pathOf(ix, i, s, !n.caseSensitive))
            : (n.caseSensitive ? ix.name(i) : ix.foldedName(i));
        return wildcardMatch(n.text, hay);
    }
    case QueryNode::Regex: {
        const std::string_view hay = n.onPath ? std::string_view(pathOf(ix, i, s, false)) : ix.name(i);
        s.text = QString::fromUtf8(hay.data(), qsizetype(hay.size()));
        return n.re.match(s.text).hasMatch();
    }
    case QueryNode::Ext: {
        const std::string_view e = ix.foldedExtension(i);
        if (e.empty())
            return false;
        for (const std::string &x : n.exts) {
            if (e == x)
                return true;
        }
        return false;
    }
    case QueryNode::Files:
        return !ix.isDir(i);
    case QueryNode::Folders:
        return ix.isDir(i);
    case QueryNode::Size: {
        const int64_t v = ix.entries[i].size;
        return v >= n.lo && v <= n.hi;
    }
    case QueryNode::Date: {
        const int64_t v = ix.entries[i].mtime;
        return v >= n.lo && v < n.hi;
    }
    case QueryNode::Parent: {
        const uint32_t p = ix.entries[i].parent;
        if (p == kNoParent)
            return false;
        const bool folded = !n.caseSensitive;
        if (s.parentFor != p || s.parentFolded != folded) {
            s.parent.clear();
            ix.appendPath(p, s.parent, folded);
            s.parentFor = p;
            s.parentFolded = folded;
        }
        return s.parent == n.text;
    }
    case QueryNode::True:
        return true;
    case QueryNode::False:
        return false;
    }
    return false;
}

void describeNode(const QueryNode &n, std::string &out)
{
    static const char *names[] = {"and", "or", "not", "text", "wild", "regex", "ext", "files",
                                  "folders", "size", "date", "parent", "true", "false"};
    out += names[n.kind];
    if (!n.text.empty()) {
        out += "(" + n.text;
        if (n.onPath)
            out += ",path";
        if (n.caseSensitive)
            out += ",case";
        out += ")";
    }
    if (n.kind == QueryNode::Ext) {
        out += "(";
        for (size_t k = 0; k < n.exts.size(); ++k)
            out += (k ? ";" : "") + n.exts[k];
        out += ")";
    }
    if (n.kind == QueryNode::Size || n.kind == QueryNode::Date)
        out += "(" + std::to_string(n.lo) + "," + std::to_string(n.hi) + ")";
    if (!n.kids.empty()) {
        out += "[";
        for (size_t k = 0; k < n.kids.size(); ++k) {
            if (k)
                out += " ";
            describeNode(*n.kids[k], out);
        }
        out += "]";
    }
}

bool parseSizeValue(QString s, int64_t *out, int64_t *unitOut)
{
    s = s.trimmed().toLower();
    int64_t unit = 1;
    struct U {
        const char *suffix;
        int64_t mult;
    };
    static const U units[] = {{"tb", 1LL << 40}, {"gb", 1LL << 30}, {"mb", 1LL << 20},
                              {"kb", 1LL << 10}, {"t", 1LL << 40},  {"g", 1LL << 30},
                              {"m", 1LL << 20},  {"k", 1LL << 10},  {"b", 1}};
    for (const U &u : units) {
        if (s.endsWith(QLatin1String(u.suffix))) {
            unit = u.mult;
            s.chop(int(strlen(u.suffix)));
            break;
        }
    }
    bool ok = false;
    const double v = s.trimmed().toDouble(&ok);
    if (!ok || v < 0)
        return false;
    *out = int64_t(v * double(unit));
    if (unitOut)
        *unitOut = unit;
    return true;
}

bool parseDatePoint(const QString &s, int64_t *lo, int64_t *hi)
{
    const QString t = s.trimmed().toLower();
    const QDate today = QDate::currentDate();
    QDate a, b;
    if (t == QLatin1String("today")) {
        a = today;
        b = today.addDays(1);
    } else if (t == QLatin1String("yesterday")) {
        a = today.addDays(-1);
        b = today;
    } else if (t == QLatin1String("thisweek")) {
        a = today.addDays(1 - today.dayOfWeek());
        b = a.addDays(7);
    } else if (t == QLatin1String("thismonth")) {
        a = QDate(today.year(), today.month(), 1);
        b = a.addMonths(1);
    } else if (t == QLatin1String("thisyear")) {
        a = QDate(today.year(), 1, 1);
        b = a.addYears(1);
    } else if (t == QLatin1String("lastweek")) {
        b = today.addDays(1 - today.dayOfWeek());
        a = b.addDays(-7);
    } else if (t == QLatin1String("lastmonth")) {
        b = QDate(today.year(), today.month(), 1);
        a = b.addMonths(-1);
    } else if (t == QLatin1String("lastyear")) {
        b = QDate(today.year(), 1, 1);
        a = b.addYears(-1);
    } else {
        QString d = t;
        d.replace(QLatin1Char('/'), QLatin1Char('-'));
        const QStringList parts = d.split(QLatin1Char('-'));
        bool ok1 = false, ok2 = true, ok3 = true;
        const int y = parts.value(0).toInt(&ok1);
        int m = 1, dd = 1;
        if (parts.size() >= 2)
            m = parts.at(1).toInt(&ok2);
        if (parts.size() >= 3)
            dd = parts.at(2).toInt(&ok3);
        if (!ok1 || !ok2 || !ok3 || parts.size() > 3 || y < 1601 || y > 9999)
            return false;
        a = QDate(y, m, dd);
        if (!a.isValid())
            return false;
        b = parts.size() == 1 ? a.addYears(1) : parts.size() == 2 ? a.addMonths(1) : a.addDays(1);
    }
    *lo = a.startOfDay().toSecsSinceEpoch();
    *hi = b.startOfDay().toSecsSinceEpoch();
    return true;
}

} // namespace

bool parseSizeFilter(const QString &in, int64_t *lo, int64_t *hi)
{
    const QString s = in.trimmed().toLower();
    struct Named {
        const char *name;
        int64_t lo, hi;
    };
    static const Named named[] = {{"empty", 0, 0},
                                  {"tiny", 0, 10 * 1024},
                                  {"small", 10 * 1024 + 1, 100 * 1024},
                                  {"medium", 100 * 1024 + 1, 1 << 20},
                                  {"large", (1 << 20) + 1, 16LL << 20},
                                  {"huge", (16LL << 20) + 1, 128LL << 20},
                                  {"gigantic", (128LL << 20) + 1, LLONG_MAX}};
    for (const Named &n : named) {
        if (s == QLatin1String(n.name)) {
            *lo = n.lo;
            *hi = n.hi;
            return true;
        }
    }
    const int dots = int(s.indexOf(QLatin1String("..")));
    if (dots >= 0) {
        int64_t a = 0, b = 0, ub = 1;
        if (!parseSizeValue(s.left(dots), &a, nullptr) || !parseSizeValue(s.mid(dots + 2), &b, &ub))
            return false;
        *lo = a;
        *hi = b;
        return a <= b;
    }
    int64_t v = 0;
    if (s.startsWith(QLatin1String(">="))) {
        if (!parseSizeValue(s.mid(2), &v, nullptr))
            return false;
        *lo = v;
        *hi = LLONG_MAX;
    } else if (s.startsWith(QLatin1String("<="))) {
        if (!parseSizeValue(s.mid(2), &v, nullptr))
            return false;
        *lo = 0;
        *hi = v;
    } else if (s.startsWith(QLatin1Char('>'))) {
        if (!parseSizeValue(s.mid(1), &v, nullptr))
            return false;
        *lo = v + 1;
        *hi = LLONG_MAX;
    } else if (s.startsWith(QLatin1Char('<'))) {
        if (!parseSizeValue(s.mid(1), &v, nullptr))
            return false;
        *lo = 0;
        *hi = v - 1;
    } else {
        if (!parseSizeValue(s.startsWith(QLatin1Char('=')) ? s.mid(1) : s, &v, nullptr))
            return false;
        *lo = v;
        *hi = v;
    }
    return true;
}

bool parseDateFilter(const QString &in, int64_t *lo, int64_t *hi)
{
    const QString s = in.trimmed();
    const int dots = int(s.indexOf(QLatin1String("..")));
    int64_t a = 0, b = 0;
    if (dots >= 0) {
        int64_t a2, b1;
        if (!parseDatePoint(s.left(dots), &a, &a2) || !parseDatePoint(s.mid(dots + 2), &b1, &b))
            return false;
        *lo = a;
        *hi = b;
        return a < b;
    }
    if (s.startsWith(QLatin1String(">="))) {
        if (!parseDatePoint(s.mid(2), &a, &b))
            return false;
        *lo = a;
        *hi = LLONG_MAX;
    } else if (s.startsWith(QLatin1String("<="))) {
        if (!parseDatePoint(s.mid(2), &a, &b))
            return false;
        *lo = LLONG_MIN;
        *hi = b;
    } else if (s.startsWith(QLatin1Char('>'))) {
        if (!parseDatePoint(s.mid(1), &a, &b))
            return false;
        *lo = b;
        *hi = LLONG_MAX;
    } else if (s.startsWith(QLatin1Char('<'))) {
        if (!parseDatePoint(s.mid(1), &a, &b))
            return false;
        *lo = LLONG_MIN;
        *hi = a;
    } else {
        if (!parseDatePoint(s.startsWith(QLatin1Char('=')) ? s.mid(1) : s, &a, &b))
            return false;
        *lo = a;
        *hi = b;
    }
    return true;
}

QString formatSize(int64_t bytes)
{
    static const char *units[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    double v = double(bytes);
    int u = 0;
    while (v >= 1024.0 && u < 5) {
        v /= 1024.0;
        ++u;
    }
    if (u == 0)
        return QStringLiteral("%1 B").arg(bytes);
    return QStringLiteral("%1 %2").arg(QLocale().toString(v, 'f', v < 10 ? 2 : 1), QLatin1String(units[u]));
}

// Takes the whole-query keywords (dupe:, pinned:) out of the text. They are
// recognised as separate words outside quotes.
static QString takeQueryWideTerms(const QString &text, uint8_t *dupe, bool *pinned, QString *err)
{
    QString out;
    out.reserve(text.size());
    bool inQuote = false;
    const qsizetype n = text.size();
    qsizetype i = 0;
    while (i < n) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('"')) {
            inQuote = !inQuote;
            out += c;
            ++i;
            continue;
        }
        if (!inQuote && (i == 0 || text.at(i - 1).isSpace()) && !c.isSpace()) {
            qsizetype end = i;
            while (end < n && !text.at(end).isSpace())
                ++end;
            const QString w = text.mid(i, end - i).toLower();
            if (w == QLatin1String("pinned:") || w == QLatin1String("pin:")) {
                *pinned = true;
                i = end;
                continue;
            }
            if (w.startsWith(QLatin1String("dupe:")) || w.startsWith(QLatin1String("dupes:"))) {
                const QString arg = w.mid(w.indexOf(QLatin1Char(':')) + 1);
                uint8_t mode = 0;
                for (const QString &part : arg.split(QRegularExpression(QStringLiteral("[;,+]")), Qt::SkipEmptyParts)) {
                    if (part == QLatin1String("name"))
                        mode |= kDupeName;
                    else if (part == QLatin1String("size"))
                        mode |= kDupeSize;
                    else if (err)
                        *err = QStringLiteral("Bad dupe mode: %1 (use name, size or name;size)").arg(part);
                }
                *dupe = mode ? mode : uint8_t(kDupeName | kDupeSize);
                i = end;
                continue;
            }
        }
        out += c;
        ++i;
    }
    return out;
}

Query::Query() = default;
Query::~Query() = default;

std::shared_ptr<const Query> Query::parse(const QString &text, const SearchOptions &opt, QString *error)
{
    auto q = std::make_shared<Query>();
    if (opt.regex) {
        Flags f{opt.matchCase, opt.matchPath, true};
        q->m_root = text.isEmpty() ? make(QueryNode::True) : textTerm(text, f, error);
    } else {
        const QString rest = takeQueryWideTerms(text, &q->m_dupe, &q->m_pinnedOnly, error);
        Parser p(tokenize(rest), opt, error);
        NodePtr root = p.parseOr();
        // Stray ")" etc.: keep parsing the rest as more AND terms.
        while (p.pos < p.toks.size()) {
            ++p.pos;
            if (p.pos < p.toks.size())
                root = andOf(std::move(root), p.parseOr());
        }
        q->m_root = std::move(root);
    }
    // The result filter has its own syntax: the query's case / path / regex switches
    // do not change what "ext:mp3;flac" or "folder:" means.
    if (!opt.filter.trimmed().isEmpty()) {
        QString filterError;
        Parser fp(tokenize(opt.filter), SearchOptions{}, &filterError);
        NodePtr filter = fp.parseOr();
        if (!filterError.isEmpty()) {
            if (error && error->isEmpty())
                *error = filterError;
        } else if (filter->kind != QueryNode::True) {
            q->m_root = q->m_root->kind == QueryNode::True ? std::move(filter)
                                                           : andOf(std::move(filter), std::move(q->m_root));
        }
    }
    return q;
}

const std::vector<ResultFilter> &resultFilters()
{
    // FSearch's default filters (src/fsearch_filter.c), lower case only: ext: ignores case.
    // Applications also covers Windows programs, AppImages and macOS .app bundles (bundles
    // are folders, which ext: never matches, hence folder:*.app). Archives add
    // the xz / zstd family; Videos drop FSearch's "rpm" (a Linux package, not a video).
    static const std::vector<ResultFilter> filters = {
        {QStringLiteral("all"), QStringLiteral("All"), QString()},
        {QStringLiteral("folders"), QStringLiteral("Folders"), QStringLiteral("folder:")},
        {QStringLiteral("files"), QStringLiteral("Files"), QStringLiteral("file:")},
        {QStringLiteral("applications"), QStringLiteral("Applications"),
         QStringLiteral("ext:desktop;exe;msi;lnk;appimage;apk | folder:*.app")},
        {QStringLiteral("archives"), QStringLiteral("Archives"),
         QStringLiteral("ext:7z;ace;arj;bz2;cab;gz;gzip;jar;r00;r01;r02;r03;r04;r05;r06;r07;r08;r09;r10;r11;r12;"
                        "r13;r14;r15;r16;r17;r18;r19;r20;r21;r22;r23;r24;r25;r26;r27;r28;r29;rar;tar;tgz;z;zip;"
                        "xz;txz;zst;tzst;lz;lzma;lz4;tbz2")},
        {QStringLiteral("audio"), QStringLiteral("Audio"),
         QStringLiteral("ext:aac;ac3;aif;aifc;aiff;au;cda;dts;fla;flac;it;m1a;m2a;m3u;m4a;mid;midi;mka;mod;mp2;mp3;"
                        "mpa;ogg;opus;ra;rmi;spc;snd;umx;voc;wav;wma;xm")},
        {QStringLiteral("documents"), QStringLiteral("Documents"),
         QStringLiteral("ext:c;chm;cpp;csv;cxx;doc;docm;docx;dot;dotm;dotx;h;hpp;htm;html;hxx;ini;java;lua;mht;"
                        "mhtml;ods;odt;odp;pdf;potx;potm;ppam;ppsm;ppsx;pps;ppt;pptm;pptx;rtf;sldm;sldx;thmx;txt;"
                        "vsd;vsdx;wpd;wps;wri;xlam;xls;xlsb;xlsm;xlsx;xltm;xltx;xml;md;epub")},
        {QStringLiteral("pictures"), QStringLiteral("Pictures"),
         QStringLiteral("ext:ani;bmp;gif;ico;jpe;jpeg;jpg;pcx;png;psd;tga;tif;tiff;webp;svg;avif;nef;dds;exr;hdr;"
                        "wmf;heic;heif;jxl")},
        {QStringLiteral("videos"), QStringLiteral("Videos"),
         QStringLiteral("ext:3g2;3gp;3gp2;3gpp;amr;amv;asf;avi;bdmv;bik;d2v;divx;drc;dsa;dsm;dss;dsv;evo;f4v;flc;"
                        "fli;flic;flv;hdmov;ifo;ivf;m1v;m2p;m2t;m2ts;m2v;m4b;m4p;m4v;mkv;mp2v;mp4;mp4v;mpe;mpeg;"
                        "mpg;mpls;mpv2;mpv4;mov;mts;ogm;ogv;pss;pva;qt;ram;ratdvd;rm;rmm;rmvb;roq;smil;smk;swf;"
                        "tp;tpr;ts;vob;vp6;webm;wm;wmp;wmv")},
    };
    return filters;
}

QString resultFilterQuery(const QString &id)
{
    for (const ResultFilter &f : resultFilters()) {
        if (f.id == id)
            return f.query;
    }
    return {};
}

bool Query::matchesEverything() const
{
    return m_root->kind == QueryNode::True;
}

bool Query::matches(const Index &ix, uint32_t i, MatchScratch &s) const
{
    return eval(*m_root, ix, i, s);
}

std::string Query::describe() const
{
    std::string out;
    describeNode(*m_root, out);
    return out;
}

} // namespace us

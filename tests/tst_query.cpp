// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Query parser and matcher on a synthetic index (no disk access).
#include "testutil.h"

#include "core/filetype.h"
#include "core/scanner.h"

#include <QElapsedTimer>
#include <QRandomGenerator>

using namespace us;
using namespace testutil;

// "Café menu.txt" with a decomposed é (e + U+0301), as macOS stores names.
static const char kNfdName[] = "Cafe\xCC\x81" " menu.txt";
static const char kNfcQuery[] = "caf\xC3\xA9";
static const char kNfdQuery[] = "cafe\xCC\x81";

class TestQuery : public QObject {
    Q_OBJECT
private:
    IndexPtr m_ix;
#ifdef _WIN32
    const char *m_root = "C:\\r";
#else
    const char *m_root = "/r";
#endif

private Q_SLOTS:
    void initTestCase()
    {
        const int64_t y2024 = QDateTime(QDate(2024, 5, 1), QTime(12, 0)).toSecsSinceEpoch();
        const int64_t y2023 = QDateTime(QDate(2023, 6, 1), QTime(12, 0)).toSecsSinceEpoch();
        const int64_t now = QDateTime::currentSecsSinceEpoch();
        IndexBuilder b;
        const uint32_t r = b.addRoot(m_root, now);
        const uint32_t music = b.add(r, "Music", true, 0, y2024, false);
        b.add(music, "a.mp3", false, 5 << 20, y2024, false);
        b.add(music, "b.FLAC", false, 60 << 20, y2023, false);
        const uint32_t beatles = b.add(music, "Beatles", true, 0, y2024, false);
        b.add(beatles, "Help.mp3", false, 4 << 20, y2024, false);
        const uint32_t docs = b.add(r, "Docs", true, 0, now, false);
        b.add(docs, "report-2024.pdf", false, 200 << 10, now, false);
        b.add(docs, "Report.docx", false, 30 << 10, y2024, false);
        b.add(docs, "notes.txt", false, 0, y2024, true);
        b.add(r, "Movie (2020).mkv", false, 700 << 20, y2023, false);
        b.add(r, "\xC3\xBCn\xC3\xAF" "code Stra\xC3\x9F" "e.txt", false, 10, y2024, false); // ünïcode Straße.txt
        b.add(r, kNfdName, false, 1, y2024, false); // decomposed name, as macOS stores it
        m_ix = b.finish();
        QCOMPARE(m_ix->size(), size_t(13));
        QCOMPARE(m_ix->fileCount, uint64_t(9));
        QCOMPARE(m_ix->folderCount, uint64_t(3));
    }

    void folderSizes()
    {
        const uint32_t music = m_ix->find(std::string(m_root) + kSep + "Music");
        QVERIFY(music != kNoParent);
        QCOMPARE(m_ix->entries[music].size, int64_t((5 << 20) + (60 << 20) + (4 << 20)));
        QCOMPARE(QString::fromStdString(m_ix->path(music)), QString::fromStdString(std::string(m_root) + kSep + "Music"));
    }

    void queries_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QStringList>("expected");
        auto row = [](const char *name, const char *q, QStringList e) {
            QTest::newRow(name) << QString::fromUtf8(q) << e;
        };
        row("substring", "mp3", {"a.mp3", "Help.mp3"});
        row("ignores case", "REPORT", {"report-2024.pdf", "Report.docx"});
        row("case:", "case:Report", {"Report.docx"});
        row("and", "report pdf", {"report-2024.pdf"});
        row("or", "report | notes", {"notes.txt", "report-2024.pdf", "Report.docx"});
        row("OR word", "notes OR mkv", {"Movie (2020).mkv", "notes.txt"});
        row("not", "report !pdf", {"Report.docx"});
        row("NOT word", "report NOT docx", {"report-2024.pdf"});
        row("group", "(mp3 | flac) !help", {"a.mp3", "b.FLAC"});
        row("wildcard", "*.mp3", {"a.mp3", "Help.mp3"});
        row("question mark", "?.mp3", {"a.mp3"});
        row("ext:", "ext:mp3;flac", {"a.mp3", "b.FLAC", "Help.mp3"});
        row("ext: case", "ext:FLAC", {"b.FLAC"});
        row("file: size", "file: size:>50mb", {"b.FLAC", "Movie (2020).mkv"});
        row("size range", "file: size:1mb..10mb", {"a.mp3", "Help.mp3"});
        row("size empty", "size:empty", {"notes.txt"});
        row("folder:", "folder:", {"Beatles", "Docs", "Music"});
        row("folder: with text", "folder:o", {"Docs"});
        row("dm year", "dm:2023", {"b.FLAC", "Movie (2020).mkv"});
        row("dm today files", "file: dm:today", {"report-2024.pdf"});
        row("dm before", "file: dm:<2024-01-01", {"b.FLAC", "Movie (2020).mkv"});
        row("dm range", "dm:2023-01..2023-12", {"b.FLAC", "Movie (2020).mkv"});
        row("parens in name", "\"Movie (2020)\"", {"Movie (2020).mkv"});
        row("unicode fold", "STRASSE | STRAßE", {"\xC3\xBCn\xC3\xAF" "code Stra\xC3\x9F" "e.txt"});
        row("unicode upper", "ÜNÏCODE", {"\xC3\xBCn\xC3\xAF" "code Stra\xC3\x9F" "e.txt"});
        row("path by separator", "beatles/help", {"Help.mp3"});
        row("path: modifier", "path:music mp3", {"a.mp3", "Help.mp3"});
        row("regex:", "regex:\"^[ab]\\.(mp3|flac)$\"", {"a.mp3", "b.FLAC"});
        row("exact:", "exact:report.docx", {"Report.docx"});
        row("NFC query finds NFD name", kNfcQuery, {kNfdName});
        row("NFD query finds NFD name", kNfdQuery, {kNfdName});
        row("no match", "zzzz", {});
    }

    void queries()
    {
        QFETCH(QString, query);
        QFETCH(QStringList, expected);
        QString err;
        const SearchResult r = find(m_ix, query, {}, SortKey::Name, false, &err);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QStringList got = names(*m_ix, r);
        QCOMPARE(got, expected);
    }

    void parentFilter()
    {
        const QString q = QStringLiteral("parent:\"%1%2Music\"").arg(QString::fromLatin1(m_root), QString(QChar::fromLatin1(kSep)));
        QCOMPARE(names(*m_ix, find(m_ix, q)), QStringList({"a.mp3", "b.FLAC", "Beatles"}));
    }

    void emptyQueryMatchesAll()
    {
        // Everything except the root itself.
        QCOMPARE(find(m_ix, QString()).ids.size(), m_ix->size() - 1);
        QCOMPARE(find(m_ix, QStringLiteral("   ")).ids.size(), m_ix->size() - 1);
    }

    void options()
    {
        SearchOptions o;
        o.matchCase = true;
        QCOMPARE(names(*m_ix, find(m_ix, QStringLiteral("Report"), o)), QStringList({"Report.docx"}));
        SearchOptions p;
        p.matchPath = true;
        QCOMPARE(names(*m_ix, find(m_ix, QStringLiteral("beatles"), p)), QStringList({"Beatles", "Help.mp3"}));
        SearchOptions r;
        r.regex = true;
        QCOMPARE(names(*m_ix, find(m_ix, QStringLiteral("\\d{4}"), r)), QStringList({"Movie (2020).mkv", "report-2024.pdf"}));
    }

    void badFilters()
    {
        QString err;
        QCOMPARE(find(m_ix, QStringLiteral("size:>abc"), {}, SortKey::Name, false, &err).ids.size(), size_t(0));
        QVERIFY(!err.isEmpty());
        err.clear();
        QCOMPARE(find(m_ix, QStringLiteral("dm:2024-13"), {}, SortKey::Name, false, &err).ids.size(), size_t(0));
        QVERIFY(!err.isEmpty());
        err.clear();
        SearchOptions r;
        r.regex = true;
        find(m_ix, QStringLiteral("(unclosed"), r, SortKey::Name, false, &err);
        QVERIFY(!err.isEmpty());
        // Plain text with a colon is not a filter.
        err.clear();
        find(m_ix, QStringLiteral("12:30"), {}, SortKey::Name, false, &err);
        QVERIFY(err.isEmpty());
    }

    void sorting()
    {
        auto r = find(m_ix, QStringLiteral("file:"), {}, SortKey::Size, true);
        QCOMPARE(names(*m_ix, r).first(), QStringLiteral("Movie (2020).mkv"));
        QCOMPARE(names(*m_ix, r).last(), QStringLiteral("notes.txt"));
        r = find(m_ix, QStringLiteral("file:"), {}, SortKey::Modified, false);
        QCOMPARE(names(*m_ix, r).first(), QStringLiteral("b.FLAC"));
        r = find(m_ix, QStringLiteral("ext:mp3;txt"), {}, SortKey::Path, false);
        // root < Docs < Music < Music/Beatles
        QStringList byPath = names(*m_ix, r);
        QCOMPARE(byPath, QStringList({kNfdName, "\xC3\xBCn\xC3\xAF" "code Stra\xC3\x9F" "e.txt", "notes.txt", "a.mp3", "Help.mp3"}));
        r = find(m_ix, QStringLiteral("mp3"), {}, SortKey::Name, true);
        QCOMPARE(names(*m_ix, r), QStringList({"Help.mp3", "a.mp3"}));
        r = find(m_ix, QStringLiteral("file:"), {}, SortKey::Type, false);
        QCOMPARE(names(*m_ix, r).first(), QStringLiteral("Report.docx"));
    }

    // View > Show Filter: the filter is ANDed with the whole query, whatever its switches.
    void resultFilter()
    {
        auto sorted = [](QStringList l) {
            l.sort(Qt::CaseInsensitive);
            return l;
        };
        SearchOptions o;
        o.filter = resultFilterQuery(QStringLiteral("folders"));
        QCOMPARE(o.filter, QStringLiteral("folder:"));
        QCOMPARE(sorted(names(*m_ix, find(m_ix, QString(), o))), QStringList({"Beatles", "Docs", "Music"}));
        o.filter = resultFilterQuery(QStringLiteral("audio"));
        QCOMPARE(sorted(names(*m_ix, find(m_ix, QString(), o))), QStringList({"a.mp3", "b.FLAC", "Help.mp3"}));
        QCOMPARE(names(*m_ix, find(m_ix, QStringLiteral("help"), o)), QStringList({"Help.mp3"}));
        // An OR in the query stays inside the filter: "mp3 | pdf" with Audio has no pdf.
        QCOMPARE(sorted(names(*m_ix, find(m_ix, QStringLiteral("mp3 | pdf"), o))), QStringList({"a.mp3", "Help.mp3"}));
        // Regex mode: the filter is still a filter, not part of the regex.
        o.regex = true;
        o.filter = resultFilterQuery(QStringLiteral("documents"));
        QCOMPARE(names(*m_ix, find(m_ix, QStringLiteral("\\d{4}"), o)), QStringList({"report-2024.pdf"}));
        o = {};
        o.filter = resultFilterQuery(QStringLiteral("pictures"));
        QCOMPARE(find(m_ix, QString(), o).ids.size(), size_t(0));
        // Every built-in filter parses; "all" and unknown ids filter nothing.
        for (const ResultFilter &f : resultFilters()) {
            QString err;
            SearchOptions fo;
            fo.filter = f.query;
            find(m_ix, QString(), fo, SortKey::Name, false, &err);
            QVERIFY2(err.isEmpty(), qPrintable(f.id + QStringLiteral(": ") + err));
        }
        QVERIFY(resultFilterQuery(QStringLiteral("all")).isEmpty());
        QVERIFY(resultFilterQuery(QStringLiteral("no-such-filter")).isEmpty());
        QCOMPARE(resultFilters().size(), size_t(9));
    }

    // Type column (names from the shell on Windows, Qt's MIME database elsewhere);
    // sorting by it puts folders first.
    void fileTypes()
    {
        const QString folder = fileTypeName("", true);
        QVERIFY(!folder.isEmpty());
        QCOMPARE(fileTypeName("mp3", true), folder); // a folder's "extension" does not matter
        QVERIFY(!fileTypeName("", false).isEmpty());
        const QString unknown = fileTypeName("zzqq", false);
        QVERIFY2(unknown.compare(QLatin1String("ZZQQ file"), Qt::CaseInsensitive) == 0, qPrintable(unknown));
        const QString mp3 = fileTypeName("mp3", false);
        QVERIFY(!mp3.isEmpty());
#ifndef _WIN32
        QVERIFY2(mp3 != QLatin1String("MP3 file"), qPrintable(mp3)); // Qt knows MP3
#endif
        QCOMPARE(fileTypeName("mp3", false), mp3); // cached
        qInfo() << "type names:" << folder << fileTypeName("", false) << unknown << mp3 << fileTypeName("pdf", false)
                << fileTypeName("mkv", false) << fileTypeName("docx", false) << fileTypeName("flac", false)
                << fileTypeName("txt", false);

        for (bool desc : {false, true}) {
            const auto r = find(m_ix, QString(), {}, SortKey::Kind, desc);
            QCOMPARE(r.ids.size(), size_t(12));
            QStringList types;
            for (uint32_t id : r.ids)
                types << fileTypeName(m_ix->foldedExtension(id), m_ix->isDir(id));
            // Folders first going up, last going down; type names in order in between.
            const int firstFile = desc ? 0 : 3;
            for (int k = 0; k < 3; ++k)
                QCOMPARE(types.at(desc ? 9 + k : k), folder);
            for (int k = firstFile + 1; k < firstFile + 9; ++k) {
                const int c = types.at(k - 1).compare(types.at(k), Qt::CaseInsensitive);
                QVERIFY2(desc ? c >= 0 : c <= 0, qPrintable(types.join(QLatin1String(" | "))));
            }
        }
    }

    void wildcardEdgeCases()
    {
        QVERIFY(wildcardMatch("*", ""));
        QVERIFY(wildcardMatch("a*b*c", "aXXbYYc"));
        QVERIFY(!wildcardMatch("a*b*c", "aXXbYY"));
        QVERIFY(wildcardMatch("?", "\xC3\xBC")); // one UTF-8 character
        QVERIFY(!wildcardMatch("??", "\xC3\xBC"));
        QVERIFY(wildcardMatch("*.tar.gz", "x.tar.gz"));
    }

    // A million entries: checks parallel search gives the same answer as one thread
    // and prints timings (no timing asserts; CI machines vary).
    void largeIndex()
    {
        IndexBuilder b;
        const uint32_t r = b.addRoot(m_root, 0);
        QRandomGenerator rng(42);
        std::vector<uint32_t> dirs{r};
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 1000000; ++i) {
            const uint32_t parent = dirs[rng.bounded(int(dirs.size()))];
            const bool dir = rng.bounded(10) == 0;
            const std::string name = (dir ? "folder_" : "file_") + std::to_string(rng.bounded(1000000))
                + (dir ? "" : (rng.bounded(2) ? ".jpg" : ".txt"));
            const uint32_t id = b.add(parent, name, dir, rng.bounded(1 << 20), i, false);
            if (dir)
                dirs.push_back(id);
        }
        IndexPtr ix = b.finish();
        qInfo("built 1M entries in %lld ms", t.elapsed());
        auto q = Query::parse(QStringLiteral("12 ext:jpg"), {});
        t.restart();
        const SearchResult multi = runSearch(ix, *q, SortKey::Name, false, {}, 0);
        const qint64 multiMs = t.elapsed();
        t.restart();
        const SearchResult single = runSearch(ix, *q, SortKey::Name, false, {}, 1);
        qInfo("search '12 ext:jpg': %zu results, all cores %lld ms, one core %lld ms", multi.ids.size(), multiMs, t.elapsed());
        QCOMPARE(multi.ids, single.ids);
        QVERIFY(multi.ids.size() > 1000);
        auto pathQ = Query::parse(QStringLiteral("1/file_2"), {});
        t.restart();
        const SearchResult p = runSearch(ix, *pathQ, SortKey::Name, false);
        qInfo("path search: %zu results in %lld ms", p.ids.size(), t.elapsed());
        QVERIFY(!p.ids.empty());
        t.restart();
        const SearchResult all = runSearch(ix, *Query::parse(QString(), {}), SortKey::Path, false);
        qInfo("match all sorted by path: %lld ms", t.elapsed());
        QCOMPARE(all.ids.size(), ix->size() - 1);
    }
};

QTEST_GUILESS_MAIN(TestQuery)
#include "tst_query.moc"

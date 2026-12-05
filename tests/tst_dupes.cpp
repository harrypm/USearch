// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Pinned entries on top, dupe: searches and the content check.
#include "testutil.h"

#include "core/duplicates.h"
#include "core/scanner.h"

#include <QStandardPaths>
#include <QTemporaryDir>

using namespace us;
using namespace testutil;

class TestDupes : public QObject {
    Q_OBJECT

    QTemporaryDir m_tmp;
    QString m_root;
    IndexPtr m_ix;

    static void writeBytes(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(data), qint64(data.size()));
        f.close();
    }
    QString p(const char *rel) const { return nat(m_root + QLatin1Char('/') + QLatin1String(rel)); }
    QStringList paths(const SearchResult &r) const
    {
        QStringList out;
        for (uint32_t id : r.ids)
            out << QString::fromStdString(m_ix->path(id));
        return out;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        m_root = m_tmp.path() + QStringLiteral("/d");
        makeFile(m_root + QStringLiteral("/a/report.txt"), 100);
        makeFile(m_root + QStringLiteral("/b/Report.txt"), 100); // same name (case folded) and size
        makeFile(m_root + QStringLiteral("/c/report.txt"), 50);  // same name, other size
        makeFile(m_root + QStringLiteral("/d/other.bin"), 100);  // same size and bytes, other name
        makeFile(m_root + QStringLiteral("/e/unique.dat"), 7);
        writeBytes(m_root + QStringLiteral("/f/same_size_other_bytes.bin"), QByteArray(100, 'y'));
        // Over 64 KiB: the same start, so only the full hash can tell them apart.
        QByteArray big(200 * 1024, 'q');
        writeBytes(m_root + QStringLiteral("/g/big1.iso"), big);
        writeBytes(m_root + QStringLiteral("/h/big1.iso"), big);
        big[big.size() - 1] = 'z';
        writeBytes(m_root + QStringLiteral("/i/big1.iso"), big);
        IndexConfig c;
        c.roots = {m_root};
        c.useNtfsMft = false;
        std::atomic<bool> cancel{false};
        Scanner s(c, &cancel);
        m_ix = s.scanAll();
        QVERIFY(m_ix);
    }

    void parseKeywords()
    {
        QCOMPARE(Query::parse(QStringLiteral("dupe:"), {})->dupeMode(), uint8_t(kDupeName | kDupeSize));
        QCOMPARE(Query::parse(QStringLiteral("foo dupe:name"), {})->dupeMode(), uint8_t(kDupeName));
        QCOMPARE(Query::parse(QStringLiteral("DUPE:size"), {})->dupeMode(), uint8_t(kDupeSize));
        QCOMPARE(Query::parse(QStringLiteral("dupe:size;name ext:txt"), {})->dupeMode(), uint8_t(kDupeName | kDupeSize));
        QCOMPARE(Query::parse(QStringLiteral("\"dupe:\""), {})->dupeMode(), uint8_t(0)); // quoted: plain text
        QCOMPARE(Query::parse(QStringLiteral("nodupe:"), {})->dupeMode(), uint8_t(0));
        QVERIFY(Query::parse(QStringLiteral("pinned:"), {})->pinnedOnly());
        QVERIFY(Query::parse(QStringLiteral("pinned:"), {})->matchesEverything());
        QString err;
        Query::parse(QStringLiteral("dupe:colour"), {}, &err);
        QVERIFY(err.contains(QStringLiteral("dupe")));
    }

    void dupeSearches()
    {
        SearchResult r = find(m_ix, QStringLiteral("dupe:")); // name and size
        const QStringList got = paths(r);
        QCOMPARE(QSet<QString>(got.begin(), got.end()),
                 QSet<QString>({p("a/report.txt"), p("b/Report.txt"), p("g/big1.iso"), p("h/big1.iso"),
                                p("i/big1.iso")}));
        QCOMPARE(r.groups, size_t(2));
        // Groups sit together, ordered by their first member in name order (big1 < report).
        QCOMPARE(QFileInfo(got[0]).fileName(), QStringLiteral("big1.iso"));
        QCOMPARE(r.group[0], r.group[1]);
        QCOMPARE(r.group[1], r.group[2]);
        QCOMPARE(r.group[3], r.group[4]);
        QVERIFY(r.group[0] != r.group[3]);
        QCOMPARE(r.extraCopyBytes, int64_t(100 + 2 * 200 * 1024));

        r = find(m_ix, QStringLiteral("dupe:name report"));
        QCOMPARE(r.ids.size(), size_t(3));
        QCOMPARE(r.groups, size_t(1));
        QCOMPARE(r.extraCopyBytes, int64_t(0)); // sizes differ: nothing to claim

        r = find(m_ix, QStringLiteral("dupe:size"));
        QCOMPARE(r.ids.size(), size_t(4 + 3)); // four 100-byte files, three big ones
        QCOMPARE(r.groups, size_t(2));
        QCOMPARE(r.folders, uint64_t(0)); // folder sizes are totals, never copies

        r = find(m_ix, QStringLiteral("dupe:size ext:txt"));
        const QStringList txt = paths(r);
        QCOMPARE(QSet<QString>(txt.begin(), txt.end()), QSet<QString>({p("a/report.txt"), p("b/Report.txt")}));

        // Sorting by size, descending: the big set first.
        r = find(m_ix, QStringLiteral("dupe:size"), {}, SortKey::Size, true);
        QCOMPARE(m_ix->entries[r.ids[0]].size, int64_t(200 * 1024));
        QCOMPARE(r.group[0], r.group[2]);
    }

    void contentCheck()
    {
        SearchResult r = find(m_ix, QStringLiteral("dupe:size"));
        std::vector<std::vector<uint32_t>> cand(r.groups);
        for (size_t i = 0; i < r.ids.size(); ++i)
            cand[r.group[i]].push_back(r.ids[i]);
        ContentCheckProgress prog;
        ContentCheckResult c = groupByContent(*m_ix, cand, &prog);
        QVERIFY(!c.cancelled);
        QVERIFY(c.unreadable.empty());
        QCOMPARE(c.groups.size(), size_t(2));
        QStringList g0, g1;
        for (uint32_t id : c.groups[0])
            g0 << QString::fromStdString(m_ix->path(id));
        for (uint32_t id : c.groups[1])
            g1 << QString::fromStdString(m_ix->path(id));
        g0.sort();
        g1.sort();
        QStringList all = g0 + g1;
        // The 100-byte 'x' files are identical; the 'y' one is not. big1 copies match, i/ differs at the end.
        QVERIFY(all.contains(p("a/report.txt")) && all.contains(p("b/Report.txt")) && all.contains(p("d/other.bin")));
        QVERIFY(!all.contains(p("f/same_size_other_bytes.bin")));
        QVERIFY(all.contains(p("g/big1.iso")) && all.contains(p("h/big1.iso")));
        QVERIFY(!all.contains(p("i/big1.iso")));
        QCOMPARE(prog.filesDone.load(), prog.filesTotal.load());
        QVERIFY(c.bytesRead > 0 && c.bytesRead <= prog.bytesTotal.load());

        // A file removed since indexing is reported, not matched.
        QVERIFY(QFile::remove(m_root + QStringLiteral("/h/big1.iso")));
        c = groupByContent(*m_ix, cand);
        QCOMPARE(c.unreadable.size(), size_t(1));
        QCOMPARE(QString::fromStdString(c.unreadable[0]), p("h/big1.iso"));
        QCOMPARE(c.groups.size(), size_t(1));

        std::atomic<bool> stop{true};
        QVERIFY(groupByContent(*m_ix, cand, nullptr, &stop).cancelled);
    }

    void pins()
    {
        const std::vector<uint32_t> pinned = resolvePaths(
            *m_ix, {p("c/report.txt").toStdString(), p("e").toStdString(), p("nope/missing.txt").toStdString(),
                    nat(m_root).toStdString()});
        QCOMPARE(pinned.size(), size_t(2)); // missing paths and roots are skipped
#if defined(_WIN32) || defined(__APPLE__)
        QCOMPARE(resolvePaths(*m_ix, {p("C/REPORT.TXT").toStdString()}).size(), size_t(1));
#endif
        auto q = Query::parse(QStringLiteral("report"), {});
        SearchResult r = runSearch(m_ix, *q, SortKey::Name, false, {}, 0, &pinned);
        QCOMPARE(r.pinned, size_t(1));
        QCOMPARE(QString::fromStdString(m_ix->path(r.ids[0])), p("c/report.txt"));
        QCOMPARE(r.ids.size(), size_t(3));
        // Empty search: every pin first, in the chosen order, then the rest.
        auto all = Query::parse(QString(), {});
        r = runSearch(m_ix, *all, SortKey::Name, false, {}, 0, &pinned);
        QCOMPARE(r.pinned, size_t(2));
        QCOMPARE(QString::fromStdString(m_ix->path(r.ids[0])), p("e")); // pins keep the name order
        QCOMPARE(QString::fromStdString(m_ix->path(r.ids[1])), p("c/report.txt"));
        QVERIFY(r.ids.size() > 2);
        // pinned: shows only pins.
        auto only = Query::parse(QStringLiteral("pinned:"), {});
        r = runSearch(m_ix, *only, SortKey::Name, false, {}, 0, &pinned);
        QCOMPARE(r.ids.size(), size_t(2));
        r = runSearch(m_ix, *only, SortKey::Name, false, {}, 0, nullptr);
        QCOMPARE(r.ids.size(), size_t(0));
    }
};

QTEST_GUILESS_MAIN(TestDupes)
#include "tst_dupes.moc"

// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// The two things USearch exists for:
//  1. searching keeps working (fast, on the old snapshot) while the index is rebuilt;
//  2. file changes show up without a full rescan (inotify / FSEvents / Windows notifications).
#include "testutil.h"

#include "core/database.h"
#include "core/indexmanager.h"
#include "core/searchcontroller.h"

#include <QElapsedTimer>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>

using namespace us;
using namespace testutil;

class TestManager : public QObject {
    Q_OBJECT
private:
    static size_t count(IndexManager &m, const QString &q)
    {
        return find(m.snapshot(), q).ids.size();
    }

private Q_SLOTS:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void searchDuringRescanNeverBlocks()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/slow");
        for (int d = 0; d < 40; ++d) {
            for (int f = 0; f < 5; ++f)
                makeFile(QStringLiteral("%1/dir%2/file_%2_%3.txt").arg(root).arg(d).arg(f), 10);
        }
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        c.watch = false;
        IndexManager m;
        m.setDatabasePath(QString());
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));
        IndexPtr first = m.snapshot();
        QVERIFY(first);
        QCOMPARE(count(m, QStringLiteral("file_")), size_t(200));

        // Rescan with a slowed-down scanner: ~40 folders x 50 ms = 2 s.
        makeFile(root + QStringLiteral("/dir0/added_later.txt"), 1);
        c.testDelayMsPerFolder = 50;
        m.setConfig(c);
        QTRY_VERIFY_WITH_TIMEOUT(m.state() == IndexManager::State::Scanning, 5000);

        int searches = 0;
        qint64 worstMs = 0;
        QElapsedTimer total;
        total.start();
        while (m.state() == IndexManager::State::Scanning && total.elapsed() < 20000) {
            QElapsedTimer t;
            t.start();
            const size_t n = count(m, QStringLiteral("file_"));
            worstMs = qMax(worstMs, t.elapsed());
            QCOMPARE(n, size_t(200)); // old snapshot still answers
            QCOMPARE(count(m, QStringLiteral("added_later")), size_t(0));
            ++searches;
            QTest::qWait(5);
        }
        qInfo("%d searches during the rescan, slowest %lld ms", searches, worstMs);
        QVERIFY2(searches >= 20, "scan finished too quickly to test");
        QVERIFY2(worstMs < 250, "a search waited on the scan");

        QVERIFY(m.waitIdle(30000));
        QCOMPARE(count(m, QStringLiteral("added_later")), size_t(1));
        QVERIFY(m.snapshot() != first);
        // The old snapshot is still valid for anyone holding it.
        QCOMPARE(find(first, QStringLiteral("file_")).ids.size(), size_t(200));
    }

    void searchControllerDropsStaleQueries()
    {
        QTemporaryDir tmp;
        makeFile(tmp.path() + QStringLiteral("/r/apple.txt"), 1);
        makeFile(tmp.path() + QStringLiteral("/r/banana.txt"), 1);
        IndexConfig c;
        c.roots = {tmp.path() + QStringLiteral("/r")};
        c.useNtfsMft = false;
        c.watch = false;
        IndexManager m;
        m.setDatabasePath(QString());
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));
        SearchController sc(&m);
        QSignalSpy spy(&sc, &SearchController::finished);
        sc.submit(QStringLiteral("a"), {}, SortKey::Name, false);
        sc.submit(QStringLiteral("ap"), {}, SortKey::Name, false);
        const quint64 last = sc.submit(QStringLiteral("banana"), {}, SortKey::Name, false);
        QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty() && spy.last().at(0).toULongLong() == last, 5000);
        auto res = spy.last().at(1).value<SearchResultPtr>();
        QCOMPARE(names(*res->index, *res), QStringList({"banana.txt"}));
    }

    void liveUpdates()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/live");
        makeFile(root + QStringLiteral("/existing.txt"), 1);
        makeFile(root + QStringLiteral("/sub/inner.txt"), 1);
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        c.watch = true;
        IndexManager m;
        m.setDatabasePath(QString());
        m.setUpdateDelay(200);
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));
        QCOMPARE(count(m, QStringLiteral("existing")), size_t(1));
        QTest::qWait(500); // let the watcher settle (inotify adds its watches after the scan)
        qInfo("watcher: %s", qPrintable(m.watcherText()));

        makeFile(root + QStringLiteral("/brand_new_file.txt"), 42);
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("brand_new_file")), size_t(1), 15000);

        makeFile(root + QStringLiteral("/sub/deeper/nested_new.txt"), 3);
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("nested_new")), size_t(1), 15000);

        // Files inside a folder created after the scan are seen too.
        QTest::qWait(300);
        makeFile(root + QStringLiteral("/sub/deeper/second_wave.txt"), 3);
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("second_wave")), size_t(1), 15000);

        QVERIFY(QFile::rename(root + QStringLiteral("/existing.txt"), root + QStringLiteral("/renamed_one.txt")));
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("renamed_one")), size_t(1), 15000);
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("existing")), size_t(0), 15000);

        QVERIFY(QFile::remove(root + QStringLiteral("/sub/inner.txt")));
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("inner.txt")), size_t(0), 15000);

        QVERIFY(QDir(root + QStringLiteral("/sub")).removeRecursively());
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("nested_new")), size_t(0), 15000);

        // Size changes are picked up.
        makeFile(root + QStringLiteral("/brand_new_file.txt"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("brand_new_file size:5000")), size_t(1), 15000);
    }

    void savedIndexLoadsBeforeScan()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/persist");
        makeFile(root + QStringLiteral("/saved_entry.txt"), 1);
        const QString db = tmp.path() + QStringLiteral("/idx.usdb");
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        c.watch = false;
        {
            IndexManager m;
            m.setDatabasePath(db);
            m.start(c, false);
            QVERIFY(m.waitIdle(30000));
        } // saved on the way out
        QVERIFY(QFile::exists(db));
        // Next start with a slow scan: the saved index is searchable right away.
        c.testDelayMsPerFolder = 1500;
        IndexManager m2;
        m2.setDatabasePath(db);
        QSignalSpy changed(&m2, &IndexManager::indexChanged);
        m2.start(c, true);
        QTRY_VERIFY_WITH_TIMEOUT(m2.snapshot() != nullptr, 1000);
        QVERIFY(m2.state() != IndexManager::State::Idle || changed.count() >= 1);
        QCOMPARE(count(m2, QStringLiteral("saved_entry")), size_t(1));
        QVERIFY(m2.waitIdle(30000));
    }

    // First scan of several locations: each becomes searchable as soon as it is
    // scanned, and closing mid-scan saves what is done (marked partial).
    void firstScanShowsEachRootAsItFinishes()
    {
        QTemporaryDir tmp;
        const QString fast = tmp.path() + QStringLiteral("/fast");
        const QString slow = tmp.path() + QStringLiteral("/slow");
        makeFile(fast + QStringLiteral("/early_bird.txt"), 1);
        QString deep = slow;
        for (int i = 0; i < 12; ++i)
            deep += QStringLiteral("/d%1").arg(i); // a chain: listed one after another
        makeFile(deep + QStringLiteral("/late_comer.txt"), 1);
        const QString db = tmp.path() + QStringLiteral("/idx.usdb");
        IndexConfig c;
        c.roots = {fast, slow};
        c.useNtfsMft = false;
        c.watch = false;
        c.testDelayMsPerFolder = 250; // slow root: about 3 s
        {
            IndexManager m;
            m.setDatabasePath(db);
            m.start(c, false);
            QTRY_VERIFY_WITH_TIMEOUT(m.snapshot() != nullptr, 2500);
            QVERIFY(m.snapshot()->partial);
            QVERIFY(m.state() == IndexManager::State::Scanning);
            QCOMPARE(count(m, QStringLiteral("early_bird")), size_t(1));
            QCOMPARE(count(m, QStringLiteral("late_comer")), size_t(0));
            QVERIFY(m.statusText().contains(QStringLiteral("1 of 2")));
        } // closed mid-scan
        QString err;
        auto saved = loadIndex(db, c.fingerprint(), &err);
        QVERIFY2(saved, qPrintable(err));
        QVERIFY(saved->partial);

        // Next start: the saved partial index shows at once; the scan completes it.
        IndexManager m2;
        m2.setDatabasePath(db);
        m2.start(c, true);
        QTRY_VERIFY_WITH_TIMEOUT(m2.snapshot() != nullptr, 1000);
        QCOMPARE(count(m2, QStringLiteral("early_bird")), size_t(1));
        QVERIFY(m2.waitIdle(30000));
        QVERIFY(!m2.snapshot()->partial);
        QCOMPARE(count(m2, QStringLiteral("late_comer")), size_t(1));
    }

    // A rescan with a complete index never swaps in a partial one.
    void rescanKeepsCompleteIndex()
    {
        QTemporaryDir tmp;
        const QString a = tmp.path() + QStringLiteral("/a");
        const QString b = tmp.path() + QStringLiteral("/b");
        makeFile(a + QStringLiteral("/one.txt"), 1);
        makeFile(b + QStringLiteral("/x/y/z/w/v/u/two.txt"), 1);
        IndexConfig c;
        c.roots = {a, b};
        c.useNtfsMft = false;
        c.watch = false;
        IndexManager m;
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));
        IndexPtr complete = m.snapshot();
        QVERIFY(complete && !complete->partial);
        c.testDelayMsPerFolder = 300;
        QSignalSpy changed(&m, &IndexManager::indexChanged);
        m.setConfig(c);
        QTest::qWait(1000); // first root done, second still running
        QVERIFY(m.state() == IndexManager::State::Scanning);
        QCOMPARE(m.snapshot(), complete);
        QVERIFY(m.waitIdle(30000));
        QVERIFY(!m.snapshot()->partial);
        QCOMPARE(count(m, QStringLiteral("two")), size_t(1));
    }

    // Memory limit: above it the saved index is read in place from its file; raising
    // the limit brings it back into memory; changes go to the file at the next save.
    void memoryLimitReadsIndexFromFile()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/data");
        for (int i = 0; i < 50; ++i)
            makeFile(QStringLiteral("%1/d%2/file_%3.txt").arg(root).arg(i % 5).arg(i), 10);
        const QString db = tmp.path() + QStringLiteral("/index.usdb");
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        c.watch = false;
        {
            IndexManager m;
            m.setDatabasePath(db);
            m.setMemoryLimitMiB(1); // below what USearch itself needs: always over
            m.start(c, false);
            QVERIFY(m.waitIdle(30000));
            QVERIFY(QFile::exists(db));
            QVERIFY(m.snapshot()->isMapped());
            QVERIFY(m.memoryInfo().onDisk);
            QCOMPARE(count(m, QStringLiteral("file_")), size_t(50));

            // Raised: back into memory, same contents.
            QSignalSpy changed(&m, &IndexManager::indexChanged);
            m.setMemoryLimitMiB(16384);
            QVERIFY(m.waitIdle(30000));
            QVERIFY(!m.snapshot()->isMapped());
            QCOMPARE(changed.count(), 1);
            QCOMPARE(count(m, QStringLiteral("file_")), size_t(50));

            // Lowered again: the file already holds this index, so it is just mapped.
            m.setMemoryLimitMiB(1);
            QVERIFY(m.waitIdle(30000));
            QVERIFY(m.snapshot()->isMapped());

            // A change: still read from the file, with only the change on top in memory;
            // saving compacts it into the file again.
            const IndexPtr beforeChange = m.snapshot();
            makeFile(root + QStringLiteral("/d0/added.txt"), 1);
            QFile::remove(root + QStringLiteral("/d1/file_1.txt"));
            m.requestRefresh({{nat(root + QStringLiteral("/d0")).toStdString(), false},
                              {nat(root + QStringLiteral("/d1")).toStdString(), false}});
            QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("added")), size_t(1), 10000);
            QVERIFY(m.waitIdle(30000));
            IndexPtr withChange = m.snapshot();
            QVERIFY(withChange->isMapped());
            QVERIFY(withChange->layered());
            QCOMPARE(withChange->deleted, uint64_t(1));
            QVERIFY(withChange->changeBytes() < (size_t(1) << 20));
            QCOMPARE(withChange->liveCount(), beforeChange->size()); // one added, one deleted
            QCOMPARE(count(m, QStringLiteral("file_1.txt")), size_t(0));
            m.saveNow();
            QVERIFY(m.snapshot()->isMapped());
            QVERIFY(!m.snapshot()->layered());
            QCOMPARE(m.snapshot()->size(), beforeChange->size());
            QCOMPARE(listing(*m.snapshot()), listing(*withChange));
            QCOMPARE(count(m, QStringLiteral("added")), size_t(1));
        }
        {
            // Next start: loaded straight from the file, nothing copied. The start-up
            // rescan follows at once and is briefly in memory until it is saved, so the
            // loaded index is caught when it is published, not polled for.
            IndexManager m;
            m.setDatabasePath(db);
            m.setMemoryLimitMiB(1);
            c.watch = false;
            IndexPtr loaded;
            connect(&m, &IndexManager::indexChanged, &m, [&m, &loaded] {
                if (!loaded)
                    loaded = m.snapshot();
            }, Qt::DirectConnection);
            m.start(c, true);
            QVERIFY(m.waitIdle(30000));
            QVERIFY(loaded);
            QVERIFY(loaded->isMapped());
            QCOMPARE(find(loaded, QStringLiteral("file_")).ids.size(), size_t(49)); // one was deleted above
            // After the rescan has been saved, it is read from the file again.
            QVERIFY(m.snapshot()->isMapped());
            QCOMPARE(count(m, QStringLiteral("file_")), size_t(49));

            // Forget-on-restart: the index moves into memory and the file is shredded.
            m.setPersistence(IndexManager::Persistence::None);
            QVERIFY(!m.snapshot()->isMapped());
            QCOMPARE(count(m, QStringLiteral("file_")), size_t(49)); // one was deleted above
            QVERIFY(!QFile::exists(db));
        }
        const QStringList left = QDir(tmp.path()).entryList({QStringLiteral("index.usdb*")}, QDir::Files);
        QVERIFY2(left.isEmpty(), qPrintable(left.join(QLatin1Char(' '))));
    }

    // Search in: only the ticked locations, results only (the index keeps everything).
    void searchOnlyInLocations()
    {
        QTemporaryDir tmp;
        const QString a = tmp.path() + QStringLiteral("/drive_a");
        const QString b = tmp.path() + QStringLiteral("/drive_b");
        const QString cc = tmp.path() + QStringLiteral("/drive_c");
        makeFile(a + QStringLiteral("/report.txt"), 1);
        makeFile(b + QStringLiteral("/sub/report.txt"), 1);
        makeFile(cc + QStringLiteral("/deep/er/report.txt"), 1);
        IndexConfig c;
        c.roots = {a, b, cc};
        c.useNtfsMft = false;
        c.watch = false;
        IndexManager m;
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));
        IndexPtr ix = m.snapshot();
        QCOMPARE(find(ix, QStringLiteral("report")).ids.size(), size_t(3));
        const std::vector<std::string> roots = c.nativeRoots();

        auto inOnly = [&](std::vector<std::string> locs, const QString &q) {
            const std::vector<uint8_t> within = entriesUnder(*ix, locs);
            QString err;
            QueryPtr query = Query::parse(q, {}, &err);
            return runSearch(ix, *query, SortKey::Name, false, {}, 0, nullptr, &within);
        };
        SearchResult r = inOnly({roots[1]}, QStringLiteral("report"));
        QCOMPARE(r.ids.size(), size_t(1));
        QVERIFY(QString::fromStdString(ix->path(r.ids[0])).startsWith(nat(b)));
        QCOMPARE(inOnly({roots[0], roots[2]}, QStringLiteral("report")).ids.size(), size_t(2));
        // Match-everything is filtered too: drive_b has sub + report.txt.
        QCOMPARE(inOnly({roots[1]}, QString()).ids.size(), size_t(2));
        // Trailing separator / case differences still name the same location.
        QCOMPARE(inOnly({roots[1] + std::string(1, kSep)}, QStringLiteral("report")).ids.size(), size_t(1));
        QVERIFY(sameRootPath(roots[1], roots[1] + std::string(1, kSep)));

        // Through the search controller (what the window uses).
        SearchController sc(&m);
        QSignalSpy done(&sc, &SearchController::finished);
        sc.setLocations({QString::fromStdString(roots[2])});
        sc.submit(QStringLiteral("report"), {}, SortKey::Name, false);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
        auto res = done.takeFirst().at(1).value<SearchResultPtr>();
        QCOMPARE(res->ids.size(), size_t(1));
        sc.setLocations({});
        sc.submit(QStringLiteral("report"), {}, SortKey::Name, false);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
        QCOMPARE(done.takeFirst().at(1).value<SearchResultPtr>()->ids.size(), size_t(3));
    }

    // A drive mounted inside an indexed folder (Linux /media/<user>/USB, a macOS volume
    // under an indexed folder) is not a root: searching only in it must still work.
    void searchInFolderInsideLocation()
    {
        QTemporaryDir tmp;
        const QString top = tmp.path() + QStringLiteral("/media");
        makeFile(top + QStringLiteral("/USB_STICK/report.txt"), 1);
        makeFile(top + QStringLiteral("/USB_STICK/deep/report.txt"), 1);
        makeFile(top + QStringLiteral("/OTHER DISK/report.txt"), 1);
        IndexConfig c;
        c.roots = {top};
        c.useNtfsMft = false;
        c.watch = false;
        IndexManager m;
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));
        IndexPtr ix = m.snapshot();
        QCOMPARE(find(ix, QStringLiteral("report")).ids.size(), size_t(3));

        const std::string stick = normalizePath(top + QStringLiteral("/USB_STICK"));
        const std::string other = normalizePath(top + QStringLiteral("/OTHER DISK"));
        QVERIFY(isIndexedLocation(*ix, stick));
        QVERIFY(isIndexedLocation(*ix, other));
        QVERIFY(isIndexedLocation(*ix, normalizePath(top)));
        QVERIFY(!isIndexedLocation(*ix, normalizePath(top + QStringLiteral("/USB_STICK/report.txt")))); // a file
        QVERIFY(!isIndexedLocation(*ix, normalizePath(top + QStringLiteral("/GONE"))));
        QVERIFY(!isIndexedLocation(*ix, normalizePath(tmp.path())));

        auto inOnly = [&](std::vector<std::string> locs) {
            const std::vector<uint8_t> within = entriesUnder(*ix, locs);
            QString err;
            QueryPtr query = Query::parse(QStringLiteral("report"), {}, &err);
            return runSearch(ix, *query, SortKey::Name, false, {}, 0, nullptr, &within).ids.size();
        };
        QCOMPARE(inOnly({stick}), size_t(2));
        QCOMPARE(inOnly({other}), size_t(1));
        QCOMPARE(inOnly({stick, other}), size_t(3));
        QCOMPARE(inOnly({stick + std::string(1, kSep)}), size_t(2)); // trailing separator

        SearchController sc(&m);
        QSignalSpy done(&sc, &SearchController::finished);
        sc.setLocations({QString::fromStdString(other)});
        sc.submit(QStringLiteral("report"), {}, SortKey::Name, false);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
        QCOMPARE(done.takeFirst().at(1).value<SearchResultPtr>()->ids.size(), size_t(1));
    }

    // A root inside another root (e.g. "/" and a drive in /media/<user>) is indexed once,
    // as its own location, and live updates inside it are not doubled either.
    void nestedRootsIndexedOnce()
    {
        QTemporaryDir tmp;
        const QString top = tmp.path() + QStringLiteral("/top");
        const QString inner = top + QStringLiteral("/mnt/drive");
        makeFile(top + QStringLiteral("/outside.txt"), 1);
        makeFile(inner + QStringLiteral("/sub/inside.txt"), 1);
        IndexConfig c;
        c.roots = {top, inner};
        c.useNtfsMft = false;
        c.watch = true;
        IndexManager m;
        m.setDatabasePath(QString());
        m.setUpdateDelay(200);
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));
        IndexPtr ix = m.snapshot();
        QCOMPARE(find(ix, QStringLiteral("inside.txt")).ids.size(), size_t(1));
        QCOMPARE(find(ix, QStringLiteral("outside.txt")).ids.size(), size_t(1));
        QCOMPARE(find(ix, QStringLiteral("sub")).ids.size(), size_t(1));
        QCOMPARE(ix->roots.size(), size_t(2));
        // The inner root's folder is listed once (under the outer root it is skipped).
        QCOMPARE(find(ix, QStringLiteral("drive")).ids.size(), size_t(0));

        const std::vector<uint8_t> within = entriesUnder(*ix, {normalizePath(inner)});
        QString err;
        QueryPtr q = Query::parse(QString(), {}, &err);
        QCOMPARE(runSearch(ix, *q, SortKey::Name, false, {}, 0, nullptr, &within).ids.size(), size_t(2)); // sub, inside.txt

        QTest::qWait(500); // let the watcher settle
        makeFile(inner + QStringLiteral("/sub/live_inside.txt"), 1);
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("live_inside")), size_t(1), 15000);
        makeFile(top + QStringLiteral("/mnt/live_outer.txt"), 1);
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("live_outer")), size_t(1), 15000);
        QTest::qWait(1000); // any doubled update would have landed by now
        QCOMPARE(count(m, QStringLiteral("live_inside")), size_t(1));
        QCOMPARE(count(m, QStringLiteral("drive")), size_t(0));
    }
};

QTEST_GUILESS_MAIN(TestManager)
#include "tst_manager.moc"

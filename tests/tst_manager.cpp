// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// The two things USearch exists for:
//  1. searching keeps working (fast, on the old snapshot) while the index is rebuilt;
//  2. file changes show up without a full rescan (inotify / FSEvents / Windows notifications).
#include "testutil.h"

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
};

QTEST_GUILESS_MAIN(TestManager)
#include "tst_manager.moc"

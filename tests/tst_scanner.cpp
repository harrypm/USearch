// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Folder walk, excludes, incremental refresh and the index file, on a real temp folder.
#include "testutil.h"

#include "core/database.h"
#include "core/scanner.h"
#include "core/update.h"

#include <QStandardPaths>
#include <QTemporaryDir>

#ifndef _WIN32
#include <unistd.h>
#endif

using namespace us;
using namespace testutil;

class TestScanner : public QObject {
    Q_OBJECT
private:
    QTemporaryDir m_tmp;
    QString m_root;
    IndexConfig m_cfg;

    std::shared_ptr<Index> scan(const IndexConfig &cfg)
    {
        std::atomic<bool> cancel{false};
        Scanner s(cfg, &cancel);
        return s.scanAll();
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(m_tmp.isValid());
        m_root = m_tmp.path() + QStringLiteral("/tree");
        const QDateTime old(QDate(2020, 2, 3), QTime(4, 5, 6));
        makeFile(m_root + QStringLiteral("/a/one.txt"), 100, old);
        makeFile(m_root + QStringLiteral("/a/two.bin"), 5000);
        makeFile(m_root + QStringLiteral("/a/b/c/deep.dat"), 12345);
        makeFile(m_root + QStringLiteral("/b/Ünïcode Straße ✓.txt"), 7);
        makeFile(m_root + QStringLiteral("/node_modules/pkg/index.js"), 50);
        makeFile(m_root + QStringLiteral("/skipme/x.txt"), 1);
        makeFile(m_root + QStringLiteral("/.hidden"), 3);
        setHidden(m_root + QStringLiteral("/.hidden"));
        QDir().mkpath(m_root + QStringLiteral("/empty"));
#ifndef _WIN32
        // A link back up the tree must be listed but not followed.
        QVERIFY(symlink("..", (m_root + QStringLiteral("/a/loop")).toUtf8().constData()) == 0);
#endif
        m_cfg.roots = {m_root};
        m_cfg.useNtfsMft = false;
    }

    void walk()
    {
        auto ix = scan(m_cfg);
        QVERIFY(ix);
        const QSet<QString> got = listing(*ix);
        const QString r = nat(m_root);
        const QChar s = QDir::separator();
        auto f = [&](const QString &rel) { return r + s + QDir::toNativeSeparators(rel); };
        QSet<QString> want = {
            f("a") + " /", f("a/one.txt") + " #100", f("a/two.bin") + " #5000",
            f("a/b") + " /", f("a/b/c") + " /", f("a/b/c/deep.dat") + " #12345",
            f("b") + " /", f("b/Ünïcode Straße ✓.txt") + " #7",
            f("node_modules") + " /", f("node_modules/pkg") + " /", f("node_modules/pkg/index.js") + " #50",
            f("skipme") + " /", f("skipme/x.txt") + " #1", f(".hidden") + " #3", f("empty") + " /",
        };
#ifndef _WIN32
        // The link is listed as one entry and nothing below it.
        bool hasLoop = false;
        for (const QString &g : got) {
            hasLoop = hasLoop || g.startsWith(f("a/loop") + " #");
            QVERIFY2(!g.startsWith(f("a/loop") + s), qPrintable(g));
        }
        QVERIFY(hasLoop);
        QSet<QString> gotNoLoop = got;
        for (const QString &g : got) {
            if (g.startsWith(f("a/loop")))
                gotNoLoop.remove(g);
        }
        QCOMPARE(gotNoLoop, want);
#else
        QCOMPARE(got, want);
#endif
        // Folder totals and dates
        const uint32_t a = ix->find(f("a").toStdString());
        QVERIFY(a != kNoParent);
        QVERIFY(ix->entries[a].size >= 100 + 5000 + 12345);
        const uint32_t one = ix->find(f("a/one.txt").toStdString());
        QCOMPARE(ix->entries[one].mtime, QDateTime(QDate(2020, 2, 3), QTime(4, 5, 6)).toSecsSinceEpoch());
        QVERIFY(ix->entries[ix->find(f(".hidden").toStdString())].flags & kIsHidden);
    }

    void excludes()
    {
        IndexConfig c = m_cfg;
        c.excludeNames = {QStringLiteral("node_modules;*.BIN")};
        c.excludePaths = {m_root + QStringLiteral("/skipme")};
        c.excludeHidden = true;
        auto ix = scan(c);
        const QSet<QString> got = listing(*ix);
        for (const QString &g : got) {
            QVERIFY2(!g.contains(QStringLiteral("node_modules")), qPrintable(g));
            QVERIFY2(!g.contains(QStringLiteral("two.bin")), qPrintable(g));
            QVERIFY2(!g.contains(QStringLiteral("skipme")), qPrintable(g));
            QVERIFY2(!g.contains(QStringLiteral(".hidden")), qPrintable(g));
        }
        QVERIFY(ix->find((nat(m_root) + QDir::separator() + QStringLiteral("a") + QDir::separator() + QStringLiteral("one.txt")).toStdString()) != kNoParent);
    }

    void missingRoot()
    {
        IndexConfig c = m_cfg;
        c.roots << m_tmp.path() + QStringLiteral("/does-not-exist");
        auto ix = scan(c);
        QVERIFY(ix);
        QCOMPARE(ix->roots.size(), size_t(2));
    }

    void cancel()
    {
        std::atomic<bool> cancel{true};
        Scanner s(m_cfg, &cancel);
        QVERIFY(!s.scanAll());
    }

    // Change the tree, refresh only the changed folders, and compare with a full rescan.
    void incrementalMatchesFullScan()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/inc");
        makeFile(root + QStringLiteral("/keep/k.txt"), 10);
        makeFile(root + QStringLiteral("/gone/g1.txt"), 10);
        makeFile(root + QStringLiteral("/gone/sub/g2.txt"), 10);
        makeFile(root + QStringLiteral("/edit/e.txt"), 10);
        makeFile(root + QStringLiteral("/ren/old/r.txt"), 10);
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        auto before = scan(c);

        QVERIFY(QDir(root + QStringLiteral("/gone")).removeRecursively());
        makeFile(root + QStringLiteral("/edit/e.txt"), 999);
        makeFile(root + QStringLiteral("/edit/new.txt"), 5);
        makeFile(root + QStringLiteral("/fresh/a/b/c.txt"), 77);
        QVERIFY(QDir().rename(root + QStringLiteral("/ren/old"), root + QStringLiteral("/ren/new")));

        std::vector<RefreshRequest> reqs = {
            {normalizePath(root), false},                         // gone + fresh
            {normalizePath(root + QStringLiteral("/edit")), false},
            {normalizePath(root + QStringLiteral("/ren")), false},
            {normalizePath(root + QStringLiteral("/gone/sub")), false}, // no longer exists
            {normalizePath(root + QStringLiteral("/fresh/a/b")), false}, // not indexed yet
        };
        std::atomic<bool> cancel{false};
        Scanner s(c, &cancel);
        size_t reread = 0;
        auto updated = applyRefresh(*before, reqs, s, &reread);
        QVERIFY(updated);
        auto full = scan(c);
        QCOMPARE(listing(*updated), listing(*full));
        // Merged name order must equal a full sort.
        QStringList updOrder, fullOrder;
        for (uint32_t id : updated->byName)
            updOrder << QString::fromStdString(updated->path(id));
        for (uint32_t id : full->byName)
            fullOrder << QString::fromStdString(full->path(id));
        QCOMPARE(updOrder, fullOrder);
        QCOMPARE(updated->fileCount, full->fileCount);
        QCOMPARE(updated->folderCount, full->folderCount);
        QVERIFY(reread >= 3);
        // Folder totals are recomputed.
        const uint32_t edit = updated->find(normalizePath(root + QStringLiteral("/edit")));
        QCOMPARE(updated->entries[edit].size, int64_t(999 + 5));
        // A recursive refresh of the root also matches.
        auto again = applyRefresh(*before, {{normalizePath(root), true}}, s);
        QCOMPARE(listing(*again), listing(*full));
    }

    // Each root is published as soon as it is scanned, already sorted by name.
    void partialPerRoot()
    {
        const QString a = m_tmp.path() + QStringLiteral("/partA");
        const QString b = m_tmp.path() + QStringLiteral("/partB");
        for (const char *n : {"Zeta.txt", "alpha.txt", "Mid.txt", "beta"})
            makeFile(a + QLatin1Char('/') + QLatin1String(n), 3);
        for (const char *n : {"Alpha.txt", "gamma.txt", "sub/Beta.txt", "sub/zz.txt"})
            makeFile(b + QLatin1Char('/') + QLatin1String(n), 5);
        IndexConfig c;
        c.roots = {a, b};
        c.useNtfsMft = false;
        std::atomic<bool> cancel{false};
        Scanner s(c, &cancel);
        std::vector<std::shared_ptr<Index>> parts;
        s.setRootDone([&](std::shared_ptr<Index> p, size_t done, size_t total) {
            QCOMPARE(done, size_t(1));
            QCOMPARE(total, size_t(2));
            parts.push_back(p);
        });
        auto full = s.scanAll();
        QVERIFY(full && !full->partial);
        QCOMPARE(parts.size(), size_t(1)); // not called for the last root
        const Index &p = *parts[0];
        QVERIFY(p.partial);
        QCOMPARE(p.roots.size(), size_t(1));
        QCOMPARE(p.byName.size(), p.size());
        QCOMPARE(p.fileCount, uint64_t(4));
        QCOMPARE(p.entries[p.roots[0]].size, int64_t(12)); // folder sizes summed in the copy
        auto sortedIds = [](const Index &ix) {
            std::vector<uint32_t> ids(ix.size());
            for (uint32_t i = 0; i < ids.size(); ++i)
                ids[i] = i;
            sortByName(ix, ids);
            return ids;
        };
        QCOMPARE(p.byName, sortedIds(p));
        QCOMPARE(full->byName, sortedIds(*full)); // merged order == full sort
        QCOMPARE(full->entries[full->roots[0]].size, int64_t(12)); // builder sizes untouched by the copy
        QCOMPARE(full->fileCount, uint64_t(8));
        QCOMPARE(find(parts[0], QStringLiteral("alpha")).ids.size(), size_t(1));
        QCOMPARE(find(full, QStringLiteral("alpha")).ids.size(), size_t(2));
    }

    void database()
    {
        auto ix = scan(m_cfg);
        const QString file = m_tmp.path() + QStringLiteral("/index.usdb");
        QString err;
        QVERIFY2(saveIndex(*ix, file, m_cfg.fingerprint(), &err), qPrintable(err));
        auto back = loadIndex(file, m_cfg.fingerprint(), &err);
        QVERIFY2(back, qPrintable(err));
        QCOMPARE(listing(*back), listing(*ix));
        QCOMPARE(back->byName, ix->byName);
        QCOMPARE(back->fileCount, ix->fileCount);
        QCOMPARE(back->builtAtMs, ix->builtAtMs);
        QVERIFY(!back->partial);
        {
            auto part = std::make_shared<Index>(*ix);
            part->partial = true;
            const QString pf = m_tmp.path() + QStringLiteral("/partial.usdb");
            QVERIFY(saveIndex(*part, pf, m_cfg.fingerprint(), &err));
            auto pb = loadIndex(pf, m_cfg.fingerprint(), &err);
            QVERIFY2(pb && pb->partial, qPrintable(err));
        }
        // Other settings: not loaded.
        IndexConfig other = m_cfg;
        other.excludeHidden = true;
        QVERIFY(!loadIndex(file, other.fingerprint(), &err));
        // Damaged file: not loaded, no crash.
        {
            QFile f(file);
            QVERIFY(f.open(QIODevice::ReadWrite));
            f.resize(f.size() - 3);
        }
        QVERIFY(!loadIndex(file, m_cfg.fingerprint(), &err));
        QFile junk(file);
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write("this is not an index");
        junk.close();
        QVERIFY(!loadIndex(file, QByteArray(), &err));
    }
};

QTEST_GUILESS_MAIN(TestScanner)
#include "tst_scanner.moc"

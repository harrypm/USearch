// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Folder walk, excludes, incremental refresh and the index file, on a real temp folder.
#include "testutil.h"

#include "core/database.h"
#include "core/scanner.h"
#include "core/update.h"

#include <QDirIterator>
#include <QMap>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <random>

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
        updated->forEachByName([&](uint32_t id) { updOrder << QString::fromStdString(updated->path(id)); });
        full->forEachByName([&](uint32_t id) { fullOrder << QString::fromStdString(full->path(id)); });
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

    // Live updates change only what changed (stable ids, deleted marks, additions at
    // the end, copied blocks). Chains of random changes must always give the same
    // index as a full scan: paths, file sizes, every folder total, name order,
    // counts and search results; also after saving and reading back from the file.
    void liveUpdateChainsMatchFullScan()
    {
        const QString root = m_tmp.path() + QStringLiteral("/chain");
        std::mt19937 rng(20261206);
        auto pick = [&rng](int n) { return int(std::uniform_int_distribution<int>(0, n - 1)(rng)); };
        int serial = 0;
        auto newName = [&serial](const char *prefix) { return QStringLiteral("%1%2").arg(QLatin1String(prefix)).arg(++serial); };
        // Starting tree: a few levels, shared names in different folders.
        for (int d = 0; d < 6; ++d) {
            for (int f = 0; f < 5; ++f)
                makeFile(QStringLiteral("%1/dir%2/sub%3/file%4.txt").arg(root).arg(d).arg(f % 2).arg(f), 10 + f);
            makeFile(QStringLiteral("%1/dir%2/same.txt").arg(root).arg(d), 7);
        }
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        std::atomic<bool> cancel{false};
        Scanner s(c, &cancel);

        auto folders = [](const Index &ix) {
            QMap<QString, qint64> out;
            for (uint32_t i = 0; i < ix.size(); ++i) {
                if (ix.isDir(i) && !ix.isDeleted(i))
                    out.insert(QString::fromStdString(ix.path(i)), ix.entries[i].size);
            }
            return out;
        };
        auto nameKeys = [](const Index &ix) {
            QStringList out;
            ix.forEachByName([&](uint32_t id) {
                if (!(ix.entries[id].flags & kIsRoot))
                    out << QString::fromStdString(std::string(ix.name(id)));
            });
            return out;
        };
        auto found = [](const std::shared_ptr<Index> &ix, const QString &q) {
            QSet<QString> out;
            for (uint32_t id : find(ix, q).ids)
                out.insert(QString::fromStdString(ix->path(id)));
            return out;
        };
        auto same = [&](const std::shared_ptr<Index> &a, const std::shared_ptr<Index> &b, const QString &what) {
            if (listing(*a) != listing(*b))
                return QStringLiteral("%1: listing differs").arg(what);
            if (folders(*a) != folders(*b))
                return QStringLiteral("%1: folder totals differ").arg(what);
            if (nameKeys(*a) != nameKeys(*b))
                return QStringLiteral("%1: name order differs").arg(what);
            if (a->fileCount != b->fileCount || a->folderCount != b->folderCount)
                return QStringLiteral("%1: counts %2/%3 vs %4/%5").arg(what).arg(a->fileCount).arg(a->folderCount)
                    .arg(b->fileCount).arg(b->folderCount);
            for (const QString &q : {QStringLiteral("txt"), QStringLiteral("same"), QStringLiteral("dir"), QString()}) {
                if (found(a, q) != found(b, q))
                    return QStringLiteral("%1: search '%2' differs").arg(what, q);
            }
            return QString();
        };

        std::shared_ptr<Index> cur = scan(c);
        const QString db = m_tmp.path() + QStringLiteral("/chain.usdb");
        int done[8] = {0};
        uint64_t sawDeleted = 0, sawAdded = 0, sawCopied = 0, sawLayeredOnLayered = 0;
        for (int round = 0; round < 24; ++round) {
            // Everything below the root, as it is on disk now.
            QStringList files, dirs;
            QDirIterator it(root, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString p = it.next();
                (QFileInfo(p).isDir() ? dirs : files) << p;
            }
            std::vector<RefreshRequest> reqs;
            auto changed = [&](const QString &folder) {
                // Like a watcher: the folder whose contents changed. Sometimes a wider
                // request instead: a recursive one on a parent, or on the whole root.
                const int w = pick(8);
                if (w == 0)
                    reqs.push_back({normalizePath(root), true});
                else if (w == 1 && folder != root)
                    reqs.push_back({normalizePath(QFileInfo(folder).absolutePath()), true});
                else
                    reqs.push_back({normalizePath(folder), false});
            };
            const int ops = 2 + pick(6);
            for (int op = 0; op < ops; ++op) {
                const QString anyDir = dirs.isEmpty() || pick(4) == 0 ? root : dirs[pick(int(dirs.size()))];
                const int kind = pick(8);
                const size_t reqsBefore = reqs.size();
                switch (kind) {
                case 0: // new file
                    makeFile(anyDir + QLatin1Char('/') + newName("new") + QStringLiteral(".txt"), 1 + pick(500));
                    changed(anyDir);
                    break;
                case 1: // new nested folders
                    makeFile(anyDir + QLatin1Char('/') + newName("nest") + QStringLiteral("/a/b/deep.txt"), 33);
                    changed(anyDir);
                    break;
                case 2: // file deleted
                    if (!files.isEmpty()) {
                        const QString f = files.takeAt(pick(int(files.size())));
                        if (QFile::remove(f))
                            changed(QFileInfo(f).absolutePath());
                    }
                    break;
                case 3: // file grows or shrinks
                    if (!files.isEmpty()) {
                        const QString f = files[pick(int(files.size()))];
                        if (QFile::exists(f)) {
                            makeFile(f, 1 + pick(3000));
                            changed(QFileInfo(f).absolutePath());
                        }
                    }
                    break;
                case 4: // folder deleted with everything in it
                    if (!dirs.isEmpty()) {
                        const QString d = dirs[pick(int(dirs.size()))];
                        if (QDir(d).exists() && QDir(d).removeRecursively()) {
                            changed(QFileInfo(d).absolutePath());
                            // Its subfolders went too. Writing into one later in this round
                            // would bring d back with only that path, and a watcher would have
                            // reported a delete event in d for each item, not just one in its parent.
                            const QString under = d + QLatin1Char('/');
                            dirs.removeIf([&](const QString &x) { return x == d || x.startsWith(under); });
                        }
                    }
                    break;
                case 5: // renamed
                    if (!files.isEmpty()) {
                        const QString f = files.takeAt(pick(int(files.size())));
                        if (QFile::exists(f)
                            && QFile::rename(f, QFileInfo(f).absolutePath() + QLatin1Char('/') + newName("ren") + QStringLiteral(".txt")))
                            changed(QFileInfo(f).absolutePath());
                    }
                    break;
                case 6: // only the case of the name changes
                    if (!files.isEmpty()) {
                        const QString f = files.takeAt(pick(int(files.size())));
                        const QFileInfo fi(f);
                        if (fi.exists() && QFile::rename(f, fi.absolutePath() + QLatin1Char('/') + fi.fileName().toUpper()))
                            changed(fi.absolutePath());
                    }
                    break;
                case 7: // a file becomes a folder of the same name
                    if (!files.isEmpty()) {
                        const QString f = files.takeAt(pick(int(files.size())));
                        if (QFile::exists(f) && QFile::remove(f)) {
                            makeFile(f + QStringLiteral("/inside.txt"), 5);
                            changed(QFileInfo(f).absolutePath());
                        }
                    }
                    break;
                }
                if (reqs.size() > reqsBefore)
                    ++done[kind];
            }
            if (cur->layered())
                ++sawLayeredOnLayered;
            auto updated = applyRefresh(*cur, reqs, s);
            QVERIFY(updated);
            sawDeleted += updated->deleted;
            sawAdded += updated->fresh ? updated->fresh->size() : 0;
            sawCopied += updated->entries.privateBlocks();
            auto full = scan(c);
            const QString diff = same(updated, full, QStringLiteral("round %1").arg(round));
            QVERIFY2(diff.isEmpty(), qPrintable(diff));
            cur = updated;
            if (round % 4 == 3) {
                // Saved (compacted) and read back from the file; later rounds build on that.
                QString err;
                QVERIFY2(saveIndex(*cur, db, c.fingerprint(), &err), qPrintable(err));
                auto back = loadIndex(db, c.fingerprint(), &err, nullptr, LoadMode::Mapped);
                QVERIFY2(back && back->isMapped() && !back->layered(), qPrintable(err));
                QCOMPARE(back->size(), cur->liveCount());
                const QString d2 = same(back, full, QStringLiteral("round %1 saved").arg(round));
                QVERIFY2(d2.isEmpty(), qPrintable(d2));
                // Compacting in memory gives the same.
                const QString d3 = same(copyToMemory(*cur), full, QStringLiteral("round %1 in memory").arg(round));
                QVERIFY2(d3.isEmpty(), qPrintable(d3));
                cur = back;
            }
        }
        // The test is only worth something if every kind of change really happened.
        for (int k = 0; k < 8; ++k)
            QVERIFY2(done[k] > 0, qPrintable(QStringLiteral("change kind %1 never happened").arg(k)));
        QVERIFY(sawDeleted > 0);
        QVERIFY(sawAdded > 0);
        QVERIFY(sawCopied > 0);
        QVERIFY(sawLayeredOnLayered > 0); // updates on top of earlier updates
        qInfo("change kinds:%d %d %d %d %d %d %d %d, deleted marks %llu, added %llu, copied blocks %llu, rounds on top of changes %llu",
              done[0], done[1], done[2], done[3], done[4], done[5], done[6], done[7],
              (unsigned long long)sawDeleted, (unsigned long long)sawAdded, (unsigned long long)sawCopied,
              (unsigned long long)sawLayeredOnLayered);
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
            // Read in place (memory-mapped): same contents, nothing copied into memory.
            auto mapped = loadIndex(file, m_cfg.fingerprint(), &err, nullptr, LoadMode::Mapped);
            QVERIFY2(mapped, qPrintable(err));
            QVERIFY(mapped->isMapped());
            QCOMPARE(mapped->memoryBytes(), size_t(0));
            QCOMPARE(mapped->dataBytes(), ix->dataBytes());
            QCOMPARE(listing(*mapped), listing(*ix));
            QCOMPARE(mapped->byName, ix->byName);
            QCOMPARE(find(mapped, QStringLiteral("alpha")).ids.size(), find(ix, QStringLiteral("alpha")).ids.size());
            // Saving over the file while it is still read (Windows moves it aside first).
            QVERIFY2(saveIndex(*mapped, file, m_cfg.fingerprint(), &err), qPrintable(err));
            QCOMPARE(listing(*mapped), listing(*ix)); // the old mapping still reads the old file
            auto again = loadIndex(file, m_cfg.fingerprint(), &err, nullptr, LoadMode::Mapped);
            QVERIFY2(again, qPrintable(err));
            QCOMPARE(listing(*again), listing(*ix));
            mapped.reset(); // the moved-aside copy is deleted now
            again.reset();
            const QStringList left = QDir(m_tmp.path()).entryList({QStringLiteral("index.usdb.old-*")}, QDir::Files);
            QVERIFY2(left.isEmpty(), qPrintable(left.join(QLatin1Char(' '))));
        }
        {
            // An older (version 2, unaligned) file with "read from disk" asked for: it is
            // copied into memory, and the mapping stays valid until the copy is done.
            QFile f3(file);
            QVERIFY(f3.open(QIODevice::ReadOnly));
            const QByteArray v3 = f3.readAll();
            f3.close();
            auto u64 = [&v3](int off) {
                quint64 v;
                std::memcpy(&v, v3.constData() + off, 8);
                return v;
            };
            const quint64 n = u64(16), namesBytes = u64(24), foldedBytes = u64(32), roots = u64(40);
            auto pad = [](quint64 b) { return (b + 7) & ~quint64(7); };
            QByteArray v2 = v3.left(112);
            const quint32 two = 2;
            std::memcpy(v2.data() + 8, &two, 4);
            qint64 at = 112;
            for (quint64 bytes : {n * quint64(sizeof(Entry)), namesBytes, foldedBytes, n * 4, roots * 4}) {
                v2.append(v3.mid(at, qsizetype(bytes)));
                at += qint64(pad(bytes));
            }
            QCOMPARE(at, v3.size());
            const QString old = m_tmp.path() + QStringLiteral("/old-v2.usdb");
            QFile f2(old);
            QVERIFY(f2.open(QIODevice::WriteOnly));
            f2.write(v2);
            f2.close();
            auto fromOld = loadIndex(old, m_cfg.fingerprint(), &err, nullptr, LoadMode::Mapped);
            QVERIFY2(fromOld, qPrintable(err));
            QVERIFY(!fromOld->isMapped());
            QCOMPARE(listing(*fromOld), listing(*ix));
            QCOMPARE(fromOld->byName, ix->byName);
        }
        {
            auto part = loadIndex(file, m_cfg.fingerprint(), &err);
            QVERIFY2(part, qPrintable(err));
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

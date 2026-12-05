// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Windows only: reading a whole NTFS drive from its master file table.
// Needs administrator rights; skipped otherwise.
#include "testutil.h"

#include "core/platform.h"
#include "core/scanner.h"

#include <QElapsedTimer>
#include <QStandardPaths>
#include <QTemporaryDir>

using namespace us;
using namespace testutil;

class TestNtfs : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void mftMatchesFolderWalk()
    {
#ifndef _WIN32
        QSKIP("Windows only");
#else
        if (!isElevated())
            QSKIP("needs administrator rights (run elevated to test the MFT reader)");
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/mft");
        makeFile(root + QStringLiteral("/mft_probe_file.bin"), 123457);
        makeFile(root + QStringLiteral("/sub/Ünïcode ✓.txt"), 9);
        const std::string drive = normalizePath(root).substr(0, 3); // "C:\"

        IndexConfig c;
        c.roots = {QString::fromStdString(drive)};
        c.useNtfsMft = true;
        std::atomic<bool> cancel{false};
        Scanner s(c, &cancel);
        QElapsedTimer t;
        t.start();
        auto ix = s.scanAll();
        QVERIFY(ix);
        for (const std::string &n : s.notes())
            qInfo("%s", n.c_str());
        qInfo("%zu entries in %lld ms", ix->size(), t.elapsed());
        QCOMPARE(s.mftRoots().size(), size_t(1));

        const uint32_t probe = ix->find(normalizePath(root + QStringLiteral("/mft_probe_file.bin")));
        QVERIFY(probe != kNoParent);
        QCOMPARE(ix->entries[probe].size, int64_t(123457));
        QVERIFY(ix->find(normalizePath(root + QStringLiteral("/sub/Ünïcode ✓.txt"))) != kNoParent);

        // Folder below the temp root must have the same children as a plain walk.
        const uint32_t sub = ix->find(normalizePath(root));
        QVERIFY(sub != kNoParent);
        IndexConfig wc;
        wc.roots = {root};
        wc.useNtfsMft = false;
        Scanner w(wc, &cancel);
        auto walked = w.scanAll();
        QSet<QString> fromWalk = listing(*walked);
        QSet<QString> fromMft;
        const QString prefix = nat(root) + QDir::separator();
        for (const QString &e : listing(*ix)) {
            if (e.startsWith(prefix))
                fromMft.insert(e);
        }
        QCOMPARE(fromMft, fromWalk);
#endif
    }
};

QTEST_GUILESS_MAIN(TestNtfs)
#include "tst_ntfs.moc"

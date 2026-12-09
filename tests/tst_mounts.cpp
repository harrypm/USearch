// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Linux: a drive mounted or unmounted inside an indexed folder (a USB drive appearing
// in /media/<user>) shows up in the index live, without a rescan.
//
// Mounting needs no root here: the test runs in its own user and mount namespace
// (like "unshare -rm") and mounts a tmpfs. Where unprivileged namespaces are not
// allowed (some containers, Ubuntu 24.04's AppArmor default) the test is skipped.
#include "testutil.h"

#include "core/indexmanager.h"

#include <QCoreApplication>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <fcntl.h>
#include <sched.h>
#include <sys/mount.h>
#include <unistd.h>

using namespace us;
using namespace testutil;

static QString g_whyNoMounts;

// Must run before any thread starts: unshare(CLONE_NEWUSER) needs a single thread.
static void enterOwnMountNamespace()
{
    const uid_t uid = getuid();
    const gid_t gid = getgid();
    if (unshare(CLONE_NEWUSER | CLONE_NEWNS) != 0) {
        g_whyNoMounts = QStringLiteral("unprivileged user namespaces not allowed here");
        return;
    }
    auto write = [](const char *file, const QByteArray &text) {
        const int fd = open(file, O_WRONLY | O_CLOEXEC);
        const bool ok = fd >= 0 && ::write(fd, text.constData(), size_t(text.size())) == text.size();
        if (fd >= 0)
            close(fd);
        return ok;
    };
    write("/proc/self/setgroups", "deny");
    if (!write("/proc/self/uid_map", "0 " + QByteArray::number(uid) + " 1")
        || !write("/proc/self/gid_map", "0 " + QByteArray::number(gid) + " 1")) {
        g_whyNoMounts = QStringLiteral("cannot map the user in the new namespace");
        return;
    }
    if (mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0)
        g_whyNoMounts = QStringLiteral("cannot make mounts private in the new namespace");
}

class TestMounts : public QObject {
    Q_OBJECT
private:
    static size_t count(IndexManager &m, const QString &q) { return find(m.snapshot(), q).ids.size(); }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        if (!g_whyNoMounts.isEmpty())
            QSKIP(qPrintable(g_whyNoMounts));
    }

    void driveMountedInsideIndexedFolder()
    {
        QTemporaryDir tmp;
        const QString media = tmp.path() + QStringLiteral("/media");
        const QString usb = media + QStringLiteral("/USB STICK");
        makeFile(media + QStringLiteral("/already_here.txt"), 1);
        QVERIFY(QDir().mkpath(usb));
        IndexConfig c;
        c.roots = {media};
        c.useNtfsMft = false;
        c.watch = true;
        IndexManager m;
        m.setDatabasePath(QString());
        m.setUpdateDelay(200);
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));
        QCOMPARE(count(m, QStringLiteral("already_here")), size_t(1));
        QTest::qWait(500); // let the watcher settle

        // Plugged in: a file system appears on the empty folder, with files already on it.
        const QByteArray mp = usb.toLocal8Bit();
        if (mount("usearch-test", mp.constData(), "tmpfs", 0, "size=4m") != 0)
            QSKIP("cannot mount a tmpfs in the test namespace");
        makeFile(usb + QStringLiteral("/holiday/photo_on_stick.jpg"), 10);
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("photo_on_stick")), size_t(1), 15000);
        QCOMPARE(count(m, QStringLiteral("holiday")), size_t(1));

        // Changes on the mounted drive are watched like any other folder.
        QTest::qWait(300);
        makeFile(usb + QStringLiteral("/holiday/later_on_stick.jpg"), 10);
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("later_on_stick")), size_t(1), 15000);

        // Search in the drive alone.
        IndexPtr ix = m.snapshot();
        QVERIFY(isIndexedLocation(*ix, normalizePath(usb)));
        const std::vector<uint8_t> within = entriesUnder(*ix, {normalizePath(usb)});
        QString err;
        QueryPtr q = Query::parse(QStringLiteral(".txt|.jpg"), {}, &err);
        QCOMPARE(runSearch(ix, *q, SortKey::Name, false, {}, 0, nullptr, &within).ids.size(), size_t(2));

        // Unplugged: its files are gone, the empty folder stays.
        QCOMPARE(umount2(mp.constData(), MNT_DETACH), 0);
        QTRY_COMPARE_WITH_TIMEOUT(count(m, QStringLiteral("_on_stick")), size_t(0), 15000);
        QCOMPARE(count(m, QStringLiteral("already_here")), size_t(1));
        QCOMPARE(count(m, QStringLiteral("USB STICK")), size_t(1));
    }
};

int main(int argc, char **argv)
{
    enterOwnMountNamespace();
    QCoreApplication app(argc, argv);
    TestMounts t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_mounts.moc"

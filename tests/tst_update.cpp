// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Update checks, checked downloads and the install helper, end to end with file:// URLs.
#include "testutil.h"
#include "releasenotes_sample.h"

#include "core/query.h"
#include "core/updater.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>

using namespace us;

class TestUpdate : public QObject {
    Q_OBJECT

    static QByteArray readAll(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(data);
    }
    static QString url(const QString &path) { return QUrl::fromLocalFile(path).toString(); }

    // A release folder: the asset, SHA256SUMS.txt and a releases list (file:// URLs).
    static QString makeRelease(const QString &dir, const QString &version, const QString &assetName,
                               const QByteArray &assetData, bool goodSum = true)
    {
        write(dir + QLatin1Char('/') + assetName, assetData);
        QByteArray sum = QCryptographicHash::hash(assetData, QCryptographicHash::Sha256).toHex();
        if (!goodSum)
            sum[0] = sum[0] == '0' ? '1' : '0';
        write(dir + QStringLiteral("/SHA256SUMS.txt"), sum + "  " + assetName.toUtf8() + "\n");
        QJsonObject asset{{QStringLiteral("name"), assetName},
                          {QStringLiteral("browser_download_url"), url(dir + QLatin1Char('/') + assetName)},
                          {QStringLiteral("size"), qint64(assetData.size())}};
        QJsonObject sums{{QStringLiteral("name"), QStringLiteral("SHA256SUMS.txt")},
                         {QStringLiteral("browser_download_url"), url(dir + QStringLiteral("/SHA256SUMS.txt"))}};
        QJsonObject rel{{QStringLiteral("tag_name"), QStringLiteral("v") + version},
                        {QStringLiteral("name"), QStringLiteral("USearch v") + version},
                        {QStringLiteral("body"), QStringLiteral("Test notes")},
                        {QStringLiteral("draft"), false},
                        {QStringLiteral("prerelease"), false},
                        {QStringLiteral("assets"), QJsonArray{asset, sums}}};
        write(dir + QStringLiteral("/releases.json"), QJsonDocument(QJsonArray{rel}).toJson());
        return dir + QStringLiteral("/releases.json");
    }

    // Checks, downloads and verifies through the real Updater; true when ready.
    static bool fetch(Updater &u, const QString &json, QString *message)
    {
        qputenv("USEARCH_UPDATE_URL", url(json).toUtf8());
        QSignalSpy checked(&u, &Updater::checkFinished);
        u.check(true);
        if (!checked.wait(10000))
            return false;
        const QList<QVariant> c = checked.takeFirst();
        if (!c.at(1).toBool()) {
            *message = c.at(3).toString();
            return false;
        }
        QSignalSpy done(&u, &Updater::downloadFinished);
        u.download(c.at(2).value<ReleaseInfo>());
        if (!done.wait(10000))
            return false;
        *message = done.first().at(1).toString();
        return done.first().at(0).toBool() && u.isReady();
    }

    // A process that lives for about a second: the helper must wait for it.
    static qint64 shortLivedProcess(QProcess &p)
    {
#ifdef _WIN32
        p.start(QStringLiteral("cmd.exe"), {QStringLiteral("/c"), QStringLiteral("ping -n 3 127.0.0.1 >nul")});
#else
        p.start(QStringLiteral("/bin/sleep"), {QStringLiteral("1")});
#endif
        return p.waitForStarted(5000) ? p.processId() : 0;
    }

private Q_SLOTS:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void cleanup() { qunsetenv("USEARCH_UPDATE_URL"); }

    void versions()
    {
        QCOMPARE(compareVersions(QStringLiteral("v1.0.0"), QStringLiteral("1.0.0")), 0);
        QVERIFY(compareVersions(QStringLiteral("v1.0.1"), QStringLiteral("1.0.0")) > 0);
        QVERIFY(compareVersions(QStringLiteral("v1.10.0"), QStringLiteral("v1.9.9")) > 0);
        QVERIFY(compareVersions(QStringLiteral("1.0"), QStringLiteral("1.0.1")) < 0);
        QCOMPARE(versionPart(QStringLiteral("USearch v2.3.4")), QStringLiteral("2.3.4"));
        QVERIFY(!currentVersion().isEmpty());
    }

    void sums()
    {
        const QByteArray s = "0123456789012345678901234567890123456789012345678901234567890123  usearch_1.0.1_windows_x86_64_setup.exe\n"
                             "ABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCDEFABCD *usearch_1.0.1_linux_amd64.deb\n";
        QCOMPARE(expectedSha256(s, QStringLiteral("usearch_1.0.1_windows_x86_64_setup.exe")),
                 QStringLiteral("0123456789012345678901234567890123456789012345678901234567890123"));
        QCOMPARE(expectedSha256(s, QStringLiteral("usearch_1.0.1_linux_amd64.deb")),
                 QStringLiteral("abcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcd"));
        QVERIFY(expectedSha256(s, QStringLiteral("usearch_1.0.1_linux_arm64.deb")).isEmpty());
    }

    void pick()
    {
        auto rel = [](const char *tag, bool draft, bool pre, bool withSums = true) {
            QJsonArray assets{QJsonObject{{QStringLiteral("name"), QStringLiteral("usearch_%1_windows_x86_64_portable.zip").arg(QString::fromLatin1(tag).mid(1))},
                                          {QStringLiteral("browser_download_url"), QStringLiteral("https://x/a.zip")}},
                              QJsonObject{{QStringLiteral("name"), QStringLiteral("usearch_%1_linux_amd64.deb").arg(QString::fromLatin1(tag).mid(1))},
                                          {QStringLiteral("browser_download_url"), QStringLiteral("https://x/a.deb")}}};
            if (withSums)
                assets.append(QJsonObject{{QStringLiteral("name"), QStringLiteral("SHA256SUMS.txt")},
                                          {QStringLiteral("browser_download_url"), QStringLiteral("https://x/SHA256SUMS.txt")}});
            return QJsonObject{{QStringLiteral("tag_name"), QString::fromLatin1(tag)}, {QStringLiteral("draft"), draft},
                               {QStringLiteral("prerelease"), pre}, {QStringLiteral("assets"), assets}};
        };
        // Newest published wins, whatever the order; drafts and pre-releases are never offered.
        const QByteArray list = QJsonDocument(QJsonArray{rel("v1.0.1", false, false), rel("v3.0.0", true, false),
                                                         rel("v2.0.0", false, true), rel("v1.2.0", false, false),
                                                         rel("v1.1.9", false, false)})
                                    .toJson();
        ReleaseInfo info;
        QString msg;
        QVERIFY2(pickRelease(list, QStringLiteral("_windows_x86_64_portable.zip"), &info, &msg), qPrintable(msg));
        QCOMPARE(info.version, QStringLiteral("1.2.0"));
        QCOMPARE(info.assetName, QStringLiteral("usearch_1.2.0_windows_x86_64_portable.zip"));
        QVERIFY(pickRelease(list, QStringLiteral("_linux_amd64.deb"), &info, &msg));
        QVERIFY(!pickRelease(list, QStringLiteral("_macos_arm64.app.zip"), &info, &msg)); // no such download
        QVERIFY(msg.contains(QStringLiteral("no download")));
        const QByteArray noSums = QJsonDocument(QJsonArray{rel("v1.3.0", false, false, false)}).toJson();
        QVERIFY(!pickRelease(noSums, QStringLiteral("_linux_amd64.deb"), &info, &msg));
        QVERIFY(msg.contains(QStringLiteral("SHA256SUMS")));
        QVERIFY(!pickRelease("not json", QStringLiteral("_linux_amd64.deb"), &info, &msg));
    }

    // The update window's notes: alerts readable, the wide Downloads table replaced by the
    // one file this copy installs, headings one level down, code blocks untouched.
    void releaseNotes()
    {
        ReleaseInfo info;
        info.version = QStringLiteral("1.0.2");
        info.notes = QString::fromUtf8(kSampleReleaseNotes);
        info.assetName = QStringLiteral("usearch_1.0.2_windows_x86_64_setup.exe");
        info.assetSize = 25 * 1024 * 1024;
        const QString md = prepareReleaseNotes(info, true);
        qInfo().noquote() << "prepared notes:\n" << md;
        const QStringList lines = md.split(QLatin1Char('\n'));
        QVERIFY(!md.contains(QLatin1Char('\r')));
        QCOMPARE(lines.first(), QStringLiteral("## Highlights"));
        QVERIFY(lines.contains(QStringLiteral("### Mounted drives")));
        QVERIFY(lines.contains(QStringLiteral("### Notes for C#"))); // "C#" is not a closing "#"
        QVERIFY(md.contains(QStringLiteral("/media/<user>, /run/media/<user> and /mnt")));
        // The table and the "which one?" alert under it are gone; one line says what is installed.
        QVERIFY(!md.contains(QStringLiteral("|---|")));
        QVERIFY(!md.contains(QStringLiteral("Not sure which one")));
        QVERIFY(lines.contains(QStringLiteral("### Download")));
        QVERIFY(md.contains(QStringLiteral("**Install now** downloads `usearch_1.0.2_windows_x86_64_setup.exe` (")));
        QVERIFY(md.contains(formatSize(info.assetSize)));
        // The section ends at GitHub's Full Changelog line; later alerts are converted.
        QVERIFY(md.contains(QStringLiteral("**Full Changelog**: https://github.com/")));
        QVERIFY(lines.contains(QStringLiteral("> **Warning:**")));
        QVERIFY(!md.contains(QStringLiteral("[!WARNING]")));
        // Inside the code block nothing changes.
        const int fenceAt = int(lines.indexOf(QStringLiteral("```")));
        QVERIFY(fenceAt > 0);
        QCOMPARE(lines.mid(fenceAt, 5), QStringList({"```", "# not a heading", "> [!NOTE]", "## Downloads", "```"}));
        QVERIFY(lines.last().startsWith(QStringLiteral("> Back up")));

        // A copy that cannot install names its download for the release page instead.
        const QString dev = prepareReleaseNotes(info, false);
        QVERIFY(!dev.contains(QStringLiteral("**Install now**")));
        QVERIFY(dev.contains(QStringLiteral("cannot install updates itself")));
        info.assetName.clear();
        QVERIFY(prepareReleaseNotes(info, false).contains(QStringLiteral("The downloads are on the release page.")));
        // Notes without a Downloads section only lose the line ends and the heading level.
        info.notes = QStringLiteral("# Fixes\n\n- One\n");
        QCOMPARE(prepareReleaseNotes(info, true), QStringLiteral("## Fixes\n\n- One"));
    }

    void upToDateAndTampered()
    {
        QTemporaryDir tmp;
        Updater u;
        PackageKind pk;
        pk.kind = PackageKind::LinuxAppImage;
        pk.assetSuffix = QStringLiteral("_test.bin");
        u.setPackage(pk);
        QString msg;
        // The same version as this build: nothing to do.
        QVERIFY(!fetch(u, makeRelease(tmp.path() + QStringLiteral("/same"), currentVersion(),
                                      QStringLiteral("usearch_%1_test.bin").arg(currentVersion()), "x"),
                       &msg));
        QVERIFY2(msg.contains(QStringLiteral("up to date")), qPrintable(msg));
        // A newer one whose bytes do not match SHA256SUMS.txt: refused, nothing kept.
        QVERIFY(!fetch(u, makeRelease(tmp.path() + QStringLiteral("/bad"), QStringLiteral("99.0.0"),
                                      QStringLiteral("usearch_99.0.0_test.bin"), "payload", false),
                       &msg));
        QVERIFY2(msg.contains(QStringLiteral("does not match")), qPrintable(msg));
        QVERIFY(!u.isReady());
        // Good sum: downloaded and kept.
        QVERIFY2(fetch(u, makeRelease(tmp.path() + QStringLiteral("/good"), QStringLiteral("99.0.0"),
                                      QStringLiteral("usearch_99.0.0_test.bin"), "payload"),
                       &msg),
                 qPrintable(msg));
        QCOMPARE(readAll(u.downloadedFile()), QByteArray("payload"));
        // A development build never installs.
        PackageKind dev;
        u.setPackage(dev);
        QString err;
        QVERIFY(!u.launchInstall(0, false, &err));
    }

    // The real helper script: waits for the process, installs, leaves user files alone.
    void installHelper()
    {
        QTemporaryDir tmp;
        const QString rel = tmp.path() + QStringLiteral("/release");
        Updater u;
        PackageKind pk;
        QString checkPath;
        QByteArray newBytes = "NEW USEARCH BUILD";
#if defined(_WIN32)
        // Portable zip unzipped over the folder.
        const QString app = tmp.path() + QStringLiteral("/USearch Portable");
        write(app + QStringLiteral("/usearch.exe"), "old");
        write(app + QStringLiteral("/my-notes.ini"), "keep me");
        const QString src = tmp.path() + QStringLiteral("/newbuild");
        write(src + QStringLiteral("/usearch.exe"), newBytes);
        write(src + QStringLiteral("/platforms/qwindows.dll"), "plugin");
        const QString zip = tmp.path() + QStringLiteral("/new.zip");
        QProcess ps;
        ps.start(QStringLiteral("powershell.exe"),
                 {QStringLiteral("-NoProfile"), QStringLiteral("-Command"),
                  QStringLiteral("Compress-Archive -Path '%1\\*' -DestinationPath '%2' -Force")
                      .arg(QDir::toNativeSeparators(src), QDir::toNativeSeparators(zip))});
        QVERIFY(ps.waitForFinished(60000));
        pk.kind = PackageKind::WindowsPortable;
        pk.target = QDir::toNativeSeparators(app);
        pk.assetSuffix = QStringLiteral("_windows_x86_64_portable.zip");
        const QByteArray asset = readAll(zip);
        QVERIFY(!asset.isEmpty());
        checkPath = app + QStringLiteral("/usearch.exe");
#elif defined(__APPLE__)
        // .app bundle swapped.
        const QString app = tmp.path() + QStringLiteral("/Applications/USearch.app");
        write(app + QStringLiteral("/Contents/MacOS/usearch"), "old");
        const QString src = tmp.path() + QStringLiteral("/newbuild/USearch.app");
        write(src + QStringLiteral("/Contents/MacOS/usearch"), newBytes);
        const QString zip = tmp.path() + QStringLiteral("/new.zip");
        QProcess ditto;
        ditto.start(QStringLiteral("/usr/bin/ditto"), {QStringLiteral("-c"), QStringLiteral("-k"), QStringLiteral("--keepParent"), src, zip});
        QVERIFY(ditto.waitForFinished(60000) && ditto.exitCode() == 0);
        pk.kind = PackageKind::MacApp;
        pk.target = app;
        pk.assetSuffix = QStringLiteral("_macos_universal.app.zip");
        const QByteArray asset = readAll(zip);
        checkPath = app + QStringLiteral("/Contents/MacOS/usearch");
#else
        // AppImage file replaced.
        const QString app = tmp.path() + QStringLiteral("/Apps/USearch.AppImage");
        write(app, "old");
        pk.kind = PackageKind::LinuxAppImage;
        pk.target = app;
        pk.assetSuffix = assetSuffixFor(PackageKind::LinuxAppImage);
        const QByteArray asset = newBytes;
        checkPath = app;
#endif
        u.setPackage(pk);
        QString msg;
        QVERIFY2(fetch(u, makeRelease(rel, QStringLiteral("99.0.0"), QStringLiteral("usearch_99.0.0") + pk.assetSuffix, asset),
                       &msg),
                 qPrintable(msg));
        QProcess running;
        const qint64 pid = shortLivedProcess(running);
        QVERIFY(pid > 0);
        QString err, script;
        QVERIFY2(u.launchInstall(pid, false, &err, &script), qPrintable(err));
        QVERIFY(QFile::exists(script));
        QCOMPARE(readAll(checkPath), QByteArray("old")); // nothing changes while it runs
        running.waitForFinished(10000);
        QTRY_COMPARE_WITH_TIMEOUT(readAll(checkPath), newBytes, 60000);
        QTRY_VERIFY_WITH_TIMEOUT(readAll(u.logPath()).contains("USearch update done"), 20000);
#if defined(_WIN32)
        QCOMPARE(readAll(app + QStringLiteral("/my-notes.ini")), QByteArray("keep me"));
        QVERIFY(QFile::exists(app + QStringLiteral("/platforms/qwindows.dll")));
#elif defined(__APPLE__)
        QVERIFY(!QFile::exists(app + QStringLiteral(".old")));
#else
        QVERIFY(QFileInfo(app).isExecutable());
#endif
    }
};

QTEST_GUILESS_MAIN(TestUpdate)
#include "tst_update.moc"

// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Update checks and self-update.
//
// Source: a releases API that returns a JSON list (Forgejo/Gitea and GitHub
// both do: /api/v1/repos/<owner>/<repo>/releases, api.github.com/repos/<o>/<r>/releases).
// Only published releases are offered (no drafts, no pre-releases); the newest
// version wins. Each copy picks its own file from the release by name:
//   Windows installed  usearch_<v>_windows_x86_64_setup.exe     (setup runs silently into the same folder)
//   Windows portable   usearch_<v>_windows_x86_64_portable.zip  (unzipped over the folder)
//   Linux AppImage     usearch_<v>_linux_<x86_64|aarch64>.AppImage (the AppImage file is replaced)
//   Linux .deb         usearch_<v>_linux_<amd64|arm64>.deb      (pkexec apt-get install)
//   macOS              usearch_<v>_macos_<variant>.app.zip      (the .app bundle is replaced)
// Every download is checked against the release's SHA256SUMS.txt and refused
// when the sum is missing or differs. The install runs in a helper script that
// waits for USearch to exit (so the index is saved first), then installs and
// optionally starts USearch again.
//
// USEARCH_UPDATE_URL (environment) overrides the source; file:// works (tests).
#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QUrl>

#include <memory>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;
class QCryptographicHash;

namespace us {

struct PackageKind {
    enum Kind { Dev, WindowsSetup, WindowsPortable, LinuxAppImage, LinuxDeb, MacApp };
    Kind kind = Dev;
    QString target;      // what the update replaces: program folder, AppImage file or .app bundle
    QString assetSuffix; // e.g. "_windows_x86_64_portable.zip"
    bool canInstall() const { return kind != Dev; }
    QString describe() const;
};

// How this copy was installed (release packages only; anything else is Dev).
PackageKind detectPackage();
// The asset suffix for a kind on this machine's architecture.
QString assetSuffixFor(PackageKind::Kind kind);

struct ReleaseInfo {
    QString tag;      // e.g. v1.0.1
    QString version;  // e.g. 1.0.1
    QString title;
    QString notes;    // markdown
    QDateTime published; // when the release was published (UTC), invalid if not given
    QUrl page;
    QString assetName;
    QUrl assetUrl;
    qint64 assetSize = 0;
    QUrl sumsUrl;     // SHA256SUMS.txt
    bool isValid() const { return !version.isEmpty() && assetUrl.isValid() && sumsUrl.isValid(); }
};

struct UpdateSettings {
    bool checkDaily = true;   // check once a day and tell
    bool autoInstall = false; // download in the background, install when USearch closes
    QString source;           // empty = the built-in source
    static UpdateSettings load();
    void save() const;
};

QString currentVersion();
QString defaultUpdateSource();
// Compares dotted versions ("v1.10.0" > "1.9.9"): <0, 0, >0.
int compareVersions(const QString &a, const QString &b);
// "v1.2.3" / "USearch 1.2.3" -> "1.2.3"
QString versionPart(const QString &text);
// "<hash>  <name>" / "<hash> *<name>" lines -> the hash for name ("" if absent).
QString expectedSha256(const QByteArray &sums, const QString &assetName);
// Picks the newest published release from a list (or single) release JSON and
// this copy's asset. False with a message when nothing usable is there.
bool pickRelease(const QByteArray &json, const QString &assetSuffix, ReleaseInfo *info, QString *message);
// The release notes as the update window shows them (markdown):
//  - headings go down one level, so "# Highlights" is not bigger than the window's own title
//  - GitHub alerts ("> [!NOTE]") become quotes starting with a bold "Note:"
//  - the "## Downloads" section (a table of every package, too wide for the window) becomes
//    one line naming the file this copy installs (canInstall) or would need, and its size
//  - fenced code blocks are left as they are
// Render the result with QTextDocument::MarkdownNoHTML: release notes are plain text, and
// as HTML, "/media/<user>" would open a tag that swallows the rest of the notes.
QString prepareReleaseNotes(const ReleaseInfo &info, bool canInstall);

class Updater : public QObject {
    Q_OBJECT
public:
    explicit Updater(QObject *parent = nullptr);
    ~Updater() override;

    PackageKind package() const { return m_package; }
    void setPackage(const PackageKind &p) { m_package = p; } // tests
    QString source() const;
    bool checkDue() const; // last check over 20 hours ago
    QString skippedVersion() const;
    void setSkippedVersion(const QString &v);

    bool isBusy() const { return m_reply != nullptr; }
    bool isDownloading() const { return m_downloading; } // busy with download(), not check()
    bool isReady() const { return m_ready; }
    ReleaseInfo readyRelease() const { return m_info; }
    QString downloadedFile() const { return m_assetPath; }
    QString logPath() const;

    void check(bool userAsked);
    void download(const ReleaseInfo &info);
    void cancel();
    // Writes and starts the helper that waits for processId to exit, installs,
    // and starts USearch again if relaunch. The caller then quits.
    bool launchInstall(qint64 processId, bool relaunch, QString *error, QString *scriptPath = nullptr);

signals:
    void checkFinished(bool ok, bool updateAvailable, const us::ReleaseInfo &info, const QString &message);
    void downloadProgress(qint64 received, qint64 total);
    void downloadFinished(bool ok, const QString &message);

private:
    QNetworkReply *get(const QUrl &url);
    void fetchAsset(const QString &expectedSha);
    void finishDownload(bool ok, const QString &message);
    QString workDir(const QString &version) const;

    PackageKind m_package;
    QNetworkAccessManager *m_net = nullptr;
    QNetworkReply *m_reply = nullptr;
    std::unique_ptr<QFile> m_file;
    std::unique_ptr<QCryptographicHash> m_hash;
    ReleaseInfo m_info;
    QString m_assetPath;
    bool m_ready = false;
    bool m_downloading = false;
};

} // namespace us

Q_DECLARE_METATYPE(us::ReleaseInfo)

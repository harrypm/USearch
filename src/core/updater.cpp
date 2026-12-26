// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "updater.h"

#include "query.h" // formatSize

#include <algorithm>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>

#ifndef USEARCH_UPDATE_URL
#define USEARCH_UPDATE_URL ""
#endif
#ifndef USEARCH_MACOS_VARIANT
#define USEARCH_MACOS_VARIANT "universal"
#endif

namespace us {

QString currentVersion()
{
    return QStringLiteral(USEARCH_VERSION);
}

QString defaultUpdateSource()
{
    return QStringLiteral(USEARCH_UPDATE_URL);
}

QString PackageKind::describe() const
{
    switch (kind) {
    case WindowsSetup:
        return QObject::tr("Windows, installed");
    case WindowsPortable:
        return QObject::tr("Windows, portable");
    case LinuxAppImage:
        return QObject::tr("AppImage");
    case LinuxDeb:
        return QObject::tr(".deb package");
    case MacApp:
        return QObject::tr("macOS app (%1)").arg(QStringLiteral(USEARCH_MACOS_VARIANT));
    case Dev:
        break;
    }
    return QObject::tr("development build (updates are checked, not installed)");
}

QString assetSuffixFor(PackageKind::Kind kind)
{
    const QString cpu = QSysInfo::buildCpuArchitecture(); // x86_64, arm64
    switch (kind) {
    case PackageKind::WindowsSetup:
        return QStringLiteral("_windows_x86_64_setup.exe");
    case PackageKind::WindowsPortable:
        return QStringLiteral("_windows_x86_64_portable.zip");
    case PackageKind::LinuxAppImage:
        return QStringLiteral("_linux_%1.AppImage").arg(cpu == QLatin1String("arm64") ? QStringLiteral("aarch64") : cpu);
    case PackageKind::LinuxDeb:
        return QStringLiteral("_linux_%1.deb").arg(cpu == QLatin1String("arm64") ? QStringLiteral("arm64") : QStringLiteral("amd64"));
    case PackageKind::MacApp:
        return QStringLiteral("_macos_%1.app.zip").arg(QStringLiteral(USEARCH_MACOS_VARIANT));
    case PackageKind::Dev:
        break;
    }
    // A development build looks for the matching download all the same, so a check can say what is out.
#if defined(_WIN32)
    return QStringLiteral("_windows_x86_64_portable.zip");
#elif defined(__APPLE__)
    return QStringLiteral("_macos_universal.app.zip");
#else
    return assetSuffixFor(PackageKind::LinuxAppImage);
#endif
}

PackageKind detectPackage()
{
    PackageKind p;
    const QString exeDir = QCoreApplication::applicationDirPath();
#ifdef USEARCH_RELEASE_PACKAGE
#if defined(_WIN32)
    p.kind = QFile::exists(exeDir + QStringLiteral("/installed-by-setup")) ? PackageKind::WindowsSetup
                                                                          : PackageKind::WindowsPortable;
    p.target = QDir::toNativeSeparators(exeDir);
#elif defined(__APPLE__)
    QDir d(exeDir); // .../USearch.app/Contents/MacOS
    d.cdUp();
    d.cdUp();
    if (d.path().endsWith(QLatin1String(".app"))) {
        p.kind = PackageKind::MacApp;
        p.target = d.absolutePath();
    }
#else
    const QString appImage = qEnvironmentVariable("APPIMAGE");
    if (!appImage.isEmpty()) {
        p.kind = PackageKind::LinuxAppImage;
        p.target = appImage;
    } else if (exeDir.startsWith(QLatin1String("/usr/")) || exeDir.startsWith(QLatin1String("/opt/usearch/"))) {
        // The release .deb installs a self-contained tree in /opt/usearch.
        p.kind = PackageKind::LinuxDeb;
        p.target = exeDir + QStringLiteral("/usearch");
    }
#endif
#else
    p.target = exeDir;
#endif
    p.assetSuffix = assetSuffixFor(p.kind);
    return p;
}

UpdateSettings UpdateSettings::load()
{
    QSettings s;
    UpdateSettings u;
    u.checkDaily = s.value(QStringLiteral("updates/checkDaily"), true).toBool();
    u.autoInstall = s.value(QStringLiteral("updates/autoInstall"), false).toBool();
    u.source = s.value(QStringLiteral("updates/source")).toString().trimmed();
    return u;
}

void UpdateSettings::save() const
{
    QSettings s;
    s.setValue(QStringLiteral("updates/checkDaily"), checkDaily);
    s.setValue(QStringLiteral("updates/autoInstall"), autoInstall);
    s.setValue(QStringLiteral("updates/source"), source.trimmed());
}

QString versionPart(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("(\\d+(?:\\.\\d+)*)"));
    const auto m = re.match(text);
    return m.hasMatch() ? m.captured(1) : QString();
}

int compareVersions(const QString &a, const QString &b)
{
    const QStringList x = versionPart(a).split(QLatin1Char('.'), Qt::SkipEmptyParts);
    const QStringList y = versionPart(b).split(QLatin1Char('.'), Qt::SkipEmptyParts);
    for (qsizetype i = 0; i < std::max(x.size(), y.size()); ++i) {
        const qlonglong p = i < x.size() ? x[i].toLongLong() : 0;
        const qlonglong q = i < y.size() ? y[i].toLongLong() : 0;
        if (p != q)
            return p < q ? -1 : 1;
    }
    return 0;
}

QString expectedSha256(const QByteArray &sums, const QString &assetName)
{
    for (const QByteArray &raw : sums.split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        const qsizetype sp = line.indexOf(QLatin1Char(' '));
        if (sp != 64)
            continue;
        QString name = line.mid(sp).trimmed();
        if (name.startsWith(QLatin1Char('*')))
            name.remove(0, 1);
        if (name == assetName)
            return line.left(64).toLower();
    }
    return QString();
}

bool pickRelease(const QByteArray &json, const QString &assetSuffix, ReleaseInfo *info, QString *message)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (doc.isNull()) {
        *message = QObject::tr("The update source did not return release data (%1).").arg(err.errorString());
        return false;
    }
    QJsonArray list;
    if (doc.isArray())
        list = doc.array();
    else
        list.append(doc.object());
    QJsonObject best;
    QString bestVersion;
    for (const QJsonValue &v : list) {
        const QJsonObject r = v.toObject();
        if (r.value(QStringLiteral("draft")).toBool() || r.value(QStringLiteral("prerelease")).toBool())
            continue;
        const QString ver = versionPart(r.value(QStringLiteral("tag_name")).toString());
        if (ver.isEmpty())
            continue;
        if (bestVersion.isEmpty() || compareVersions(ver, bestVersion) > 0) {
            best = r;
            bestVersion = ver;
        }
    }
    if (bestVersion.isEmpty()) {
        *message = QObject::tr("No published release was found.");
        return false;
    }
    ReleaseInfo r;
    r.tag = best.value(QStringLiteral("tag_name")).toString();
    r.version = bestVersion;
    r.title = best.value(QStringLiteral("name")).toString();
    r.notes = best.value(QStringLiteral("body")).toString();
    r.published = QDateTime::fromString(best.value(QStringLiteral("published_at")).toString(), Qt::ISODate);
    r.page = QUrl(best.value(QStringLiteral("html_url")).toString());
    for (const QJsonValue &a : best.value(QStringLiteral("assets")).toArray()) {
        const QJsonObject o = a.toObject();
        const QString name = o.value(QStringLiteral("name")).toString();
        const QUrl url(o.value(QStringLiteral("browser_download_url")).toString());
        if (name == QLatin1String("SHA256SUMS.txt")) {
            r.sumsUrl = url;
        } else if (name.startsWith(QLatin1String("usearch_")) && name.endsWith(assetSuffix)) {
            r.assetName = name;
            r.assetUrl = url;
            r.assetSize = o.value(QStringLiteral("size")).toInteger();
        }
    }
    *info = r;
    if (!r.assetUrl.isValid() || r.assetName.isEmpty()) {
        *message = QObject::tr("USearch %1 has no download for this copy (*%2).").arg(r.version, assetSuffix);
        return false;
    }
    if (!r.sumsUrl.isValid()) {
        *message = QObject::tr("USearch %1 has no SHA256SUMS.txt, so its download cannot be checked.").arg(r.version);
        return false;
    }
    return true;
}

QString prepareReleaseNotes(const ReleaseInfo &info, bool canInstall)
{
    // ATX headings; a closing "#" run counts only after a space ("## C#" keeps its "#").
    static const QRegularExpression heading(QStringLiteral("^(#{1,6})\\s+(.*?)(?:\\s+#+)?\\s*$"));
    static const QRegularExpression alert(
        QStringLiteral("^(\\s*>\\s*)\\[!(NOTE|TIP|IMPORTANT|WARNING|CAUTION)\\]\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fence(QStringLiteral("^\\s{0,3}(`{3,}|~{3,})"));

    QString download;
    const QString size = info.assetSize > 0 ? QStringLiteral(" (%1)").arg(formatSize(info.assetSize)) : QString();
    if (!info.assetName.isEmpty() && canInstall)
        download = QObject::tr("**Install now** downloads `%1`%2, checks it against SHA256SUMS.txt, "
                               "installs it and starts the new version.")
                       .arg(info.assetName, size);
    else if (!info.assetName.isEmpty())
        download = QObject::tr("This copy cannot install updates itself. Its download is `%1`%2, "
                               "on the release page.")
                       .arg(info.assetName, size);
    else
        download = QObject::tr("The downloads are on the release page.");

    QString text = info.notes;
    text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList out;
    QString fenceMark; // inside a fenced code block: its opening fence
    int skipLevel = 0; // inside the Downloads section: its heading level
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (!fenceMark.isEmpty()) {
            if (line.trimmed().startsWith(fenceMark))
                fenceMark.clear();
            if (!skipLevel)
                out << line;
            continue;
        }
        const QRegularExpressionMatch f = fence.match(line);
        if (f.hasMatch()) {
            fenceMark = f.captured(1);
            if (!skipLevel)
                out << line;
            continue;
        }
        const QRegularExpressionMatch h = heading.match(line);
        if (skipLevel) {
            // The section ends at the next heading of the same or a higher level, or at
            // GitHub's "**Full Changelog**" line.
            if (!(h.hasMatch() && h.captured(1).size() <= skipLevel)
                && !line.startsWith(QLatin1String("**Full Changelog**")))
                continue;
            skipLevel = 0;
        }
        if (h.hasMatch()) {
            const int level = int(h.captured(1).size());
            const QString hashes(std::min(level + 1, 6), QLatin1Char('#'));
            const QString title = h.captured(2);
            if (title.compare(QLatin1String("Downloads"), Qt::CaseInsensitive) == 0
                || title.compare(QLatin1String("Download"), Qt::CaseInsensitive) == 0) {
                skipLevel = level;
                out << hashes + QStringLiteral(" Download") << QString() << download << QString();
                continue;
            }
            out << hashes + QLatin1Char(' ') + title;
            continue;
        }
        const QRegularExpressionMatch a = alert.match(line);
        if (a.hasMatch()) {
            const QString kind = a.captured(2).toLower();
            const QString label = kind.left(1).toUpper() + kind.mid(1);
            out << a.captured(1) + QStringLiteral("**%1:**").arg(label);
            continue;
        }
        out << line;
    }
    while (!out.isEmpty() && out.first().trimmed().isEmpty())
        out.removeFirst();
    while (!out.isEmpty() && out.last().trimmed().isEmpty())
        out.removeLast();
    return out.join(QLatin1Char('\n'));
}

Updater::Updater(QObject *parent)
    : QObject(parent)
    , m_package(detectPackage())
    , m_net(new QNetworkAccessManager(this))
{
    qRegisterMetaType<us::ReleaseInfo>("us::ReleaseInfo");
}

Updater::~Updater()
{
    cancel();
}

QString Updater::source() const
{
    const QString env = qEnvironmentVariable("USEARCH_UPDATE_URL");
    if (!env.isEmpty())
        return env;
    const QString s = UpdateSettings::load().source;
    return s.isEmpty() ? defaultUpdateSource() : s;
}

bool Updater::checkDue() const
{
    const QDateTime last = QSettings().value(QStringLiteral("updates/lastCheck")).toDateTime();
    return !last.isValid() || last.secsTo(QDateTime::currentDateTimeUtc()) > 20 * 3600;
}

QString Updater::skippedVersion() const
{
    return QSettings().value(QStringLiteral("updates/skipped")).toString();
}

void Updater::setSkippedVersion(const QString &v)
{
    QSettings().setValue(QStringLiteral("updates/skipped"), v);
}

QString Updater::workDir(const QString &version) const
{
    const QString d = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/updates/")
        + version;
    QDir().mkpath(d);
    return d;
}

QString Updater::logPath() const
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/updates/install.log");
}

QNetworkReply *Updater::get(const QUrl &url)
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("USearch/%1").arg(currentVersion()));
    req.setRawHeader("Accept", "application/json, application/octet-stream, */*");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(60000);
    return m_net->get(req);
}

void Updater::check(bool userAsked)
{
    if (m_reply)
        return;
    const QString src = source();
    if (src.isEmpty()) {
        emit checkFinished(false, false, {}, tr("No update source is set (Settings → Updates)."));
        return;
    }
    m_reply = get(QUrl::fromUserInput(src));
    connect(m_reply, &QNetworkReply::finished, this, [this, userAsked] {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->deleteLater();
        QSettings().setValue(QStringLiteral("updates/lastCheck"), QDateTime::currentDateTimeUtc());
        if (r->error() != QNetworkReply::NoError) {
            emit checkFinished(false, false, {}, tr("Could not reach the update source: %1").arg(r->errorString()));
            return;
        }
        ReleaseInfo info;
        QString msg;
        const bool ok = pickRelease(r->readAll(), m_package.assetSuffix, &info, &msg);
        const bool newer = !info.version.isEmpty() && compareVersions(info.version, currentVersion()) > 0;
        if (!newer) {
            emit checkFinished(true, false, info, tr("USearch %1 is up to date.").arg(currentVersion()));
            return;
        }
        if (!ok) {
            emit checkFinished(false, false, info, msg);
            return;
        }
        if (!userAsked && info.version == skippedVersion()) {
            emit checkFinished(true, false, info, tr("USearch %1 was skipped.").arg(info.version));
            return;
        }
        emit checkFinished(true, true, info, tr("USearch %1 is available (this is %2).").arg(info.version, currentVersion()));
    });
}

void Updater::download(const ReleaseInfo &info)
{
    if (m_reply || !info.isValid())
        return;
    m_info = info;
    m_ready = false;
    m_downloading = true;
    m_reply = get(info.sumsUrl);
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->deleteLater();
        if (r->error() != QNetworkReply::NoError) {
            finishDownload(false, tr("Could not get SHA256SUMS.txt: %1").arg(r->errorString()));
            return;
        }
        const QString sha = expectedSha256(r->readAll(), m_info.assetName);
        if (sha.isEmpty()) {
            finishDownload(false, tr("SHA256SUMS.txt has no sum for %1: not downloading it.").arg(m_info.assetName));
            return;
        }
        fetchAsset(sha);
    });
}

void Updater::fetchAsset(const QString &expectedSha)
{
    m_assetPath = workDir(m_info.version) + QLatin1Char('/') + m_info.assetName;
    m_file = std::make_unique<QFile>(m_assetPath + QStringLiteral(".part"));
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        finishDownload(false, tr("Cannot write %1").arg(m_file->fileName()));
        return;
    }
    m_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    m_reply = get(m_info.assetUrl);
    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        const QByteArray chunk = m_reply->readAll();
        m_hash->addData(chunk);
        m_file->write(chunk);
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, &Updater::downloadProgress);
    connect(m_reply, &QNetworkReply::finished, this, [this, expectedSha] {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->deleteLater();
        const QByteArray rest = r->readAll();
        m_hash->addData(rest);
        m_file->write(rest);
        m_file->close();
        if (r->error() != QNetworkReply::NoError) {
            m_file->remove();
            finishDownload(false, tr("Download failed: %1").arg(r->errorString()));
            return;
        }
        const QString got = QString::fromLatin1(m_hash->result().toHex());
        if (got != expectedSha) {
            m_file->remove();
            finishDownload(false, tr("%1 does not match SHA256SUMS.txt: refused.").arg(m_info.assetName));
            return;
        }
        QFile::remove(m_assetPath);
        if (!m_file->rename(m_assetPath)) {
            finishDownload(false, tr("Cannot rename the download to %1").arg(m_assetPath));
            return;
        }
        m_ready = true;
        finishDownload(true, tr("USearch %1 is downloaded and checked.").arg(m_info.version));
    });
}

void Updater::finishDownload(bool ok, const QString &message)
{
    m_file.reset();
    m_hash.reset();
    m_downloading = false;
    emit downloadFinished(ok, message);
}

void Updater::cancel()
{
    if (m_reply) {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->disconnect(this);
        r->abort();
        r->deleteLater();
    }
    m_downloading = false;
    if (m_file) {
        m_file->close();
        m_file->remove();
        m_file.reset();
    }
}

namespace {

#if defined(_WIN32)
QString psQuote(const QString &s)
{
    QString q = s;
    q.replace(QLatin1Char('\''), QStringLiteral("''"));
    return QLatin1Char('\'') + q + QLatin1Char('\'');
}
#endif

[[maybe_unused]] QString shQuote(const QString &s)
{
    QString q = s;
    q.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + q + QLatin1Char('\'');
}

} // namespace

bool Updater::launchInstall(qint64 processId, bool relaunch, QString *error, QString *scriptPath)
{
    if (!m_ready || !m_package.canInstall()) {
        if (error)
            *error = m_package.canInstall() ? tr("No checked download is ready.")
                                            : tr("This is a development build: install the release package instead.");
        return false;
    }
    const QString dir = workDir(m_info.version);
    const QString log = logPath();
    const QString asset = QDir::toNativeSeparators(m_assetPath);
    const QString target = m_package.target;
    QString script;
    QString program;
    QStringList args;
#if defined(_WIN32)
    const QString ps1 = dir + QStringLiteral("/install-update.ps1");
    QString body = QStringLiteral(
        "$ErrorActionPreference = 'Stop'\r\n"
        "Start-Transcript -Path %1 -Append | Out-Null\r\n"
        "try {\r\n"
        "  Write-Output \"USearch update to %2, waiting for process %3\"\r\n"
        "  try { Wait-Process -Id %3 -Timeout 300 -ErrorAction SilentlyContinue } catch {}\r\n")
                       .arg(psQuote(log), m_info.version)
                       .arg(processId);
    if (m_package.kind == PackageKind::WindowsSetup) {
        body += QStringLiteral(
                    "  $p = Start-Process -FilePath %1 -ArgumentList '/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',"
                    "'/CLOSEAPPLICATIONS',('/DIR=\"' + %2 + '\"') -Wait -PassThru\r\n"
                    "  if ($p.ExitCode -ne 0) { throw \"setup exit code $($p.ExitCode)\" }\r\n")
                    .arg(psQuote(asset), psQuote(target));
    } else {
        body += QStringLiteral(
                    "  $stage = %1\r\n"
                    "  if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }\r\n"
                    "  Expand-Archive -LiteralPath %2 -DestinationPath $stage -Force\r\n"
                    "  Copy-Item -Path (Join-Path $stage '*') -Destination %3 -Recurse -Force\r\n"
                    "  Remove-Item -LiteralPath $stage -Recurse -Force\r\n")
                    .arg(psQuote(QDir::toNativeSeparators(dir + QStringLiteral("/stage"))), psQuote(asset),
                         psQuote(target));
    }
    if (relaunch)
        body += QStringLiteral("  Start-Process -FilePath (Join-Path %1 'usearch.exe')\r\n").arg(psQuote(target));
    body += QStringLiteral("  Write-Output 'USearch update done'\r\n"
                           "} catch { Write-Output \"USearch update FAILED: $_\"; exit 1 }\r\n"
                           "finally { Stop-Transcript | Out-Null }\r\n");
    script = ps1;
    QFile f(ps1);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(body.toUtf8()) < 0) {
        if (error)
            *error = tr("Cannot write %1").arg(ps1);
        return false;
    }
    f.close();
    program = QStringLiteral("powershell.exe");
    args = {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-ExecutionPolicy"),
            QStringLiteral("Bypass"), QStringLiteral("-WindowStyle"), QStringLiteral("Hidden"), QStringLiteral("-File"),
            QDir::toNativeSeparators(ps1)};
#else
    const QString sh = dir + QStringLiteral("/install-update.sh");
    QString body = QStringLiteral(
        "#!/bin/sh\n"
        "exec >>%1 2>&1\n"
        "echo \"$(date): USearch update to %2, waiting for process %3\"\n"
        "n=0; while kill -0 %3 2>/dev/null && [ $n -lt 1500 ]; do sleep 0.2; n=$((n+1)); done\n"
        "set -e\n")
                       .arg(shQuote(log), m_info.version)
                       .arg(processId);
    switch (m_package.kind) {
    case PackageKind::LinuxAppImage:
        body += QStringLiteral("cp %1 %2.new\nchmod 755 %2.new\nmv -f %2.new %2\n").arg(shQuote(asset), shQuote(target));
        if (relaunch)
            body += QStringLiteral("(setsid %1 >/dev/null 2>&1 &)\n").arg(shQuote(target));
        break;
    case PackageKind::LinuxDeb:
        body += QStringLiteral("pkexec apt-get install -y %1 || pkexec dpkg -i %1\n").arg(shQuote(asset));
        if (relaunch)
            body += QStringLiteral("(setsid /usr/bin/usearch >/dev/null 2>&1 &)\n");
        break;
    case PackageKind::MacApp:
        body += QStringLiteral("stage=%1\nrm -rf \"$stage\"\nmkdir -p \"$stage\"\nditto -x -k %2 \"$stage\"\n"
                               "test -d \"$stage/USearch.app\"\nrm -rf %3.old\nmv %3 %3.old\n"
                               "mv \"$stage/USearch.app\" %3\nrm -rf %3.old \"$stage\"\n"
                               "xattr -dr com.apple.quarantine %3 2>/dev/null || true\n")
                    .arg(shQuote(dir + QStringLiteral("/stage")), shQuote(asset), shQuote(target));
        if (relaunch)
            body += QStringLiteral("open %1\n").arg(shQuote(target));
        break;
    default:
        break;
    }
    body += QStringLiteral("echo \"$(date): USearch update done\"\n");
    script = sh;
    QFile f(sh);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(body.toUtf8()) < 0) {
        if (error)
            *error = tr("Cannot write %1").arg(sh);
        return false;
    }
    f.close();
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    program = QStringLiteral("/bin/sh");
    args = {sh};
#endif
    if (scriptPath)
        *scriptPath = script;
    if (!QProcess::startDetached(program, args)) {
        if (error)
            *error = tr("Cannot start the update helper.");
        return false;
    }
    return true;
}

} // namespace us

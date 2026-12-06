// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "config.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>

#ifdef _WIN32
#include <windows.h>
#endif

namespace us {

std::string normalizePath(const QString &path)
{
    QString p = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef _WIN32
    if (p.size() == 2 && p.at(1) == QLatin1Char(':'))
        p += QLatin1Char('/');
#endif
    if (p.size() > 1 && p.endsWith(QLatin1Char('/'))) {
#ifdef _WIN32
        if (!(p.size() == 3 && p.at(1) == QLatin1Char(':')))
#endif
            p.chop(1);
    }
    p = QDir::toNativeSeparators(p);
    const QByteArray b = p.toUtf8();
    return std::string(b.constData(), size_t(b.size()));
}

IndexConfig IndexConfig::defaults()
{
    IndexConfig c;
#ifdef _WIN32
    // Like Everything: every local fixed drive.
    for (const QStorageInfo &v : QStorageInfo::mountedVolumes()) {
        if (!v.isValid() || !v.isReady())
            continue;
        const QString root = v.rootPath();
        if (root.size() <= 3 && root.at(1) == QLatin1Char(':')) {
            // Local fixed drives only. Mapped network drives are per logon session: an
            // elevated process does not see them, so including them would make the
            // admin and non-admin drive lists (and saved index) disagree.
            const std::wstring w = root.left(2).toStdWString() + L"\\";
            if (GetDriveTypeW(w.c_str()) != DRIVE_FIXED)
                continue;
            const QByteArray fs = v.fileSystemType().toUpper();
            if (fs == "NTFS" || fs == "REFS" || fs == "EXFAT" || fs == "FAT32")
                c.roots << root;
        }
    }
    if (c.roots.isEmpty())
        c.roots << QStringLiteral("C:/");
#else
    c.roots << QDir::homePath();
    c.excludePaths << QStringLiteral("/proc") << QStringLiteral("/sys") << QStringLiteral("/dev")
                   << QStringLiteral("/run");
#endif
    return c;
}

IndexConfig IndexConfig::load()
{
    QSettings s;
    if (!s.contains(QStringLiteral("index/roots")))
        return defaults();
    IndexConfig c;
    c.roots = s.value(QStringLiteral("index/roots")).toStringList();
    c.excludePaths = s.value(QStringLiteral("index/excludePaths")).toStringList();
    c.excludeNames = s.value(QStringLiteral("index/excludeNames")).toStringList();
    c.excludeHidden = s.value(QStringLiteral("index/excludeHidden"), false).toBool();
    c.useNtfsMft = s.value(QStringLiteral("index/useNtfsMft"), true).toBool();
    c.watch = s.value(QStringLiteral("index/watch"), true).toBool();
    c.rescanMinutes = s.value(QStringLiteral("index/rescanMinutes"), 0).toInt();
    return c;
}

void IndexConfig::save() const
{
    QSettings s;
    s.setValue(QStringLiteral("index/roots"), roots);
    s.setValue(QStringLiteral("index/excludePaths"), excludePaths);
    s.setValue(QStringLiteral("index/excludeNames"), excludeNames);
    s.setValue(QStringLiteral("index/excludeHidden"), excludeHidden);
    s.setValue(QStringLiteral("index/useNtfsMft"), useNtfsMft);
    s.setValue(QStringLiteral("index/watch"), watch);
    s.setValue(QStringLiteral("index/rescanMinutes"), rescanMinutes);
}

QByteArray IndexConfig::fingerprint() const
{
    QCryptographicHash h(QCryptographicHash::Sha1);
    for (const std::string &r : nativeRoots())
        h.addData(QByteArray::fromStdString(r) + '\n');
    h.addData("|" + excludePaths.join(QLatin1Char('\n')).toUtf8());
    h.addData("|" + excludeNames.join(QLatin1Char('\n')).toUtf8());
    h.addData(excludeHidden ? "|h1" : "|h0");
    return h.result();
}

std::vector<std::string> IndexConfig::nativeRoots() const
{
    std::vector<std::string> out;
    for (const QString &r : roots) {
        if (r.trimmed().isEmpty())
            continue;
        const std::string n = normalizePath(r);
        bool dup = false;
        for (const std::string &o : out)
            dup = dup || o == n;
        if (!dup)
            out.push_back(n);
    }
    return out;
}

PrivacyConfig PrivacyConfig::load()
{
    QSettings s;
    PrivacyConfig p;
    p.forgetOnRestart = s.value(QStringLiteral("privacy/forgetOnRestart"), false).toBool();
    p.encrypt = s.value(QStringLiteral("privacy/encrypt"), false).toBool();
    p.keyFile = s.value(QStringLiteral("privacy/keyFile")).toString();
    p.kdfStrength = qBound(0, s.value(QStringLiteral("privacy/kdfStrength"), 1).toInt(), 2);
    p.cipher = qBound(0, s.value(QStringLiteral("privacy/cipher"), 0).toInt(), 1);
    return p;
}

void PrivacyConfig::save() const
{
    QSettings s;
    s.setValue(QStringLiteral("privacy/forgetOnRestart"), forgetOnRestart);
    s.setValue(QStringLiteral("privacy/encrypt"), encrypt);
    s.setValue(QStringLiteral("privacy/keyFile"), keyFile);
    s.setValue(QStringLiteral("privacy/kdfStrength"), kdfStrength);
    s.setValue(QStringLiteral("privacy/cipher"), cipher);
}

QList<int> memoryLimitChoicesMiB()
{
    return {256, 1024, 2048, 4096, 8192, 16384};
}

int loadMemoryLimitMiB()
{
    const int v = QSettings().value(QStringLiteral("memory/limitMiB"), kDefaultMemoryLimitMiB).toInt();
    return memoryLimitChoicesMiB().contains(v) ? v : kDefaultMemoryLimitMiB;
}

void saveMemoryLimitMiB(int mib)
{
    QSettings().setValue(QStringLiteral("memory/limitMiB"), mib);
}

QStringList loadSearchLocations()
{
    return QSettings().value(QStringLiteral("search/locations")).toStringList();
}

void saveSearchLocations(const QStringList &roots)
{
    QSettings s;
    if (roots.isEmpty())
        s.remove(QStringLiteral("search/locations"));
    else
        s.setValue(QStringLiteral("search/locations"), roots);
}

QStringList loadPins()
{
    return QSettings().value(QStringLiteral("pins/paths")).toStringList();
}

void savePins(const QStringList &paths)
{
    QSettings().setValue(QStringLiteral("pins/paths"), paths);
}

QString defaultDatabasePath()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/index.usdb");
}

} // namespace us

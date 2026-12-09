// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "config.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#endif
#if defined(__linux__)
#include <sys/stat.h>
#include <sys/sysmacros.h>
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

bool isInsidePath(const std::string &child, const std::string &parent)
{
#if defined(_WIN32) || defined(__APPLE__)
    auto fold = [](const std::string &x) { return QString::fromStdString(x).toCaseFolded().toStdString(); };
    const std::string c = fold(child), p = fold(parent);
#else
    const std::string &c = child, &p = parent;
#endif
    if (p.empty() || c.size() <= p.size() || c.compare(0, p.size(), p) != 0)
        return false;
    const char sep = QDir::separator().toLatin1();
    // "/" or "C:\" already end in a separator; otherwise the next character must be one.
    return p.back() == sep || p.back() == '/' || c[p.size()] == sep;
}

#if defined(__linux__)
// ntfs-3g and exfat-fuse mounts say "fuseblk": the file system udev found on the device
// (ntfs, exfat) says more.
static QString fuseblkType(const QByteArray &device)
{
    struct stat st {};
    if (device.isEmpty() || stat(device.constData(), &st) != 0 || !S_ISBLK(st.st_mode))
        return QString();
    QFile f(QStringLiteral("/run/udev/data/b%1:%2").arg(major(st.st_rdev)).arg(minor(st.st_rdev)));
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    while (!f.atEnd()) {
        const QByteArray line = f.readLine().trimmed();
        if (line.startsWith("E:ID_FS_TYPE="))
            return QString::fromUtf8(line.mid(13));
    }
    return QString();
}
#endif

std::vector<std::string> mountPoints()
{
    std::vector<std::string> out;
#if defined(__linux__)
    // The fifth field of each line; spaces and the like are written as \040 escapes.
    FILE *f = std::fopen("/proc/self/mountinfo", "re");
    if (f) {
        char *line = nullptr;
        size_t cap = 0;
        while (getline(&line, &cap, f) > 0) {
            const char *p = line;
            for (int field = 0; field < 4 && p; ++field) {
                p = std::strchr(p, ' ');
                if (p)
                    ++p;
            }
            if (!p)
                continue;
            std::string m;
            for (; *p && *p != ' ' && *p != '\n'; ++p) {
                if (p[0] == '\\' && p[1] >= '0' && p[1] <= '3' && p[2] >= '0' && p[2] <= '7' && p[3] >= '0'
                    && p[3] <= '7') {
                    m += char((p[1] - '0') * 64 + (p[2] - '0') * 8 + (p[3] - '0'));
                    p += 3;
                } else {
                    m += *p;
                }
            }
            out.push_back(m);
        }
        std::free(line);
        std::fclose(f);
        return out;
    }
#endif
    for (const QStorageInfo &v : QStorageInfo::mountedVolumes())
        out.push_back(normalizePath(v.rootPath()));
    return out;
}

std::vector<MountedDrive> mountedDrives()
{
    // Real file systems only. Linux names first, then macOS and Windows ones.
    static const QStringList kTypes = {
        QStringLiteral("ext2"), QStringLiteral("ext3"), QStringLiteral("ext4"), QStringLiteral("xfs"),
        QStringLiteral("btrfs"), QStringLiteral("zfs"), QStringLiteral("f2fs"), QStringLiteral("bcachefs"),
        QStringLiteral("jfs"), QStringLiteral("reiserfs"), QStringLiteral("nilfs2"), QStringLiteral("ntfs"),
        QStringLiteral("ntfs3"), QStringLiteral("fuseblk"), QStringLiteral("exfat"), QStringLiteral("vfat"),
        QStringLiteral("msdos"), QStringLiteral("fat32"), QStringLiteral("hfs"), QStringLiteral("hfsplus"),
        QStringLiteral("apfs"), QStringLiteral("udf"), QStringLiteral("iso9660"), QStringLiteral("nfs"),
        QStringLiteral("nfs4"), QStringLiteral("cifs"), QStringLiteral("smb3"), QStringLiteral("smbfs"),
        QStringLiteral("9p"), QStringLiteral("drvfs"), QStringLiteral("virtiofs"), QStringLiteral("fuse.sshfs"),
        QStringLiteral("fuse.rclone"), QStringLiteral("fuse.mergerfs"), QStringLiteral("refs")};
    // System places, never offered as drives.
    static const QStringList kSkip = {
        QStringLiteral("/boot"), QStringLiteral("/efi"), QStringLiteral("/proc"), QStringLiteral("/sys"),
        QStringLiteral("/dev"), QStringLiteral("/run/user"), QStringLiteral("/snap"), QStringLiteral("/var/lib"),
        QStringLiteral("/var/snap"), QStringLiteral("/System/Volumes"), QStringLiteral("/private/var")};
    std::vector<MountedDrive> out;
    for (const QStorageInfo &v : QStorageInfo::mountedVolumes()) {
        if (!v.isValid() || !v.isReady())
            continue;
        const QString type = QString::fromUtf8(v.fileSystemType()).toLower();
        if (!kTypes.contains(type))
            continue;
        const QString root = QDir::cleanPath(v.rootPath());
        bool skip = false;
        for (const QString &s : kSkip)
            skip = skip || root == s || root.startsWith(s + QLatin1Char('/'));
        if (skip)
            continue;
        MountedDrive d;
        d.path = QDir::toNativeSeparators(root);
        d.name = v.name().isEmpty() ? QFileInfo(root).fileName() : v.name();
        if (d.name.isEmpty())
            d.name = d.path;
        d.fsType = type;
#if defined(__linux__)
        if (type == QLatin1String("fuseblk")) {
            const QString real = fuseblkType(v.device());
            if (!real.isEmpty())
                d.fsType = real;
        }
#endif
        d.bytesTotal = v.bytesTotal();
        bool dup = false;
        for (const MountedDrive &o : out)
            dup = dup || o.path == d.path; // the same place mounted over (stacked mounts)
        if (!dup)
            out.push_back(d);
    }
    std::sort(out.begin(), out.end(), [](const MountedDrive &a, const MountedDrive &b) { return a.path < b.path; });
    return out;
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
#if defined(__linux__)
    // Where drives are mounted (USB sticks, other disks, network shares): the folders
    // themselves, so drives mounted later are found too, each one searchable on its own
    // (Search in). /media/<user>: Debian, Ubuntu, Mint; /run/media/<user>: Fedora, Arch,
    // openSUSE; /mnt: by hand or fstab.
    const QString user = QString::fromLocal8Bit(qgetenv("USER")).isEmpty()
        ? QFileInfo(QDir::homePath()).fileName()
        : QString::fromLocal8Bit(qgetenv("USER"));
    for (const QString &d : {QStringLiteral("/media/") + user, QStringLiteral("/run/media/") + user,
                             QStringLiteral("/mnt")}) {
        if (QFileInfo(d).isDir())
            c.roots << d;
    }
#endif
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
    // The folder is made when the index is first saved (saveIndex), not here: asking
    // for the path (a profile, or --db, set right after) must leave nothing behind.
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/index.usdb");
}

} // namespace us

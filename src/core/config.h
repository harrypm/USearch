// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <string>
#include <vector>

namespace us {

struct IndexConfig {
    QStringList roots;          // folders (or drives) to index
    QStringList excludePaths;   // folders skipped with everything below them
    QStringList excludeNames;   // wildcard patterns matched against names, e.g. ".git;node_modules"
    bool excludeHidden = false;
    bool useNtfsMft = true;     // Windows: read the NTFS master file table when allowed
    bool watch = true;          // live updates from the file system
    int rescanMinutes = 0;      // periodic full rescan, 0 = off
    int testDelayMsPerFolder = 0; // tests only, never saved: slows scans down

    static IndexConfig defaults();
    static IndexConfig load();  // from QSettings
    void save() const;
    // Changes when anything that affects index contents changes.
    QByteArray fingerprint() const;
    // Roots cleaned to native absolute paths.
    std::vector<std::string> nativeRoots() const;
};

// How the index is kept between runs (QSettings "privacy/...").
struct PrivacyConfig {
    bool forgetOnRestart = false; // never save; delete any saved index at start and exit
    bool encrypt = false;         // KeePass-style encrypted index file
    QString keyFile;              // optional key file remembered for the unlock prompt
    int kdfStrength = 1;          // us::KdfStrength used for the next master key: 0 fast, 1 standard, 2 strong
    int cipher = 0;               // us::Cipher: 0 XChaCha20-Poly1305, 1 AES-256
    static PrivacyConfig load();
    void save() const;
};

// Pinned files and folders (full native paths), shown at the top of results.
QStringList loadPins();
void savePins(const QStringList &paths);

// Memory limit for the index in MiB ("memory/limitMiB"): 256 by default, or 1-16 GiB.
constexpr int kDefaultMemoryLimitMiB = 256;
QList<int> memoryLimitChoicesMiB();
int loadMemoryLimitMiB();
void saveMemoryLimitMiB(int mib);

// Locations (index roots) searches are limited to ("search/locations"); empty = all.
// Only filters results: indexing is not affected.
QStringList loadSearchLocations();
void saveSearchLocations(const QStringList &roots);

// Cleans a user-given path: absolute, native separators, no trailing separator
// (except a drive root "C:\" or "/").
std::string normalizePath(const QString &path);

// True if child is strictly inside parent (both cleaned native paths as normalizePath
// gives them; case ignored on Windows and macOS).
bool isInsidePath(const std::string &child, const std::string &parent);

// A mounted drive (file system volume) as offered under "Search in", and the default
// drive folders indexed on Linux.
struct MountedDrive {
    QString path;   // mount point, native separators
    QString name;   // volume label, or the mount point's folder name
    QString fsType; // ext4, ntfs, exfat, vfat, btrfs, nfs ...
    qint64 bytesTotal = 0;
};
// Mounted data drives: real file systems (local disks, USB drives, network shares),
// not system and virtual mounts (/proc, /sys, /dev, /run/user, /boot, /snap, squashfs,
// tmpfs, overlay, AppImage mounts ...). Sorted by mount point.
std::vector<MountedDrive> mountedDrives();

// Every mount point, system and virtual ones included (/proc, bind mounts ...), as
// native paths. Linux: /proc/self/mountinfo; elsewhere what QStorageInfo lists.
std::vector<std::string> mountPoints();

// Where the index file is stored.
QString defaultDatabasePath();

} // namespace us

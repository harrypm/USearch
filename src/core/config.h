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

// Cleans a user-given path: absolute, native separators, no trailing separator
// (except a drive root "C:\" or "/").
std::string normalizePath(const QString &path);

// Where the index file is stored.
QString defaultDatabasePath();

} // namespace us

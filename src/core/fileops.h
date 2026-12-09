// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Deleting found files and folders: to the Bin (Recycle Bin, Trash) or for good.
#pragma once

#include <QString>
#include <QStringList>

namespace us {

// Why path must not be deleted from the results, or an empty string if it may be:
// a drive's mount point or root ("/", "C:\\", /media/<user>/USB), an indexed location
// (roots), or a folder with a mounted drive somewhere inside it (deleting it would
// reach into that drive).
QString deleteRefusal(const QString &path, const QStringList &roots);

// Moves path (file, folder or link) to the Bin. False with error set if it could not.
bool moveToBin(const QString &path, QString *error);

// Deletes path for good: a file or link is removed, a folder with everything in it.
// Links are removed, never followed. False with error set if anything was left.
bool deletePermanently(const QString &path, QString *error);

} // namespace us

// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "fileops.h"

#include "config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>

namespace us {

QString deleteRefusal(const QString &path, const QStringList &roots)
{
    const QFileInfo fi(path);
    const std::string p = normalizePath(path);
    const QString shown = QDir::toNativeSeparators(fi.absoluteFilePath());
    if (fi.isRoot())
        return QObject::tr("%1 is the root of a drive.").arg(shown);
    for (const QString &r : roots) {
        if (normalizePath(r) == p)
            return QObject::tr("%1 is an indexed location (Settings → Indexing).").arg(shown);
    }
    // Every mount, not only data drives: a folder holding /proc or a bind mount must
    // not be emptied either. A link is removed itself, never what it points to.
    if (!fi.isSymLink()) {
        for (const std::string &raw : mountPoints()) {
            const std::string m = normalizePath(QString::fromStdString(raw));
            if (m == p)
                return QObject::tr("%1 is where a drive is mounted. Unmount or eject it instead.").arg(shown);
            if (fi.isDir() && isInsidePath(m, p))
                return QObject::tr("%1 has a mounted drive inside it (%2).")
                    .arg(shown, QString::fromStdString(m));
        }
    }
    return QString();
}

bool moveToBin(const QString &path, QString *error)
{
    QFile f(path);
    if (f.moveToTrash())
        return true;
    if (error)
        *error = f.errorString().isEmpty() ? QObject::tr("cannot be moved to the Bin") : f.errorString();
    return false;
}

bool deletePermanently(const QString &path, QString *error)
{
    const QFileInfo fi(path);
    bool ok;
    if (fi.isSymLink() || !fi.isDir()) {
        QFile f(path);
        ok = f.remove();
        if (!ok && error)
            *error = f.errorString();
    } else {
        // removeRecursively removes links inside without following them.
        ok = QDir(path).removeRecursively();
        if (!ok && error)
            *error = QObject::tr("some files could not be deleted");
    }
    return ok;
}

} // namespace us

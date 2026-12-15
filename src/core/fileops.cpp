// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "fileops.h"

#include "config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>

#include <filesystem>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#endif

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

QString renameRefusal(const QString &path, const QStringList &roots)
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
    if (!fi.isSymLink()) {
        for (const std::string &raw : mountPoints()) {
            if (normalizePath(QString::fromStdString(raw)) == p)
                return QObject::tr("%1 is where a drive is mounted.").arg(shown);
        }
    }
    return QString();
}

QString invalidNameReason(const QString &name)
{
    if (name.trimmed().isEmpty())
        return QObject::tr("The name is empty.");
    if (name == QLatin1String(".") || name == QLatin1String(".."))
        return QObject::tr("\"%1\" cannot be used as a name.").arg(name);
    if (name.contains(QLatin1Char('/')) || name.contains(QChar(0)))
        return QObject::tr("A name cannot contain /.");
    if (name.toUtf8().size() > 255)
        return QObject::tr("The name is too long.");
#ifdef _WIN32
    static const QString bad = QStringLiteral("\\:*?\"<>|");
    for (QChar c : name) {
        if (bad.contains(c) || c.unicode() < 32)
            return QObject::tr("A name cannot contain any of these: \\ / : * ? \" < > |");
    }
    if (name.endsWith(QLatin1Char(' ')) || name.endsWith(QLatin1Char('.')))
        return QObject::tr("A name cannot end with a space or a dot.");
    const QString stem = name.section(QLatin1Char('.'), 0, 0).trimmed().toUpper();
    static const QStringList reserved = {QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"),
                                         QStringLiteral("NUL")};
    const bool numbered = stem.size() == 4 && (stem.startsWith(QLatin1String("COM")) || stem.startsWith(QLatin1String("LPT")))
                          && stem.at(3) >= QLatin1Char('1') && stem.at(3) <= QLatin1Char('9');
    if (reserved.contains(stem) || numbered)
        return QObject::tr("%1 is a name Windows keeps for devices.").arg(stem);
#endif
    return QString();
}

namespace {

std::filesystem::path fsPath(const QString &p)
{
#ifdef _WIN32
    return std::filesystem::path(QDir::toNativeSeparators(p).toStdWString());
#else
    return std::filesystem::path(QFile::encodeName(p).toStdString());
#endif
}

} // namespace

bool renamePath(const QString &path, const QString &newName, QString *newPath, QString *error)
{
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    const QString why = invalidNameReason(newName);
    if (!why.isEmpty())
        return fail(why);
    const QFileInfo fi(path);
    if (!fi.exists() && !fi.isSymLink())
        return fail(QObject::tr("it no longer exists"));
    const QString target = fi.absolutePath() + QLatin1Char('/') + newName;
    if (newPath)
        *newPath = target;
    if (newName == fi.fileName())
        return true;
    const QFileInfo ti(target);
    std::error_code ec;
    // The target "exists" when only the case changes on a case-insensitive drive: that is
    // the same file, and renaming it changes the case. Anything else is never replaced.
    const bool sameFile = (ti.exists() || ti.isSymLink()) && std::filesystem::equivalent(fsPath(path), fsPath(target), ec);
    if ((ti.exists() || ti.isSymLink()) && !sameFile)
        return fail(QObject::tr("%1 already exists").arg(QDir::toNativeSeparators(target)));
#ifdef _WIN32
    // Without MOVEFILE_REPLACE_EXISTING, MoveFileEx never replaces anything.
    if (!MoveFileExW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(fi.absoluteFilePath()).utf16()),
                     reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(target).utf16()), 0))
        return fail(QString::fromStdString(std::system_category().message(int(GetLastError()))).trimmed());
    return true;
#else
    const QByteArray from = QFile::encodeName(fi.absoluteFilePath());
    const QByteArray to = QFile::encodeName(target);
    int rc;
#if defined(__linux__) && defined(RENAME_NOREPLACE)
    rc = sameFile ? ::rename(from.constData(), to.constData())
                  : ::renameat2(AT_FDCWD, from.constData(), AT_FDCWD, to.constData(), RENAME_NOREPLACE);
    if (rc != 0 && !sameFile && (errno == EINVAL || errno == ENOSYS)) {
        // Drives without no-replace support (some network or FUSE ones): checked above.
        rc = ::rename(from.constData(), to.constData());
    }
#elif defined(__APPLE__)
    rc = sameFile ? ::rename(from.constData(), to.constData())
                  : ::renamex_np(from.constData(), to.constData(), RENAME_EXCL);
#else
    rc = ::rename(from.constData(), to.constData());
#endif
    if (rc != 0)
        return fail(QString::fromLocal8Bit(std::strerror(errno)));
    return true;
#endif
}

} // namespace us

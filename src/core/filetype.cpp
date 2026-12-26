// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "filetype.h"

#include <QHash>
#include <QMimeDatabase>
#include <QMimeType>

#include <mutex>

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#endif

namespace us {

namespace {

#ifdef _WIN32
// The name Explorer shows ("MP3 File", "File folder"), from the registry: with
// SHGFI_USEFILEATTRIBUTES nothing on disk is opened. name: ".mp3", or "x" for a folder.
QString shellTypeName(const std::wstring &name, DWORD attributes)
{
    // The shell may use COM. The GUI thread already has it (that call then fails with
    // RPC_E_CHANGED_MODE and is not undone); search threads get it for the call.
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED | COINIT_DISABLE_OLE1DDE);
    SHFILEINFOW info{};
    QString out;
    if (SHGetFileInfoW(name.c_str(), attributes, &info, sizeof info, SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES))
        out = QString::fromWCharArray(info.szTypeName).trimmed();
    if (SUCCEEDED(co))
        CoUninitialize();
    return out;
}
#endif

QString lookUp(const QString &ext, bool isDir)
{
#ifdef _WIN32
    QString name = isDir ? shellTypeName(L"x", FILE_ATTRIBUTE_DIRECTORY)
                         : shellTypeName(ext.isEmpty() ? std::wstring(L"x") : L"." + ext.toStdWString(),
                                         FILE_ATTRIBUTE_NORMAL);
    if (!name.isEmpty())
        return name;
#endif
    if (isDir)
        return QStringLiteral("Folder");
    if (ext.isEmpty())
        return QStringLiteral("File");
    // Qt's MIME database: the system's on Linux ("MP3 audio"), a built-in copy elsewhere.
    // By name only: the file is never opened. A type without a description gives its
    // MIME name ("video/x-matroska"), which is no use in a column.
    const QList<QMimeType> types = QMimeDatabase().mimeTypesForFileName(QStringLiteral("x.") + ext);
    if (!types.isEmpty() && !types.first().isDefault()) {
        const QString comment = types.first().comment();
        if (!comment.isEmpty() && comment != types.first().name())
            return comment;
    }
    return QStringLiteral("%1 file").arg(ext.toUpper());
}

} // namespace

QString fileTypeName(std::string_view foldedExt, bool isDir)
{
    // Folders are cached under "/", files without an extension under "" (neither can be
    // an extension).
    const QString ext = QString::fromUtf8(foldedExt.data(), qsizetype(foldedExt.size()));
    const QString key = isDir ? QStringLiteral("/") : ext;
    static std::mutex mutex;
    static QHash<QString, QString> cache;
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = cache.constFind(key);
        if (it != cache.constEnd())
            return *it;
    }
    const QString name = lookUp(ext, isDir);
    std::lock_guard<std::mutex> lock(mutex);
    cache.insert(key, name);
    return name;
}

} // namespace us

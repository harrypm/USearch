// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/config.h"
#include "core/index.h"
#include "core/query.h"
#include "core/search.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QString>
#include <QTest>

#ifdef _WIN32
#include <windows.h>
#endif

namespace testutil {

inline QString nat(const QString &p)
{
    return QString::fromStdString(us::normalizePath(p));
}

// Creates a file with the given size (and optional modification time).
inline void makeFile(const QString &path, qint64 size, const QDateTime &mtime = {})
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY2(f.open(QIODevice::WriteOnly), qPrintable(path));
    QByteArray chunk(4096, 'x');
    qint64 left = size;
    while (left > 0) {
        const qint64 n = qMin<qint64>(left, chunk.size());
        f.write(chunk.constData(), n);
        left -= n;
    }
    f.flush(); // on Linux a write flushed at close() would reset the time
    if (mtime.isValid())
        QVERIFY(f.setFileTime(mtime, QFileDevice::FileModificationTime));
    f.close();
}

inline void setHidden(const QString &path)
{
#ifdef _WIN32
    SetFileAttributesW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()),
                       FILE_ATTRIBUTE_HIDDEN);
#else
    (void)path; // dot names are hidden already
#endif
}

// Every indexed path below the roots (roots excluded), with size for files.
inline QSet<QString> listing(const us::Index &ix)
{
    QSet<QString> out;
    for (uint32_t i = 0; i < ix.size(); ++i) {
        if (ix.entries[i].flags & (us::kIsRoot | us::kIsDeleted))
            continue;
        QString s = QString::fromStdString(ix.path(i));
        if (!ix.isDir(i))
            s += QStringLiteral(" #") + QString::number(ix.entries[i].size);
        else
            s += QStringLiteral(" /");
        out.insert(s);
    }
    return out;
}

inline QStringList names(const us::Index &ix, const us::SearchResult &r)
{
    QStringList out;
    for (uint32_t id : r.ids) {
        const std::string_view n = ix.name(id);
        out << QString::fromUtf8(n.data(), qsizetype(n.size()));
    }
    return out;
}

inline us::SearchResult find(const us::IndexPtr &ix, const QString &q, us::SearchOptions o = {},
                             us::SortKey k = us::SortKey::Name, bool desc = false, QString *err = nullptr)
{
    auto query = us::Query::parse(q, o, err);
    return us::runSearch(ix, *query, k, desc);
}

} // namespace testutil

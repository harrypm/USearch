// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "resultmodel.h"

#include "core/filetype.h"

#include <QDateTime>
#include <QFont>
#include <QColor>
#include <QFileInfo>
#include <QLocale>
#include <QMimeData>
#include <QUrl>

using namespace us;

ResultModel::ResultModel(QObject *parent)
    : QAbstractTableModel(parent)
{
    m_folderIcon = m_icons.icon(QFileIconProvider::Folder);
    m_fileIcon = m_icons.icon(QFileIconProvider::File);
}

void ResultModel::setResult(SearchResultPtr result)
{
    beginResetModel();
    m_result = std::move(result);
    endResetModel();
}

int ResultModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid() || !m_result)
        return 0;
    return int(m_result->ids.size());
}

int ResultModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

static QString q(std::string_view s)
{
    return QString::fromUtf8(s.data(), qsizetype(s.size()));
}

QString ResultModel::fullPath(int row) const
{
    if (!m_result || row < 0 || size_t(row) >= m_result->ids.size())
        return {};
    return QString::fromStdString(m_result->index->path(m_result->ids[size_t(row)]));
}

QString ResultModel::name(int row) const
{
    if (!m_result || row < 0 || size_t(row) >= m_result->ids.size())
        return {};
    return q(m_result->index->name(m_result->ids[size_t(row)]));
}

QString ResultModel::folderPath(int row) const
{
    if (!m_result || row < 0 || size_t(row) >= m_result->ids.size())
        return {};
    return QString::fromStdString(m_result->index->parentPath(m_result->ids[size_t(row)]));
}

bool ResultModel::isDir(int row) const
{
    if (!m_result || row < 0 || size_t(row) >= m_result->ids.size())
        return false;
    return m_result->index->isDir(m_result->ids[size_t(row)]);
}

QIcon ResultModel::iconFor(uint32_t id) const
{
    const Index &ix = *m_result->index;
    if (ix.isDir(id))
        return m_folderIcon;
    const std::string_view ext = ix.foldedExtension(id);
    // Files with their own icons are not looked up one by one (that would hit the disk).
    if (ext.empty() || ext == "exe" || ext == "lnk" || ext == "ico" || ext == "url" || ext == "appimage")
        return m_fileIcon;
    const QString key = q(ext);
    auto it = m_iconCache.constFind(key);
    if (it != m_iconCache.constEnd())
        return *it;
    QIcon icon = m_icons.icon(QFileInfo(QString::fromStdString(ix.path(id))));
    if (icon.isNull())
        icon = m_fileIcon;
    m_iconCache.insert(key, icon);
    return icon;
}

QVariant ResultModel::data(const QModelIndex &index, int role) const
{
    if (!m_result || !index.isValid() || size_t(index.row()) >= m_result->ids.size())
        return {};
    const Index &ix = *m_result->index;
    const uint32_t id = m_result->ids[size_t(index.row())];
    const Entry &e = ix.entries[id];
    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case NameCol:
            return q(ix.name(id));
        case PathCol:
            return QString::fromStdString(ix.parentPath(id));
        case TypeCol:
            return fileTypeName(ix.foldedExtension(id), ix.isDir(id));
        case ExtCol: {
            // As written in the name (the folded one is lower case); same rules as
            // Index::foldedExtension: none for folders, ".bashrc" or "name.".
            if (ix.isDir(id))
                return QString();
            const std::string_view n = ix.name(id);
            const size_t dot = n.rfind('.');
            if (dot == std::string_view::npos || dot == 0 || dot + 1 == n.size())
                return QString();
            return q(n.substr(dot + 1));
        }
        case SizeCol:
            return formatSize(e.size);
        case ModifiedCol:
            if (e.mtime <= 0)
                return QString();
            return QLocale().toString(QDateTime::fromSecsSinceEpoch(e.mtime), QLocale::ShortFormat);
        }
        break;
    case Qt::DecorationRole:
        if (index.column() == NameCol)
            return iconFor(id);
        break;
    case Qt::ToolTipRole:
        if (size_t(index.row()) < m_result->pinned)
            return tr("📌 Pinned: %1").arg(QString::fromStdString(ix.path(id)));
        if (!m_result->group.empty())
            return tr("Duplicate set %1: %2").arg(m_result->group[size_t(index.row())] + 1)
                .arg(QString::fromStdString(ix.path(id)));
        return QString::fromStdString(ix.path(id));
    case Qt::FontRole:
        if (size_t(index.row()) < m_result->pinned) {
            QFont f;
            f.setBold(true);
            return f;
        }
        break;
    case Qt::BackgroundRole:
        if (size_t(index.row()) < m_result->pinned)
            return QColor(249, 115, 22, 40); // the app's orange, faint
        if (!m_result->group.empty() && (m_result->group[size_t(index.row())] & 1))
            return QColor(128, 128, 128, 36); // every other duplicate set
        break;
    case Qt::TextAlignmentRole:
        if (index.column() == SizeCol)
            return int(Qt::AlignRight | Qt::AlignVCenter);
        break;
    case Qt::UserRole:
        return QString::fromStdString(ix.path(id));
    }
    return {};
}

QVariant ResultModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    switch (section) {
    case NameCol:
        return tr("Name");
    case PathCol:
        return tr("Path");
    case TypeCol:
        return tr("Type");
    case ExtCol:
        return tr("Extension");
    case SizeCol:
        return tr("Size");
    case ModifiedCol:
        return tr("Date Modified");
    }
    return {};
}

Qt::ItemFlags ResultModel::flags(const QModelIndex &index) const
{
    if (!index.isValid())
        return Qt::NoItemFlags;
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
}

QStringList ResultModel::mimeTypes() const
{
    return {QStringLiteral("text/uri-list")};
}

QMimeData *ResultModel::mimeData(const QModelIndexList &indexes) const
{
    QList<QUrl> urls;
    QList<int> rows;
    for (const QModelIndex &i : indexes) {
        if (!rows.contains(i.row())) {
            rows << i.row();
            urls << QUrl::fromLocalFile(fullPath(i.row()));
        }
    }
    auto *m = new QMimeData;
    m->setUrls(urls);
    return m;
}

SortKey ResultModel::sortKeyForColumn(int column)
{
    switch (column) {
    case PathCol:
        return SortKey::Path;
    case TypeCol:
        return SortKey::Kind;
    case ExtCol:
        return SortKey::Type;
    case SizeCol:
        return SortKey::Size;
    case ModifiedCol:
        return SortKey::Modified;
    default:
        return SortKey::Name;
    }
}

int ResultModel::columnForSortKey(SortKey key)
{
    for (int c = 0; c < ColumnCount; ++c) {
        if (sortKeyForColumn(c) == key)
            return c;
    }
    return NameCol;
}

void ResultModel::sort(int column, Qt::SortOrder order)
{
    if (column < 0 || column >= ColumnCount)
        return;
    m_key = sortKeyForColumn(column);
    m_desc = order == Qt::DescendingOrder;
    emit sortRequested(m_key, m_desc);
}

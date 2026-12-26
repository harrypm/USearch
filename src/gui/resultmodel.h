// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/searchcontroller.h"

#include <QAbstractTableModel>
#include <QFileIconProvider>
#include <QHash>
#include <QIcon>

class ResultModel : public QAbstractTableModel {
    Q_OBJECT
public:
    // Type is the file type name ("MP3 audio"), Ext the extension. The header state is
    // saved under a versioned key (MainWindow), so changing this list needs a new key.
    enum Column { NameCol, PathCol, TypeCol, ExtCol, SizeCol, ModifiedCol, ColumnCount };
    static us::SortKey sortKeyForColumn(int column);
    static int columnForSortKey(us::SortKey key);

    explicit ResultModel(QObject *parent = nullptr);

    void setResult(us::SearchResultPtr result);
    us::SearchResultPtr result() const { return m_result; }

    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;
    QStringList mimeTypes() const override;
    void sort(int column, Qt::SortOrder order) override;

    QString fullPath(int row) const;
    QString name(int row) const;
    QString folderPath(int row) const;
    bool isDir(int row) const;

    us::SortKey sortKey() const { return m_key; }
    bool sortDescending() const { return m_desc; }
    void setSort(us::SortKey key, bool desc) { m_key = key; m_desc = desc; }

signals:
    void sortRequested(us::SortKey key, bool descending);

private:
    QIcon iconFor(uint32_t id) const;

    us::SearchResultPtr m_result;
    us::SortKey m_key = us::SortKey::Name;
    bool m_desc = false;
    QFileIconProvider m_icons;
    mutable QHash<QString, QIcon> m_iconCache;
    QIcon m_folderIcon;
    QIcon m_fileIcon;
};

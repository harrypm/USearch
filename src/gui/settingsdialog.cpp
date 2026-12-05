// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "settingsdialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

using namespace us;

static QWidget *folderList(QListWidget *list, const QStringList &items, QWidget *parent)
{
    auto *w = new QWidget(parent);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    list->addItems(items);
    h->addWidget(list, 1);
    auto *buttons = new QVBoxLayout;
    auto *add = new QPushButton(QObject::tr("Add…"), w);
    auto *remove = new QPushButton(QObject::tr("Remove"), w);
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();
    h->addLayout(buttons);
    QObject::connect(add, &QPushButton::clicked, w, [list, w] {
        const QString dir = QFileDialog::getExistingDirectory(w, QObject::tr("Choose folder"));
        if (!dir.isEmpty())
            list->addItem(QDir::toNativeSeparators(dir));
    });
    QObject::connect(remove, &QPushButton::clicked, w, [list] { qDeleteAll(list->selectedItems()); });
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    return w;
}

SettingsDialog::SettingsDialog(const IndexConfig &c, const QString &status, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("USearch settings"));
    auto *v = new QVBoxLayout(this);

    auto *rootsBox = new QGroupBox(tr("Folders and drives to index"), this);
    auto *rl = new QVBoxLayout(rootsBox);
    m_roots = new QListWidget(rootsBox);
    QStringList roots;
    for (const QString &r : c.roots)
        roots << QDir::toNativeSeparators(r);
    rl->addWidget(folderList(m_roots, roots, rootsBox));
    v->addWidget(rootsBox);

    auto *exBox = new QGroupBox(tr("Exclude"), this);
    auto *ef = new QFormLayout(exBox);
    m_excludes = new QListWidget(exBox);
    QStringList ex;
    for (const QString &r : c.excludePaths)
        ex << QDir::toNativeSeparators(r);
    ef->addRow(tr("Folders:"), folderList(m_excludes, ex, exBox));
    m_excludeNames = new QLineEdit(c.excludeNames.join(QLatin1Char(';')), exBox);
    m_excludeNames->setPlaceholderText(tr("e.g. .git;node_modules;*.tmp"));
    ef->addRow(tr("Names (wildcards, ; separated):"), m_excludeNames);
    m_hidden = new QCheckBox(tr("Skip hidden files and folders"), exBox);
    m_hidden->setChecked(c.excludeHidden);
    ef->addRow(m_hidden);
    v->addWidget(exBox);

    auto *opt = new QGroupBox(tr("Updating"), this);
    auto *of = new QFormLayout(opt);
    m_watch = new QCheckBox(tr("Keep the index up to date while files change"), opt);
    m_watch->setChecked(c.watch);
    of->addRow(m_watch);
    m_mft = new QCheckBox(tr("Read NTFS drives directly (master file table + change journal, needs administrator)"), opt);
    m_mft->setChecked(c.useNtfsMft);
#ifndef _WIN32
    m_mft->setEnabled(false);
    m_mft->setToolTip(tr("Windows only"));
#endif
    of->addRow(m_mft);
    m_rescan = new QSpinBox(opt);
    m_rescan->setRange(0, 24 * 60);
    m_rescan->setSuffix(tr(" min"));
    m_rescan->setSpecialValueText(tr("Off"));
    m_rescan->setValue(c.rescanMinutes);
    of->addRow(tr("Full rescan every:"), m_rescan);
    v->addWidget(opt);

    if (!status.isEmpty()) {
        auto *info = new QLabel(status, this);
        info->setWordWrap(true);
        info->setTextInteractionFlags(Qt::TextSelectableByMouse);
        info->setStyleSheet(QStringLiteral("color: palette(mid);"));
        v->addWidget(info);
    }

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(bb);
    resize(620, 560);
}

IndexConfig SettingsDialog::config() const
{
    IndexConfig c;
    for (int i = 0; i < m_roots->count(); ++i)
        c.roots << m_roots->item(i)->text();
    for (int i = 0; i < m_excludes->count(); ++i)
        c.excludePaths << m_excludes->item(i)->text();
    c.excludeNames = m_excludeNames->text().split(QLatin1Char(';'), Qt::SkipEmptyParts);
    c.excludeHidden = m_hidden->isChecked();
    c.useNtfsMft = m_mft->isChecked();
    c.watch = m_watch->isChecked();
    c.rescanMinutes = m_rescan->value();
    return c;
}

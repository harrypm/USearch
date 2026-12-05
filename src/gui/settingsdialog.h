// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/config.h"

#include <QDialog>

class QCheckBox;
class QLineEdit;
class QListWidget;
class QSpinBox;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    SettingsDialog(const us::IndexConfig &config, const QString &status, QWidget *parent = nullptr);
    us::IndexConfig config() const;

private:
    QListWidget *m_roots;
    QListWidget *m_excludes;
    QLineEdit *m_excludeNames;
    QCheckBox *m_hidden;
    QCheckBox *m_mft;
    QCheckBox *m_watch;
    QSpinBox *m_rescan;
};

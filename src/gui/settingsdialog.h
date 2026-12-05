// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/config.h"
#include "core/updater.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    SettingsDialog(const us::IndexConfig &config, const us::PrivacyConfig &privacy, const QString &status,
                   QWidget *parent = nullptr);
    us::IndexConfig config() const;
    us::PrivacyConfig privacy() const;
    bool changePasswordRequested() const { return m_changePasswordRequested; }
    us::UpdateSettings updates() const;

private:
    QListWidget *m_roots;
    QListWidget *m_excludes;
    QLineEdit *m_excludeNames;
    QCheckBox *m_hidden;
    QCheckBox *m_mft;
    QCheckBox *m_watch;
    QSpinBox *m_rescan;
    QCheckBox *m_forget;
    QCheckBox *m_encrypt;
    QComboBox *m_strength;
    QPushButton *m_changePw;
    QCheckBox *m_checkDaily;
    QCheckBox *m_autoInstall;
    QLineEdit *m_updateSource;
    us::PrivacyConfig m_privacy;
    bool m_changePasswordRequested = false;
};

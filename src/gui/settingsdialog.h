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
class QTabWidget;

// Settings in four tabs (Locations, Indexing & memory, Privacy, Updates). Every tab
// scrolls, so the dialog fits small screens.
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    // memoryNow: one line about where the index lives right now (empty = not shown).
    SettingsDialog(const us::IndexConfig &config, const us::PrivacyConfig &privacy, const QString &status,
                   QWidget *parent = nullptr, int memoryLimitMiB = us::kDefaultMemoryLimitMiB,
                   const QString &memoryNow = QString());
    us::IndexConfig config() const;
    us::PrivacyConfig privacy() const;
    bool changePasswordRequested() const { return m_changePasswordRequested; }
    us::UpdateSettings updates() const;
    int memoryLimitMiB() const;
    QTabWidget *tabs() const { return m_tabs; }

    // "256 MB", "4 GB"
    static QString memoryLimitLabel(int mib);

private:
    QTabWidget *m_tabs;
    QListWidget *m_roots;
    QListWidget *m_excludes;
    QLineEdit *m_excludeNames;
    QCheckBox *m_hidden;
    QCheckBox *m_mft;
    QCheckBox *m_watch;
    QSpinBox *m_rescan;
    QComboBox *m_memory;
    QCheckBox *m_forget;
    QCheckBox *m_encrypt;
    QComboBox *m_cipher;
    QComboBox *m_strength;
    QPushButton *m_changePw;
    QCheckBox *m_checkDaily;
    QCheckBox *m_autoInstall;
    QLineEdit *m_updateSource;
    us::PrivacyConfig m_privacy;
    bool m_changePasswordRequested = false;
};

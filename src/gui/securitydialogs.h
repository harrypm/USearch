// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/crypto.h"

#include <QDialog>

class QLabel;
class QLineEdit;

// Chooses a new master password (entered twice) and an optional key file.
class SetPasswordDialog : public QDialog {
    Q_OBJECT
public:
    SetPasswordDialog(const QString &keyFile, us::KdfStrength strength = us::KdfStrength::Standard,
                      QWidget *parent = nullptr);
    // Valid after accept(): the derived key (fresh salt) and the key file path.
    us::MasterKeyPtr key() const { return m_key; }
    QString keyFile() const;

private:
    void accept() override;
    QLineEdit *m_pw;
    QLineEdit *m_pw2;
    QLineEdit *m_keyFile;
    QLabel *m_error;
    us::KdfStrength m_strength;
    us::MasterKeyPtr m_key;
};

// Short name and unlock-time hint for a strength preset (for menus and dialogs).
QString kdfStrengthLabel(us::KdfStrength s);
QString kdfStrengthHint(us::KdfStrength s);

// Unlocks an existing encrypted index.
class UnlockDialog : public QDialog {
    Q_OBJECT
public:
    UnlockDialog(const QString &dbFile, const QString &keyFile, QWidget *parent = nullptr);
    us::MasterKeyPtr key() const { return m_key; }
    QString keyFile() const;
    // True if the user chose to continue without the saved index.
    bool skipped() const { return m_skipped; }

private:
    void tryUnlock();
    QString m_db;
    QLineEdit *m_pw;
    QLineEdit *m_keyFile;
    QLabel *m_error;
    us::MasterKeyPtr m_key;
    bool m_skipped = false;
};

// Reads a key file; empty path gives empty data. Returns false if it cannot be read.
bool readKeyFile(const QString &path, QByteArray *data);

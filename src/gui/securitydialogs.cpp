// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "securitydialogs.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

using namespace us;

bool readKeyFile(const QString &path, QByteArray *data)
{
    data->clear();
    if (path.trimmed().isEmpty())
        return true;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    *data = f.readAll();
    return !data->isEmpty();
}

static QWidget *keyFileRow(QLineEdit *edit, bool allowCreate, QWidget *parent)
{
    auto *w = new QWidget(parent);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    edit->setPlaceholderText(QObject::tr("optional"));
    h->addWidget(edit, 1);
    auto *browse = new QPushButton(QObject::tr("Browse…"), w);
    h->addWidget(browse);
    QObject::connect(browse, &QPushButton::clicked, w, [edit, w] {
        const QString f = QFileDialog::getOpenFileName(w, QObject::tr("Key file"));
        if (!f.isEmpty())
            edit->setText(QDir::toNativeSeparators(f));
    });
    if (allowCreate) {
        auto *create = new QPushButton(QObject::tr("Create…"), w);
        h->addWidget(create);
        QObject::connect(create, &QPushButton::clicked, w, [edit, w] {
            const QString f = QFileDialog::getSaveFileName(w, QObject::tr("New key file"),
                                                           QStringLiteral("usearch.keyx"));
            if (f.isEmpty())
                return;
            QFile out(f);
            QByteArray data = randomKeyFileData();
            if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size())
                edit->setText(QDir::toNativeSeparators(f));
            wipe(data);
        });
    }
    return w;
}

QString kdfStrengthLabel(KdfStrength s)
{
    switch (s) {
    case KdfStrength::Fast:
        return QObject::tr("Fast");
    case KdfStrength::Strong:
        return QObject::tr("Strong");
    case KdfStrength::Standard:
        break;
    }
    return QObject::tr("Standard");
}

QString kdfStrengthHint(KdfStrength s)
{
    const KdfParams k = kdfPreset(s);
    return QObject::tr("Argon2id, %1 MiB memory, %2 passes").arg(k.memKiB / 1024).arg(k.passes);
}

SetPasswordDialog::SetPasswordDialog(const QString &keyFile, KdfStrength strength, QWidget *parent)
    : QDialog(parent)
    , m_strength(strength)
{
    setWindowTitle(tr("Master password"));
    auto *v = new QVBoxLayout(this);
    auto *intro = new QLabel(tr("The saved index will be encrypted with this password (and key file, if you "
                                "choose one). Without them it cannot be opened: USearch will then just scan "
                                "again. Keep the key file somewhere other than this computer's index folder."),
                             this);
    intro->setWordWrap(true);
    v->addWidget(intro);
    auto *strengthNote = new QLabel(tr("Strength: %1 (%2). Change it in Settings → Privacy & security.")
                                        .arg(kdfStrengthLabel(strength), kdfStrengthHint(strength)),
                                    this);
    strengthNote->setWordWrap(true);
    v->addWidget(strengthNote);
    auto *form = new QFormLayout;
    m_pw = new QLineEdit(this);
    m_pw->setEchoMode(QLineEdit::Password);
    m_pw2 = new QLineEdit(this);
    m_pw2->setEchoMode(QLineEdit::Password);
    m_keyFile = new QLineEdit(keyFile, this);
    form->addRow(tr("Master password:"), m_pw);
    form->addRow(tr("Repeat password:"), m_pw2);
    form->addRow(tr("Key file:"), keyFileRow(m_keyFile, true, this));
    v->addLayout(form);
    m_error = new QLabel(this);
    m_error->setStyleSheet(QStringLiteral("color: #e5484d;"));
    v->addWidget(m_error);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(bb, &QDialogButtonBox::accepted, this, &SetPasswordDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(bb);
    resize(520, height());
}

QString SetPasswordDialog::keyFile() const
{
    return m_keyFile->text().trimmed();
}

void SetPasswordDialog::accept()
{
    if (m_pw->text() != m_pw2->text()) {
        m_error->setText(tr("The passwords are not the same."));
        return;
    }
    if (m_pw->text().isEmpty() && keyFile().isEmpty()) {
        m_error->setText(tr("Enter a password, a key file, or both."));
        return;
    }
    QByteArray kf;
    if (!readKeyFile(keyFile(), &kf)) {
        m_error->setText(tr("Cannot read the key file."));
        return;
    }
    m_error->setText(tr("Deriving key…"));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QApplication::processEvents();
    QByteArray pw = m_pw->text().toUtf8();
    m_key = deriveNewMasterKey(pw, kf, kdfPreset(m_strength));
    wipe(pw);
    wipe(kf);
    m_pw->clear();
    m_pw2->clear();
    QApplication::restoreOverrideCursor();
    QDialog::accept();
}

UnlockDialog::UnlockDialog(const QString &dbFile, const QString &keyFile, QWidget *parent)
    : QDialog(parent)
    , m_db(dbFile)
{
    setWindowTitle(tr("Unlock USearch index"));
    auto *v = new QVBoxLayout(this);
    auto *intro = new QLabel(tr("The saved index is encrypted. Enter the master password (and key file) to open it."), this);
    intro->setWordWrap(true);
    v->addWidget(intro);
    auto *form = new QFormLayout;
    m_pw = new QLineEdit(this);
    m_pw->setEchoMode(QLineEdit::Password);
    m_keyFile = new QLineEdit(keyFile, this);
    form->addRow(tr("Master password:"), m_pw);
    form->addRow(tr("Key file:"), keyFileRow(m_keyFile, false, this));
    v->addLayout(form);
    m_error = new QLabel(this);
    m_error->setStyleSheet(QStringLiteral("color: #e5484d;"));
    m_error->setWordWrap(true);
    v->addWidget(m_error);
    auto *bb = new QDialogButtonBox(this);
    QPushButton *unlock = bb->addButton(tr("Unlock"), QDialogButtonBox::AcceptRole);
    QPushButton *skip = bb->addButton(tr("Scan without it"), QDialogButtonBox::RejectRole);
    skip->setToolTip(tr("Build a new index from scratch. The encrypted file is kept, but nothing is saved this session."));
    unlock->setDefault(true);
    connect(unlock, &QPushButton::clicked, this, &UnlockDialog::tryUnlock);
    connect(skip, &QPushButton::clicked, this, [this] {
        m_skipped = true;
        QDialog::accept();
    });
    v->addWidget(bb);
    resize(480, height());
}

QString UnlockDialog::keyFile() const
{
    return m_keyFile->text().trimmed();
}

void UnlockDialog::tryUnlock()
{
    QByteArray kf;
    if (!readKeyFile(keyFile(), &kf)) {
        m_error->setText(tr("Cannot read the key file."));
        return;
    }
    m_error->setText(tr("Checking…"));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QApplication::processEvents();
    QByteArray pw = m_pw->text().toUtf8();
    QString err;
    MasterKeyPtr k = deriveMasterKey(pw, kf, m_db, &err);
    wipe(pw);
    wipe(kf);
    const bool ok = k && verifyMasterKey(m_db, *k);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        m_error->setText(err.isEmpty() ? tr("Wrong password or key file.") : err);
        m_pw->selectAll();
        m_pw->setFocus();
        return;
    }
    m_pw->clear();
    m_key = k;
    QDialog::accept();
}

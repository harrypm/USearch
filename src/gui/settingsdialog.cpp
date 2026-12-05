// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "settingsdialog.h"

#include "securitydialogs.h"

#include <QCheckBox>
#include <QComboBox>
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

SettingsDialog::SettingsDialog(const IndexConfig &c, const PrivacyConfig &p, const QString &status, QWidget *parent)
    : QDialog(parent)
    , m_privacy(p)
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

    auto *priv = new QGroupBox(tr("Privacy && security"), this);
    auto *pv = new QVBoxLayout(priv);
    m_forget = new QCheckBox(tr("Forget the index on every restart (never save it to disk)"), priv);
    m_forget->setToolTip(tr("The index lives only in memory. Any saved index is overwritten and deleted. "
                            "Every start (and every reboot) scans from scratch."));
    m_forget->setChecked(p.forgetOnRestart);
    m_encrypt = new QCheckBox(tr("Encrypt the saved index with a master password (KeePass-style)"), priv);
    m_encrypt->setToolTip(tr("Argon2id key derivation + XChaCha20-Poly1305. You are asked to unlock it at startup."));
    m_encrypt->setChecked(p.encrypt);
    m_strength = new QComboBox(priv);
    for (KdfStrength st : {KdfStrength::Fast, KdfStrength::Standard, KdfStrength::Strong}) {
        m_strength->addItem(kdfStrengthLabel(st), int(st));
        m_strength->setItemData(m_strength->count() - 1, kdfStrengthHint(st), Qt::ToolTipRole);
    }
    m_strength->setCurrentIndex(m_strength->findData(p.kdfStrength));
    m_strength->setToolTip(tr("How hard the master password is to guess by brute force. Stronger settings "
                              "use more memory and make unlocking slower. Changing it asks for the password again."));
    m_changePw = new QPushButton(tr("Change master password…"), priv);
    auto *pwRow = new QHBoxLayout;
    pwRow->addWidget(m_encrypt, 1);
    pwRow->addWidget(new QLabel(tr("Strength:"), priv));
    pwRow->addWidget(m_strength);
    pwRow->addWidget(m_changePw);
    pv->addWidget(m_forget);
    pv->addLayout(pwRow);
    auto syncPrivacy = [this] {
        m_encrypt->setEnabled(!m_forget->isChecked());
        m_changePw->setEnabled(!m_forget->isChecked() && m_encrypt->isChecked());
        m_strength->setEnabled(!m_forget->isChecked() && m_encrypt->isChecked());
    };
    connect(m_forget, &QCheckBox::toggled, this, syncPrivacy);
    connect(m_encrypt, &QCheckBox::toggled, this, syncPrivacy);
    connect(m_changePw, &QPushButton::clicked, this, [this] { m_changePasswordRequested = true; accept(); });
    syncPrivacy();
    v->addWidget(priv);

    auto *upd = new QGroupBox(tr("Updates"), this);
    auto *uv = new QVBoxLayout(upd);
    const UpdateSettings saved = UpdateSettings::load();
    const PackageKind pkg = detectPackage();
    m_checkDaily = new QCheckBox(tr("Check for updates once a day and tell me"), upd);
    m_checkDaily->setChecked(saved.checkDaily);
    m_autoInstall = new QCheckBox(tr("Always install updates automatically (download in the background, install when USearch closes)"), upd);
    m_autoInstall->setChecked(saved.autoInstall);
    m_autoInstall->setEnabled(pkg.canInstall());
    auto *srcRow = new QHBoxLayout;
    m_updateSource = new QLineEdit(saved.source, upd);
    m_updateSource->setPlaceholderText(defaultUpdateSource());
    m_updateSource->setToolTip(tr("Releases API that returns a JSON list (Forgejo/Gitea or GitHub). Empty = built-in."));
    srcRow->addWidget(new QLabel(tr("Source:"), upd));
    srcRow->addWidget(m_updateSource, 1);
    auto *copy = new QLabel(tr("This copy: USearch %1 · %2. Downloads are checked against the release's SHA256SUMS.txt.")
                                .arg(currentVersion(), pkg.describe()),
                            upd);
    copy->setWordWrap(true);
    uv->addWidget(m_checkDaily);
    uv->addWidget(m_autoInstall);
    uv->addLayout(srcRow);
    uv->addWidget(copy);
    v->addWidget(upd);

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
    resize(640, 640);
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

UpdateSettings SettingsDialog::updates() const
{
    UpdateSettings u;
    u.checkDaily = m_checkDaily->isChecked();
    u.autoInstall = m_autoInstall->isChecked();
    u.source = m_updateSource->text().trimmed();
    return u;
}

PrivacyConfig SettingsDialog::privacy() const
{
    PrivacyConfig p = m_privacy;
    p.forgetOnRestart = m_forget->isChecked();
    p.encrypt = m_encrypt->isChecked() && !p.forgetOnRestart;
    p.kdfStrength = m_strength->currentData().toInt();
    return p;
}

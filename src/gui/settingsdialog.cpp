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
#include <QScrollArea>
#include <QSpinBox>
#include <QTabWidget>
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

// A tab page that scrolls when the window is smaller than its contents.
static QWidget *scrollPage(QWidget *content, QWidget *parent)
{
    auto *area = new QScrollArea(parent);
    area->setWidget(content);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    return area;
}

static QLabel *note(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setStyleSheet(QStringLiteral("color: palette(mid);"));
    return l;
}

QString SettingsDialog::memoryLimitLabel(int mib)
{
    return mib < 1024 ? tr("%1 MB").arg(mib) : tr("%1 GB").arg(mib / 1024);
}

SettingsDialog::SettingsDialog(const IndexConfig &c, const PrivacyConfig &p, const QString &status, QWidget *parent,
                               int memoryLimitMiB, const QString &memoryNow)
    : QDialog(parent)
    , m_privacy(p)
{
    setWindowTitle(tr("USearch settings"));
    auto *v = new QVBoxLayout(this);
    m_tabs = new QTabWidget(this);
    v->addWidget(m_tabs, 1);

    // ---- Locations: what is indexed
    auto *locPage = new QWidget;
    auto *lv = new QVBoxLayout(locPage);
    auto *rootsBox = new QGroupBox(tr("Folders and drives to index"), locPage);
    auto *rl = new QVBoxLayout(rootsBox);
    m_roots = new QListWidget(rootsBox);
    QStringList roots;
    for (const QString &r : c.roots)
        roots << QDir::toNativeSeparators(r);
    rl->addWidget(folderList(m_roots, roots, rootsBox));
    rl->addWidget(note(tr("To search only some of these, use the location button next to the search box."), rootsBox));
    lv->addWidget(rootsBox, 1);

    auto *exBox = new QGroupBox(tr("Exclude"), locPage);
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
    lv->addWidget(exBox, 1);
    m_tabs->addTab(scrollPage(locPage, m_tabs), tr("Locations"));

    // ---- Indexing & memory
    auto *idxPage = new QWidget;
    auto *iv = new QVBoxLayout(idxPage);
    auto *opt = new QGroupBox(tr("Updating"), idxPage);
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
    iv->addWidget(opt);

    auto *mem = new QGroupBox(tr("Memory"), idxPage);
    auto *mf = new QFormLayout(mem);
    m_memory = new QComboBox(mem);
    m_memory->setObjectName(QStringLiteral("memoryLimit"));
    for (int mib : memoryLimitChoicesMiB()) {
        QString label = memoryLimitLabel(mib);
        if (mib == kDefaultMemoryLimitMiB)
            label = tr("%1 (default)").arg(label);
        m_memory->addItem(label, mib);
    }
    const int memIdx = m_memory->findData(memoryLimitMiB);
    m_memory->setCurrentIndex(memIdx >= 0 ? memIdx : m_memory->findData(kDefaultMemoryLimitMiB));
    mf->addRow(tr("Memory limit:"), m_memory);
    mf->addRow(note(tr("When the index needs more memory than this, USearch reads it straight from the index "
                       "file instead, and the system keeps only the parts in use in memory. Live updates keep "
                       "only what changed in memory until the next save. A full scan builds the new index in "
                       "memory, so it goes over the limit until the scan is saved. An encrypted or forgotten "
                       "index always stays in memory."),
                    mem));
    if (!memoryNow.isEmpty()) {
        auto *now = new QLabel(memoryNow, mem);
        now->setWordWrap(true);
        now->setObjectName(QStringLiteral("memoryNow"));
        mf->addRow(tr("Now:"), now);
    }
    iv->addWidget(mem);
    if (!status.isEmpty()) {
        auto *info = note(status, idxPage);
        info->setTextInteractionFlags(Qt::TextSelectableByMouse);
        iv->addWidget(info);
    }
    iv->addStretch(1);
    m_tabs->addTab(scrollPage(idxPage, m_tabs), tr("Indexing && memory"));

    // ---- Privacy
    auto *privPage = new QWidget;
    auto *pv = new QVBoxLayout(privPage);
    auto *keep = new QGroupBox(tr("Saved index"), privPage);
    auto *kv = new QVBoxLayout(keep);
    m_forget = new QCheckBox(tr("Don't save the index: start from scratch every time"), keep);
    m_forget->setToolTip(tr("The index lives only in memory and nothing is written to disk. "
                            "Any saved index is overwritten with zeros and deleted. Every start scans again."));
    m_forget->setChecked(p.forgetOnRestart);
    kv->addWidget(m_forget);
    m_encrypt = new QCheckBox(tr("Encrypt the saved index with a master password"), keep);
    m_encrypt->setToolTip(tr("Without the password (and key file, if you use one) nobody can read which files "
                             "you have. USearch asks for it when it starts."));
    m_encrypt->setChecked(p.encrypt);
    kv->addWidget(m_encrypt);

    auto *enc = new QWidget(keep);
    auto *encForm = new QFormLayout(enc);
    encForm->setContentsMargins(24, 0, 0, 0);
    m_cipher = new QComboBox(enc);
    m_cipher->setObjectName(QStringLiteral("cipher"));
    m_cipher->addItem(tr("XChaCha20-Poly1305 (256-bit)"), int(Cipher::XChaCha20));
    m_cipher->setItemData(0, tr("Fast on every computer. The default."), Qt::ToolTipRole);
    m_cipher->addItem(tr("AES-256"), int(Cipher::Aes256));
    m_cipher->setItemData(1, tr("The cipher most password managers and disk encryption use. Fast on processors "
                                "with AES instructions (nearly all from the last ten years)."),
                          Qt::ToolTipRole);
    m_cipher->setCurrentIndex(std::max(0, m_cipher->findData(p.cipher)));
    m_cipher->setToolTip(tr("How the file is encrypted. Both are strong; changing it re-encrypts the file "
                            "without asking for the password."));
    encForm->addRow(tr("Cipher:"), m_cipher);
    m_strength = new QComboBox(enc);
    m_strength->setObjectName(QStringLiteral("kdfStrength"));
    for (KdfStrength st : {KdfStrength::Fast, KdfStrength::Standard, KdfStrength::Strong}) {
        m_strength->addItem(kdfStrengthLabel(st), int(st));
        m_strength->setItemData(m_strength->count() - 1, kdfStrengthHint(st), Qt::ToolTipRole);
    }
    m_strength->setCurrentIndex(m_strength->findData(p.kdfStrength));
    m_strength->setToolTip(tr("How hard the password is to guess by brute force. Stronger uses more memory "
                              "and takes longer to unlock. Changing it asks for the password again."));
    m_changePw = new QPushButton(tr("Change master password…"), enc);
    auto *pwRow = new QHBoxLayout;
    pwRow->addWidget(m_strength);
    pwRow->addWidget(m_changePw);
    pwRow->addStretch(1);
    encForm->addRow(tr("Password strength:"), pwRow);
    encForm->addRow(note(tr("Your password (and key file) is turned into a 256-bit key with Argon2id; the "
                            "strength sets how much work that takes. Each part of the file also carries a "
                            "check, so a wrong password or a changed file is refused, never read."),
                         enc));
    kv->addWidget(enc);
    kv->addWidget(note(tr("Lock the index any time with File > Lock index (Ctrl+Shift+L)."), keep));
    pv->addWidget(keep);
    pv->addStretch(1);
    auto syncPrivacy = [this, enc] {
        m_encrypt->setEnabled(!m_forget->isChecked());
        enc->setEnabled(!m_forget->isChecked() && m_encrypt->isChecked());
    };
    connect(m_forget, &QCheckBox::toggled, this, syncPrivacy);
    connect(m_encrypt, &QCheckBox::toggled, this, syncPrivacy);
    connect(m_changePw, &QPushButton::clicked, this, [this] { m_changePasswordRequested = true; accept(); });
    syncPrivacy();
    m_tabs->addTab(scrollPage(privPage, m_tabs), tr("Privacy"));

    // ---- Updates
    auto *updPage = new QWidget;
    auto *uv0 = new QVBoxLayout(updPage);
    auto *upd = new QGroupBox(tr("Updates"), updPage);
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
    auto *copy = note(tr("This copy: USearch %1 · %2. Downloads are checked against the release's SHA256SUMS.txt.")
                          .arg(currentVersion(), pkg.describe()),
                      upd);
    uv->addWidget(m_checkDaily);
    uv->addWidget(m_autoInstall);
    uv->addLayout(srcRow);
    uv->addWidget(copy);
    uv0->addWidget(upd);
    uv0->addStretch(1);
    m_tabs->addTab(scrollPage(updPage, m_tabs), tr("Updates"));

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(bb);
    resize(600, 480);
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
    p.cipher = m_cipher->currentData().toInt();
    return p;
}

int SettingsDialog::memoryLimitMiB() const
{
    return m_memory->currentData().toInt();
}

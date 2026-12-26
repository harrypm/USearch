// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "updatedialog.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScreen>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextDocument>
#include <QVBoxLayout>

UpdateDialog::UpdateDialog(const us::ReleaseInfo &info, const QString &appName, const QString &currentVersion,
                           const QString &packageText, bool canInstall, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("%1 update").arg(appName));
    auto *v = new QVBoxLayout(this);
    v->setSpacing(10);

    // Header: icon, "<app> <version> is available", then this copy and the release date.
    auto *top = new QHBoxLayout;
    top->setSpacing(12);
    const QIcon appIcon = QApplication::windowIcon();
    if (!appIcon.isNull()) {
        auto *icon = new QLabel(this);
        icon->setPixmap(appIcon.pixmap(48, 48));
        icon->setAlignment(Qt::AlignTop);
        top->addWidget(icon);
    }
    auto *titles = new QVBoxLayout;
    titles->setSpacing(2);
    auto *title = new QLabel(tr("%1 %2 is available").arg(appName, info.version), this);
    QFont big = title->font();
    big.setPointSizeF(big.pointSizeF() * 1.35);
    big.setBold(true);
    title->setFont(big);
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    titles->addWidget(title);
    QString sub = canInstall ? tr("You have %1 (%2).").arg(currentVersion, packageText)
                             : tr("You have %1, a build that checks for updates but does not install them.")
                                   .arg(currentVersion);
    if (info.published.isValid())
        sub += QLatin1Char(' ')
            + tr("Released %1.").arg(QLocale().toString(info.published.toLocalTime().date(), QLocale::ShortFormat));
    auto *subtitle = new QLabel(sub, this);
    subtitle->setWordWrap(true);
    subtitle->setTextInteractionFlags(Qt::TextSelectableByMouse);
    titles->addWidget(subtitle);
    top->addLayout(titles, 1);
    v->addLayout(top);

    // Notes as markdown without HTML: "/media/<user>" stays text instead of opening a tag
    // that hides everything after it.
    m_notes = new QTextBrowser(this);
    m_notes->setOpenExternalLinks(true);
    m_notes->document()->setDocumentMargin(10);
    const QString notes = us::prepareReleaseNotes(info, canInstall);
    if (info.notes.trimmed().isEmpty())
        m_notes->setPlainText(tr("No release notes."));
    else
        m_notes->document()->setMarkdown(notes, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub
                                                                                | QTextDocument::MarkdownNoHTML));
    // Start at the top: the cursor is left at the end, and the view would open there.
    m_notes->moveCursor(QTextCursor::Start);
    v->addWidget(m_notes, 1);

    auto *bb = new QDialogButtonBox(this);
    QPushButton *install = nullptr;
    if (canInstall && !info.assetName.isEmpty())
        install = bb->addButton(tr("Install now"), QDialogButtonBox::AcceptRole);
    QPushButton *page = bb->addButton(tr("Open release page"), QDialogButtonBox::ActionRole);
    page->setEnabled(info.page.isValid());
    QPushButton *skip = bb->addButton(tr("Skip this version"), QDialogButtonBox::DestructiveRole);
    skip->setToolTip(tr("No reminders for %1. Help > Check for updates still shows it.").arg(info.version));
    QPushButton *later = bb->addButton(tr("Later"), QDialogButtonBox::RejectRole);
    // Enter picks the main action; Esc is Later.
    QPushButton *main = install ? install : (page->isEnabled() ? page : later);
    main->setDefault(true);
    main->setFocus();
    connect(bb, &QDialogButtonBox::clicked, this, [this, install, page, skip, later](QAbstractButton *b) {
        if (b == install)
            m_choice = Install;
        else if (b == page)
            m_choice = OpenPage;
        else if (b == skip)
            m_choice = Skip;
        else
            m_choice = Later;
        if (b == later)
            reject();
        else
            accept();
    });
    v->addWidget(bb);

    // Wide enough for the notes' lists, never taller than most of the screen.
    QSize size(680, 560);
    const QScreen *screen = parent ? parent->screen() : QGuiApplication::primaryScreen();
    if (screen)
        size = size.boundedTo(screen->availableGeometry().size() * 0.9);
    resize(size);
}

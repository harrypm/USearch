// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The "new version" window: app icon and title, this copy's version, the release notes
// (cleaned up by us::prepareReleaseNotes and shown as plain markdown, no HTML), and
// Install now / Open release page / Skip this version / Later.
#pragma once

#include "core/updater.h"

#include <QDialog>

class QTextBrowser;

class UpdateDialog : public QDialog {
    Q_OBJECT
public:
    enum Choice { Later, Install, OpenPage, Skip };

    // appName: e.g. "USearch". packageText: how this copy was installed ("Windows, installed").
    // canInstall: false for builds that only check (no Install now button).
    UpdateDialog(const us::ReleaseInfo &info, const QString &appName, const QString &currentVersion,
                 const QString &packageText, bool canInstall, QWidget *parent = nullptr);

    Choice choice() const { return m_choice; }
    QTextBrowser *notesView() const { return m_notes; } // tests

private:
    Choice m_choice = Later;
    QTextBrowser *m_notes = nullptr;
};

// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// "Open with": the apps the system recommends for a file, and the system's own chooser.
#pragma once

#include <QIcon>
#include <QList>
#include <QString>
#include <QStringList>

class QWidget;

namespace us {

struct OpenWithApp {
    QString name;  // shown in the menu
    QIcon icon;
    QString id;    // Windows: handler name; Linux: .desktop file; macOS: .app bundle path
    bool isDefault = false;
};

// Apps registered for path's type, the default one first. Empty when there are none.
QList<OpenWithApp> openWithApps(const QString &path);

// Opens paths with app. False with error set if it could not be started.
bool openWithApp(const OpenWithApp &app, const QStringList &paths, QString *error);

// The system's "choose an app" step for path (Windows: its Open With dialog; Linux and
// macOS: a list of every installed app, or any program). False with error set on failure;
// true also when the user cancels.
bool openWithOther(const QStringList &paths, QWidget *parent, QString *error);

// --- Linux .desktop handling, plain Qt so it can be tested on any system ---

struct DesktopApp {
    QString id;    // e.g. org.gnome.TextEditor.desktop
    QString file;  // full path of the .desktop file
    QString name;
    QString exec;
    QString icon;
    QStringList mimeTypes;
    bool terminal = false;
};

// Reads a .desktop file ([Desktop Entry] of Type=Application, not Hidden). Name is the
// localised one when there is one for the current locale.
bool readDesktopFile(const QString &file, const QString &id, DesktopApp *out);

// Every application in appDirs (…/share/applications), by desktop id; earlier
// directories win, as the XDG spec says.
QList<DesktopApp> allDesktopApps(const QStringList &appDirs);

// Apps for one of mimeTypes (most specific first): the user's and system's mimeapps.list
// (configDirs, then appDirs) for defaults, added and removed associations, then
// the apps' own MimeType lists. Default first (firstIsDefault says if there is one),
// no duplicates.
QList<DesktopApp> desktopAppsFor(const QStringList &mimeTypes, const QStringList &appDirs,
                                 const QStringList &configDirs, bool *firstIsDefault = nullptr);

// The command for exec (a .desktop Exec value) with paths filled in: one command per
// file when the app takes a single file (%f, %u), else one for all.
QList<QStringList> desktopCommands(const DesktopApp &app, const QStringList &paths);

// The environment for programs started from USearch: inside an AppImage, the bundle's
// own entries are taken out of LD_LIBRARY_PATH, QT_PLUGIN_PATH and the like.
QStringList launchEnvironment();

} // namespace us

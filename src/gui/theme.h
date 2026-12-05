// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QString>

class QWidget;

enum class Theme { System, Light, Dark };

Theme themeFromString(const QString &s);
QString themeToString(Theme t);
Theme savedTheme();          // QSettings "ui/theme", Dark when not set
void saveTheme(Theme t);
// Applies the theme to the whole app (Fusion + palette, dark title bars on Windows).
void applyTheme(Theme t);
Theme currentTheme();
// Matches a top-level window's title bar to the theme (Windows 10/11).
void applyTitleBar(QWidget *w);

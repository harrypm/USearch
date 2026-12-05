// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "theme.h"

#include <QApplication>
#include <QPalette>
#include <QSettings>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QWidget>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

namespace {

Theme g_theme = Theme::System;
bool g_captured = false;
QString g_systemStyle;
QPalette g_systemPalette;

QPalette darkPalette()
{
    QPalette p;
    const QColor window(0x2b, 0x2b, 0x2b);
    const QColor base(0x1e, 0x1e, 0x1e);
    const QColor text(0xe6, 0xe6, 0xe6);
    const QColor disabled(0x7f, 0x7f, 0x7f);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, QColor(0x26, 0x26, 0x26));
    p.setColor(QPalette::ToolTipBase, window);
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::PlaceholderText, disabled);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, QColor(0x33, 0x33, 0x33));
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, Qt::red);
    p.setColor(QPalette::Light, QColor(0x45, 0x45, 0x45));
    p.setColor(QPalette::Midlight, QColor(0x3a, 0x3a, 0x3a));
    p.setColor(QPalette::Mid, QColor(0x80, 0x80, 0x80));
    p.setColor(QPalette::Dark, QColor(0x18, 0x18, 0x18));
    p.setColor(QPalette::Shadow, Qt::black);
    p.setColor(QPalette::Highlight, QColor(0x2f, 0x65, 0xca));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, QColor(0x5a, 0xa0, 0xff));
    p.setColor(QPalette::LinkVisited, QColor(0xa0, 0x80, 0xff));
    for (QPalette::ColorRole r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, r, disabled);
    p.setColor(QPalette::Disabled, QPalette::Highlight, QColor(0x50, 0x50, 0x50));
    return p;
}

} // namespace

Theme themeFromString(const QString &s)
{
    if (s == QLatin1String("light"))
        return Theme::Light;
    if (s == QLatin1String("system"))
        return Theme::System;
    return Theme::Dark;
}

QString themeToString(Theme t)
{
    switch (t) {
    case Theme::Light:
        return QStringLiteral("light");
    case Theme::System:
        return QStringLiteral("system");
    case Theme::Dark:
        break;
    }
    return QStringLiteral("dark");
}

Theme savedTheme()
{
    return themeFromString(QSettings().value(QStringLiteral("ui/theme"), QStringLiteral("dark")).toString());
}

void saveTheme(Theme t)
{
    QSettings().setValue(QStringLiteral("ui/theme"), themeToString(t));
}

Theme currentTheme()
{
    return g_theme;
}

void applyTheme(Theme t)
{
    if (!g_captured) {
        g_captured = true;
        g_systemStyle = QApplication::style()->name();
        g_systemPalette = QApplication::palette();
    }
    g_theme = t;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QGuiApplication::styleHints()->setColorScheme(t == Theme::Dark ? Qt::ColorScheme::Dark
                                                   : t == Theme::Light ? Qt::ColorScheme::Light
                                                                       : Qt::ColorScheme::Unknown);
#endif
    if (t == Theme::System) {
        QApplication::setStyle(QStyleFactory::create(g_systemStyle));
        QApplication::setPalette(g_systemPalette);
    } else {
        QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
        QApplication::setPalette(t == Theme::Dark ? darkPalette() : QApplication::style()->standardPalette());
    }
    for (QWidget *w : QApplication::topLevelWidgets())
        applyTitleBar(w);
}

void applyTitleBar(QWidget *w)
{
#ifdef _WIN32
    if (!w || !w->isWindow() || !w->testAttribute(Qt::WA_WState_Created))
        return;
    BOOL dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    // 20 = DWMWA_USE_IMMERSIVE_DARK_MODE (Windows 10 2004+ / 11), 19 on older Windows 10.
    const HWND hwnd = reinterpret_cast<HWND>(w->winId());
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark))))
        DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
#else
    (void)w;
#endif
}

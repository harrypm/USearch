// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "elevate.h"

#include <QCoreApplication>
#include <QDir>
#include <QSettings>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

bool relaunchElevated(const QStringList &args)
{
#ifdef _WIN32
    QString params;
    for (const QString &a : args) {
        QString q = a;
        q.replace(QLatin1String("\""), QLatin1String("\\\""));
        params += QLatin1Char('"') + q + QLatin1String("\" ");
    }
    const std::wstring exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString();
    const std::wstring p = params.trimmed().toStdWString();
    const std::wstring dir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath()).toStdWString();
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = p.c_str();
    sei.lpDirectory = dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
#else
    (void)args;
    return false;
#endif
}

bool alwaysRunAsAdmin()
{
    return QSettings().value(QStringLiteral("ui/alwaysAdmin"), false).toBool();
}

void setAlwaysRunAsAdmin(bool on)
{
    QSettings().setValue(QStringLiteral("ui/alwaysAdmin"), on);
}

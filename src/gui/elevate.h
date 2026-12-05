// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QStringList>

// Windows: starts this program again with administrator rights (UAC prompt).
// Returns false if it could not start (e.g. the user said no). Always false elsewhere.
bool relaunchElevated(const QStringList &args);
// Windows: the "always run as administrator" setting (WizTree style).
bool alwaysRunAsAdmin();
void setAlwaysRunAsAdmin(bool on);

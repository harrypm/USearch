// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <string>

namespace us {

#ifdef _WIN32
std::wstring toWide(const std::string &utf8);
std::string fromWide(const wchar_t *w, int len = -1);
// "\\?\C:\..." or "\\?\UNC\server\share\..." so long paths work.
std::wstring toLongWidePath(const std::string &path);
// "C:\" style root of a whole drive.
bool isDriveRoot(const std::string &path);
#endif

// True when running with administrator / root rights.
bool isElevated();

} // namespace us

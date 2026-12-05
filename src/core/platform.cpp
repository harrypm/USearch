// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace us {

#ifdef _WIN32

std::wstring toWide(const std::string &s)
{
    if (s.empty())
        return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string fromWide(const wchar_t *w, int len)
{
    if (len < 0)
        len = int(wcslen(w));
    if (len == 0)
        return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, len, s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring toLongWidePath(const std::string &path)
{
    if (path.rfind("\\\\?\\", 0) == 0)
        return toWide(path);
    if (path.rfind("\\\\", 0) == 0)
        return L"\\\\?\\UNC\\" + toWide(path.substr(2));
    return L"\\\\?\\" + toWide(path);
}

bool isDriveRoot(const std::string &p)
{
    return p.size() == 3 && p[1] == ':' && p[2] == '\\'
        && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z'));
}

bool isElevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION e{};
    DWORD len = 0;
    const bool ok = GetTokenInformation(token, TokenElevation, &e, sizeof(e), &len);
    CloseHandle(token);
    return ok && e.TokenIsElevated;
}

#else

bool isElevated()
{
    return geteuid() == 0;
}

#endif

} // namespace us

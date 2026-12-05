// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef _WIN32

#include "platform.h"
#include "watcher.h"

#include <windows.h>
#include <winioctl.h>

#include <atomic>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>

namespace us {

namespace {

// Version 0 layouts, declared here because MinGW and MSVC name them differently.
struct UsnJournalDataV0 {
    DWORDLONG UsnJournalID;
    USN FirstUsn;
    USN NextUsn;
    USN LowestValidUsn;
    USN MaxUsn;
    DWORDLONG MaximumSize;
    DWORDLONG AllocationDelta;
};
struct ReadUsnJournalDataV0 {
    USN StartUsn;
    DWORD ReasonMask;
    DWORD ReturnOnlyOnClose;
    DWORDLONG Timeout;
    DWORDLONG BytesToWaitFor;
    DWORDLONG UsnJournalID;
};

struct UsnRecordV2 {
    DWORD RecordLength;
    WORD MajorVersion;
    WORD MinorVersion;
    DWORDLONG FileReferenceNumber;
    DWORDLONG ParentFileReferenceNumber;
    USN Usn;
    LARGE_INTEGER TimeStamp;
    DWORD Reason;
    DWORD SourceInfo;
    DWORD SecurityId;
    DWORD FileAttributes;
    WORD FileNameLength;
    WORD FileNameOffset;
    WCHAR FileName[1];
};

std::string parentOf(const std::string &p)
{
    const size_t s = p.find_last_of('\\');
    if (s == std::string::npos)
        return p;
    if (s == 2 && p.size() > 1 && p[1] == ':')
        return p.substr(0, 3); // "C:\"
    return p.substr(0, s);
}

class WinWatcher : public Watcher {
public:
    explicit WinWatcher(Callback cb)
        : m_cb(std::move(cb))
    {
    }
    ~WinWatcher() override { stop(); }

    void start(const std::vector<std::string> &roots, const std::vector<std::string> &journalRoots,
               IndexPtr) override
    {
        stop();
        m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_notes.clear();
        for (const std::string &r : roots) {
            bool journal = false;
            for (const std::string &j : journalRoots)
                journal = journal || j == r;
            if (journal) {
                HANDLE vol = openVolume(r);
                UsnJournalDataV0 jd{};
                DWORD got = 0;
                if (vol != INVALID_HANDLE_VALUE
                    && DeviceIoControl(vol, FSCTL_QUERY_USN_JOURNAL, nullptr, 0, &jd, sizeof(jd),
                                       &got, nullptr)) {
                    addNote(r + " NTFS change journal");
                    m_threads.emplace_back([this, r, vol, jd] { runJournal(r, vol, jd); });
                    continue;
                }
                if (vol != INVALID_HANDLE_VALUE)
                    CloseHandle(vol);
            }
            HANDLE dir = CreateFileW(toLongWidePath(r).c_str(), FILE_LIST_DIRECTORY,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr, OPEN_EXISTING,
                                     FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
            if (dir == INVALID_HANDLE_VALUE) {
                addNote(r + " not watched");
                continue;
            }
            addNote(r + " folder notifications");
            m_threads.emplace_back([this, r, dir] { runDirectory(r, dir); });
        }
    }

    void stop() override
    {
        if (m_stopEvent) {
            SetEvent(m_stopEvent);
            for (std::thread &t : m_threads)
                t.join();
            m_threads.clear();
            CloseHandle(m_stopEvent);
            m_stopEvent = nullptr;
        }
    }

    std::string describe() const override
    {
        std::lock_guard<std::mutex> l(m_noteMutex);
        std::string s;
        for (const std::string &n : m_notes)
            s += (s.empty() ? "" : "; ") + n;
        return s;
    }

private:
    void addNote(const std::string &n)
    {
        std::lock_guard<std::mutex> l(m_noteMutex);
        m_notes.push_back(n);
    }

    static HANDLE openVolume(const std::string &root)
    {
        const std::wstring dev = L"\\\\.\\" + toWide(root.substr(0, 2));
        return CreateFileW(dev.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    }

    void runDirectory(const std::string root, HANDLE dir)
    {
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        alignas(DWORD) static thread_local char buf[64 * 1024];
        const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME
            | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE;
        for (;;) {
            ResetEvent(ov.hEvent);
            if (!ReadDirectoryChangesW(dir, buf, sizeof(buf), TRUE, filter, nullptr, &ov, nullptr))
                break;
            HANDLE waits[2] = {ov.hEvent, m_stopEvent};
            const DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (w != WAIT_OBJECT_0) {
                CancelIoEx(dir, &ov);
                DWORD dummy;
                GetOverlappedResult(dir, &ov, &dummy, TRUE);
                break;
            }
            DWORD bytes = 0;
            if (!GetOverlappedResult(dir, &ov, &bytes, FALSE))
                break;
            std::set<std::pair<std::string, bool>> changed;
            if (bytes == 0) {
                changed.insert({root, true}); // buffer overflow: re-read everything
            } else {
                for (DWORD off = 0;;) {
                    auto *fn = reinterpret_cast<FILE_NOTIFY_INFORMATION *>(buf + off);
                    const std::string rel = fromWide(fn->FileName, int(fn->FileNameLength / 2));
                    changed.insert({parentOf(joinPath(root, rel)), false});
                    if (!fn->NextEntryOffset)
                        break;
                    off += fn->NextEntryOffset;
                }
            }
            std::vector<RefreshRequest> reqs;
            for (const auto &c : changed)
                reqs.push_back({c.first, c.second});
            m_cb(std::move(reqs));
        }
        CloseHandle(ov.hEvent);
        CloseHandle(dir);
    }

    void runJournal(const std::string root, HANDLE vol, UsnJournalDataV0 jd)
    {
        std::unordered_map<DWORDLONG, std::string> cache;
        USN next = jd.NextUsn;
        alignas(8) static thread_local char buf[64 * 1024];
        while (WaitForSingleObject(m_stopEvent, 500) == WAIT_TIMEOUT) {
            std::set<std::pair<std::string, bool>> changed;
            for (int rounds = 0; rounds < 64; ++rounds) {
                ReadUsnJournalDataV0 rd{};
                rd.StartUsn = next;
                rd.ReasonMask = 0xFFFFFFFF;
                rd.UsnJournalID = jd.UsnJournalID;
                DWORD got = 0;
                if (!DeviceIoControl(vol, FSCTL_READ_USN_JOURNAL, &rd, sizeof(rd), buf, sizeof(buf),
                                     &got, nullptr)) {
                    const DWORD e = GetLastError();
                    if (e == ERROR_JOURNAL_ENTRY_DELETED || e == ERROR_JOURNAL_DELETE_IN_PROGRESS
                        || e == ERROR_JOURNAL_NOT_ACTIVE) {
                        // Lost track: re-read the whole drive.
                        changed.insert({root, true});
                        UsnJournalDataV0 j2{};
                        DWORD g2 = 0;
                        if (DeviceIoControl(vol, FSCTL_QUERY_USN_JOURNAL, nullptr, 0, &j2,
                                            sizeof(j2), &g2, nullptr)) {
                            jd = j2;
                            next = j2.NextUsn;
                        }
                    }
                    break;
                }
                if (got <= sizeof(USN))
                    break;
                next = *reinterpret_cast<USN *>(buf);
                for (DWORD off = sizeof(USN); off + sizeof(UsnRecordV2) <= got;) {
                    auto *r = reinterpret_cast<UsnRecordV2 *>(buf + off);
                    if (r->RecordLength == 0)
                        break;
                    if (r->MajorVersion == 2) {
                        const bool isDir = r->FileAttributes & FILE_ATTRIBUTE_DIRECTORY;
                        if (isDir && (r->Reason & (USN_REASON_RENAME_OLD_NAME | USN_REASON_RENAME_NEW_NAME
                                                   | USN_REASON_FILE_DELETE)))
                            cache.clear();
                        const std::string p = pathOf(vol, r->ParentFileReferenceNumber, cache);
                        if (!p.empty())
                            changed.insert({p, false});
                    }
                    off += r->RecordLength;
                }
            }
            if (!changed.empty()) {
                std::vector<RefreshRequest> reqs;
                for (const auto &c : changed)
                    reqs.push_back({c.first, c.second});
                m_cb(std::move(reqs));
            }
        }
        CloseHandle(vol);
    }

    static std::string pathOf(HANDLE vol, DWORDLONG frn, std::unordered_map<DWORDLONG, std::string> &cache)
    {
        auto it = cache.find(frn);
        if (it != cache.end())
            return it->second;
        FILE_ID_DESCRIPTOR d{};
        d.dwSize = sizeof(d);
        d.Type = FileIdType;
        d.FileId.QuadPart = LONGLONG(frn);
        HANDLE h = OpenFileById(vol, &d, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, FILE_FLAG_BACKUP_SEMANTICS);
        std::string out;
        if (h != INVALID_HANDLE_VALUE) {
            wchar_t w[4096];
            const DWORD n = GetFinalPathNameByHandleW(h, w, 4096, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
            CloseHandle(h);
            if (n > 0 && n < 4096) {
                out = fromWide(w, int(n));
                if (out.rfind("\\\\?\\UNC\\", 0) == 0)
                    out = "\\\\" + out.substr(8);
                else if (out.rfind("\\\\?\\", 0) == 0)
                    out = out.substr(4);
                if (out.size() == 2 && out[1] == ':')
                    out += '\\';
            }
        }
        if (cache.size() > 100000)
            cache.clear();
        cache[frn] = out;
        return out;
    }

    Callback m_cb;
    HANDLE m_stopEvent = nullptr;
    std::vector<std::thread> m_threads;
    mutable std::mutex m_noteMutex;
    std::vector<std::string> m_notes;
};

} // namespace

std::unique_ptr<Watcher> Watcher::create(Callback cb)
{
    return std::make_unique<WinWatcher>(std::move(cb));
}

} // namespace us

#endif

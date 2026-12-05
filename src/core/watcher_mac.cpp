// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef __APPLE__

#include "watcher.h"

#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>

#include <climits>
#include <cstdlib>
#include <mutex>
#include <set>

namespace us {

namespace {

class FsEventsWatcher : public Watcher {
public:
    explicit FsEventsWatcher(Callback cb)
        : m_cb(std::move(cb))
    {
    }
    ~FsEventsWatcher() override { stop(); }

    void start(const std::vector<std::string> &roots, const std::vector<std::string> &,
               IndexPtr) override
    {
        stop();
        m_map.clear();
        CFMutableArrayRef paths = CFArrayCreateMutable(nullptr, 0, &kCFTypeArrayCallBacks);
        for (const std::string &r : roots) {
            char real[PATH_MAX];
            std::string rp = realpath(r.c_str(), real) ? std::string(real) : r;
            m_map.push_back({rp, r});
            CFStringRef s = CFStringCreateWithCString(nullptr, rp.c_str(), kCFStringEncodingUTF8);
            CFArrayAppendValue(paths, s);
            CFRelease(s);
        }
        FSEventStreamContext ctx{0, this, nullptr, nullptr, nullptr};
        m_stream = FSEventStreamCreate(nullptr, &FsEventsWatcher::callback, &ctx, paths,
                                       kFSEventStreamEventIdSinceNow, 0.3,
                                       kFSEventStreamCreateFlagNoDefer
                                           | kFSEventStreamCreateFlagWatchRoot);
        CFRelease(paths);
        if (!m_stream)
            return;
        m_queue = dispatch_queue_create("usearch.fsevents", DISPATCH_QUEUE_SERIAL);
        FSEventStreamSetDispatchQueue(m_stream, m_queue);
        FSEventStreamStart(m_stream);
    }

    void stop() override
    {
        if (m_stream) {
            FSEventStreamStop(m_stream);
            FSEventStreamInvalidate(m_stream);
            FSEventStreamRelease(m_stream);
            m_stream = nullptr;
        }
        if (m_queue) {
            dispatch_sync(m_queue, ^{});
            dispatch_release(m_queue);
            m_queue = nullptr;
        }
    }

    std::string describe() const override
    {
        return m_stream ? "FSEvents, " + std::to_string(m_map.size()) + " roots" : "not watching";
    }

private:
    static void callback(ConstFSEventStreamRef, void *info, size_t n, void *eventPaths,
                         const FSEventStreamEventFlags flags[], const FSEventStreamEventId[])
    {
        auto *self = static_cast<FsEventsWatcher *>(info);
        char **paths = static_cast<char **>(eventPaths);
        std::set<std::pair<std::string, bool>> changed;
        for (size_t i = 0; i < n; ++i) {
            std::string p = toNfc(paths[i]); // index names are NFC
            while (p.size() > 1 && p.back() == '/')
                p.pop_back();
            // Map the real path (/private/var/...) back to the root as configured (/var/...).
            for (const auto &m : self->m_map) {
                if (p.compare(0, m.first.size(), m.first) == 0
                    && (p.size() == m.first.size() || p[m.first.size()] == '/')) {
                    p = m.second + p.substr(m.first.size());
                    break;
                }
            }
            const bool recursive = flags[i]
                & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagRootChanged);
            changed.insert({p, recursive});
        }
        std::vector<RefreshRequest> reqs;
        for (const auto &c : changed)
            reqs.push_back({c.first, c.second});
        self->m_cb(std::move(reqs));
    }

    Callback m_cb;
    FSEventStreamRef m_stream = nullptr;
    dispatch_queue_t m_queue = nullptr;
    std::vector<std::pair<std::string, std::string>> m_map;
};

} // namespace

std::unique_ptr<Watcher> Watcher::create(Callback cb)
{
    return std::make_unique<FsEventsWatcher>(std::move(cb));
}

} // namespace us

#endif

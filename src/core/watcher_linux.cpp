// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#if defined(__linux__)

#include "scanner.h"
#include "watcher.h"

#include <atomic>
#include <cerrno>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <unistd.h>

namespace us {

namespace {

constexpr uint32_t kMask = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE
    | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF | IN_DONT_FOLLOW | IN_ONLYDIR | IN_EXCL_UNLINK;

class InotifyWatcher : public Watcher {
public:
    explicit InotifyWatcher(Callback cb)
        : m_cb(std::move(cb))
    {
    }
    ~InotifyWatcher() override { stop(); }

    void start(const std::vector<std::string> &roots, const std::vector<std::string> &,
               IndexPtr index) override
    {
        stop();
        m_roots = roots;
        m_failed = 0;
        m_ifd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        m_stopfd = eventfd(0, EFD_CLOEXEC);
        if (m_ifd < 0 || m_stopfd < 0) {
            setNote("inotify unavailable");
            return;
        }
        // Moved in: the thread must not keep an old index alive once its watches are set.
        m_thread = std::thread([this, index]() mutable { run(std::move(index)); });
    }

    void stop() override
    {
        if (m_thread.joinable()) {
            uint64_t one = 1;
            (void)!write(m_stopfd, &one, sizeof(one));
            m_thread.join();
        }
        if (m_ifd >= 0)
            close(m_ifd);
        if (m_stopfd >= 0)
            close(m_stopfd);
        m_ifd = m_stopfd = -1;
        m_paths.clear();
    }

    std::string describe() const override
    {
        std::lock_guard<std::mutex> l(m_noteMutex);
        return m_note;
    }

private:
    void setNote(const std::string &s)
    {
        std::lock_guard<std::mutex> l(m_noteMutex);
        m_note = s;
    }

    void addWatch(const std::string &path)
    {
        const int wd = inotify_add_watch(m_ifd, path.c_str(), kMask);
        if (wd >= 0) {
            m_paths[wd] = path;
        } else if (errno == ENOSPC) {
            ++m_failed;
        }
    }

    void addTree(const std::string &path)
    {
        std::vector<std::string> stack{path};
        std::vector<FsItem> items;
        while (!stack.empty()) {
            std::string p = std::move(stack.back());
            stack.pop_back();
            addWatch(p);
            items.clear();
            Scanner::listDir(p, items);
            for (const FsItem &it : items) {
                if (it.dir && !it.link)
                    stack.push_back(joinPath(p, it.name));
            }
        }
    }

    void updateNote()
    {
        std::string s = "inotify, " + std::to_string(m_paths.size()) + " folders";
        if (m_failed)
            s += " (" + std::to_string(m_failed)
                + " not watched: raise fs.inotify.max_user_watches)";
        setNote(s);
    }

    void run(IndexPtr index)
    {
        if (index) {
            for (uint32_t i = 0; i < index->size(); ++i) {
                if (index->isDir(i) && !index->isDeleted(i))
                    addWatch(index->path(i));
            }
        }
        index.reset(); // only the folder list was needed
        updateNote();
        // Drives mounted or unmounted inside an indexed folder (a USB drive appearing in
        // /media/<user>) change no folder inotify can see: the kernel flags the mount
        // table instead (POLLPRI on /proc/self/mountinfo).
        const int mfd = open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
        std::vector<std::string> mountList = mountPoints();
        std::set<std::string> mounts(mountList.begin(), mountList.end());
        alignas(struct inotify_event) char buf[64 * 1024];
        for (;;) {
            struct pollfd fds[3] = {{m_ifd, POLLIN, 0}, {m_stopfd, POLLIN, 0}, {mfd, POLLPRI, 0}};
            if (poll(fds, mfd >= 0 ? 3 : 2, -1) < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            if (fds[1].revents)
                break;
            std::set<std::pair<std::string, bool>> changed;
            if (mfd >= 0 && (fds[2].revents & (POLLPRI | POLLERR))) {
                mountList = mountPoints();
                std::set<std::string> now(mountList.begin(), mountList.end());
                for (const std::set<std::string> *a : {&now, &mounts}) {
                    const std::set<std::string> &b = a == &now ? mounts : now;
                    for (const std::string &m : *a) {
                        if (b.count(m))
                            continue; // still there
                        const bool added = a == &now;
                        for (const std::string &r : m_roots) {
                            if (m == r || isInsidePath(m, r)) {
                                // The drive's folder: everything below it changed.
                                if (added)
                                    addTree(m);
                                changed.insert({m, true});
                            } else if (isInsidePath(r, m)) {
                                // A root inside the drive (e.g. /media/me/USB/Photos).
                                if (added)
                                    addTree(r);
                                changed.insert({r, true});
                            }
                        }
                    }
                }
                mounts = std::move(now);
            }
            for (;;) {
                const ssize_t len = read(m_ifd, buf, sizeof(buf));
                if (len <= 0)
                    break;
                for (char *p = buf; p < buf + len;) {
                    auto *ev = reinterpret_cast<struct inotify_event *>(p);
                    p += sizeof(struct inotify_event) + ev->len;
                    if (ev->mask & IN_Q_OVERFLOW) {
                        for (const std::string &r : m_roots)
                            changed.insert({r, true});
                        continue;
                    }
                    auto it = m_paths.find(ev->wd);
                    if (it == m_paths.end())
                        continue;
                    const std::string dir = it->second;
                    if (ev->mask & IN_IGNORED) {
                        m_paths.erase(it);
                        continue;
                    }
                    if (ev->mask & (IN_DELETE_SELF | IN_MOVE_SELF))
                        continue; // the parent reports it too
                    if ((ev->mask & (IN_CREATE | IN_MOVED_TO)) && (ev->mask & IN_ISDIR) && ev->len)
                        addTree(joinPath(dir, ev->name));
                    changed.insert({dir, false});
                }
            }
            updateNote();
            if (!changed.empty()) {
                std::vector<RefreshRequest> reqs;
                for (const auto &c : changed)
                    reqs.push_back({c.first, c.second});
                m_cb(std::move(reqs));
            }
        }
        if (mfd >= 0)
            close(mfd);
    }

    Callback m_cb;
    std::vector<std::string> m_roots;
    std::thread m_thread;
    int m_ifd = -1;
    int m_stopfd = -1;
    std::unordered_map<int, std::string> m_paths;
    size_t m_failed = 0;
    mutable std::mutex m_noteMutex;
    std::string m_note = "inotify";
};

} // namespace

std::unique_ptr<Watcher> Watcher::create(Callback cb)
{
    return std::make_unique<InotifyWatcher>(std::move(cb));
}

} // namespace us

#endif

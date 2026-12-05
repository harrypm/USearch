// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "index.h"
#include "update.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace us {

// Watches the indexed folders and reports which folders changed.
// The callback runs on a watcher thread.
class Watcher {
public:
    using Callback = std::function<void(std::vector<RefreshRequest>)>;
    virtual ~Watcher() = default;

    // roots: every indexed root. journalRoots: Windows drive roots that were read
    // from the NTFS master file table (watched through the USN change journal).
    // index: the current snapshot (inotify needs the folder list).
    virtual void start(const std::vector<std::string> &roots,
                       const std::vector<std::string> &journalRoots, IndexPtr index)
        = 0;
    virtual void stop() = 0;
    virtual std::string describe() const = 0;

    static std::unique_ptr<Watcher> create(Callback cb);
};

} // namespace us

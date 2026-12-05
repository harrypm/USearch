// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Platforms without a supported change API: rely on periodic rescans.
#include "watcher.h"

namespace us {

namespace {
class NullWatcher : public Watcher {
public:
    void start(const std::vector<std::string> &, const std::vector<std::string> &, IndexPtr) override {}
    void stop() override {}
    std::string describe() const override { return "not available on this system (use periodic rescan)"; }
};
} // namespace

std::unique_ptr<Watcher> Watcher::create(Callback)
{
    return std::make_unique<NullWatcher>();
}

} // namespace us

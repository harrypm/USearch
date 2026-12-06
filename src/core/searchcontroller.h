// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "indexmanager.h"
#include "query.h"
#include "search.h"

#include <QMetaType>
#include <QObject>
#include <QStringList>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace us {

using SearchResultPtr = std::shared_ptr<const SearchResult>;

// Runs searches on its own thread. Only the newest request matters: an older
// one still running is cancelled. The index is read from a snapshot, so a scan
// or update going on at the same time never blocks a search.
class SearchController : public QObject {
    Q_OBJECT
public:
    explicit SearchController(IndexManager *manager, QObject *parent = nullptr);
    ~SearchController() override;

    // Returns the request id that finished() will report.
    quint64 submit(const QString &text, const SearchOptions &opt, SortKey key, bool descending);
    // Pinned paths: matching ones are listed first. Takes effect from the next submit().
    void setPins(const QStringList &paths);
    // Only find entries inside these index roots (empty = everywhere). Takes effect
    // from the next submit(); indexing is not affected.
    void setLocations(const QStringList &roots);

signals:
    void finished(quint64 id, us::SearchResultPtr result, const QString &error);

private:
    void run();

    IndexManager *m_manager;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    bool m_quit = false;
    bool m_pending = false;
    QString m_text;
    SearchOptions m_opt;
    SortKey m_key = SortKey::Name;
    bool m_desc = false;
    std::vector<std::string> m_pins;
    uint64_t m_pinsGen = 0;
    // Pins resolved for one snapshot (search thread only).
    const Index *m_pinIndex = nullptr;
    std::weak_ptr<const Index> m_pinIndexAlive;
    uint64_t m_pinIdsGen = ~0ull;
    std::vector<uint32_t> m_pinIds;
    std::vector<std::string> m_pinPaths;
    std::vector<std::string> m_locs;
    uint64_t m_locsGen = 0;
    // Location filter built for one snapshot (search thread only).
    const Index *m_locIndex = nullptr;
    std::weak_ptr<const Index> m_locIndexAlive;
    uint64_t m_locBitsGen = ~0ull;
    std::vector<std::string> m_locPaths;
    std::vector<uint8_t> m_locBits;
    std::atomic<quint64> m_latest{0};
    std::thread m_thread;
};

} // namespace us

Q_DECLARE_METATYPE(us::SearchResultPtr)

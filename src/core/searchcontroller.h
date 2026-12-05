// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "indexmanager.h"
#include "query.h"
#include "search.h"

#include <QMetaType>
#include <QObject>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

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
    std::atomic<quint64> m_latest{0};
    std::thread m_thread;
};

} // namespace us

Q_DECLARE_METATYPE(us::SearchResultPtr)

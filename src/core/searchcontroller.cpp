// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "searchcontroller.h"

namespace us {

SearchController::SearchController(IndexManager *manager, QObject *parent)
    : QObject(parent)
    , m_manager(manager)
{
    qRegisterMetaType<us::SearchResultPtr>("us::SearchResultPtr");
    m_thread = std::thread([this] { run(); });
}

SearchController::~SearchController()
{
    {
        std::lock_guard<std::mutex> l(m_mutex);
        m_quit = true;
    }
    ++m_latest; // cancels a running search
    m_cv.notify_all();
    m_thread.join();
}

quint64 SearchController::submit(const QString &text, const SearchOptions &opt, SortKey key,
                                 bool descending)
{
    quint64 id;
    {
        std::lock_guard<std::mutex> l(m_mutex);
        id = ++m_latest;
        m_text = text;
        m_opt = opt;
        m_key = key;
        m_desc = descending;
        m_pending = true;
    }
    m_cv.notify_all();
    return id;
}

void SearchController::setPins(const QStringList &paths)
{
    std::lock_guard<std::mutex> l(m_mutex);
    m_pins.clear();
    for (const QString &p : paths)
        m_pins.push_back(p.toStdString());
    ++m_pinsGen;
}

void SearchController::setLocations(const QStringList &roots)
{
    std::lock_guard<std::mutex> l(m_mutex);
    m_locs.clear();
    for (const QString &r : roots)
        m_locs.push_back(r.toStdString());
    ++m_locsGen;
}

void SearchController::run()
{
    for (;;) {
        QString text;
        SearchOptions opt;
        SortKey key;
        bool desc;
        quint64 id;
        std::vector<std::string> pins;
        uint64_t pinsGen;
        std::vector<std::string> locs;
        uint64_t locsGen;
        {
            std::unique_lock<std::mutex> l(m_mutex);
            m_cv.wait(l, [this] { return m_quit || m_pending; });
            if (m_quit)
                return;
            m_pending = false;
            text = m_text;
            opt = m_opt;
            key = m_key;
            desc = m_desc;
            id = m_latest.load();
            pinsGen = m_pinsGen;
            if (pinsGen != m_pinIdsGen)
                pins = m_pins;
            locsGen = m_locsGen;
            if (locsGen != m_locBitsGen)
                locs = m_locs;
        }
        QString error;
        QueryPtr q = Query::parse(text, opt, &error);
        IndexPtr ix = m_manager->snapshot();
        // Resolve the pinned paths once per snapshot (and when the pins change).
        if (ix && (pinsGen != m_pinIdsGen || m_pinIndex != ix.get() || m_pinIndexAlive.expired())) {
            if (pinsGen != m_pinIdsGen) {
                m_pinPaths = std::move(pins);
                m_pinIdsGen = pinsGen;
            }
            m_pinIds = m_pinPaths.empty() ? std::vector<uint32_t>() : resolvePaths(*ix, m_pinPaths);
            m_pinIndex = ix.get();
            m_pinIndexAlive = ix;
        }
        // The location filter, built once per snapshot (and when the selection changes).
        if (ix && (locsGen != m_locBitsGen || m_locIndex != ix.get() || m_locIndexAlive.expired())) {
            if (locsGen != m_locBitsGen) {
                m_locPaths = std::move(locs);
                m_locBitsGen = locsGen;
            }
            m_locBits = m_locPaths.empty() ? std::vector<uint8_t>() : entriesUnder(*ix, m_locPaths);
            m_locIndex = ix.get();
            m_locIndexAlive = ix;
        }
        auto res = std::make_shared<SearchResult>(
            runSearch(ix, *q, key, desc, [this, id] { return m_latest.load(std::memory_order_relaxed) != id; },
                      0, &m_pinIds, m_locPaths.empty() ? nullptr : &m_locBits));
        if (res->cancelled)
            continue;
        emit finished(id, res, error);
    }
}

} // namespace us

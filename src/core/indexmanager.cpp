// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "indexmanager.h"

#include "database.h"
#include "platform.h"
#include "scanner.h"
#include "watcher.h"

#include <QDateTime>
#include <QFileInfo>
#include <QLocale>

#include <algorithm>

namespace us {

using Clock = std::chrono::steady_clock;

IndexManager::IndexManager(QObject *parent)
    : QObject(parent)
    , m_dbPath(defaultDatabasePath())
{
    m_lastSave = Clock::now();
    m_lastFull = Clock::now();
    m_watcher = Watcher::create([this](std::vector<RefreshRequest> r) { requestRefresh(std::move(r)); });
}

IndexManager::~IndexManager()
{
    {
        std::lock_guard<std::mutex> l(m_mutex);
        m_quit = true;
        m_cancel = true;
    }
    m_cv.notify_all();
    if (m_thread.joinable())
        m_thread.join();
    m_watcher->stop();
    saveIfDirty();
}

void IndexManager::setDatabasePath(const QString &path)
{
    m_dbPath = path;
    m_dbDir = path.isEmpty() ? std::string() : normalizePath(QFileInfo(path).absolutePath());
}

void IndexManager::start(const IndexConfig &config, bool loadSaved)
{
    if (m_dbDir.empty() && !m_dbPath.isEmpty())
        m_dbDir = normalizePath(QFileInfo(m_dbPath).absolutePath());
    {
        std::lock_guard<std::mutex> l(m_mutex);
        m_config = config;
        m_loadPending = loadSaved && !m_dbPath.isEmpty();
        m_fullPending = true;
        m_busy = true;
    }
    if (!m_thread.joinable())
        m_thread = std::thread([this] { run(); });
    m_cv.notify_all();
}

void IndexManager::setConfig(const IndexConfig &config)
{
    {
        std::lock_guard<std::mutex> l(m_mutex);
        m_config = config;
        ++m_configGen;
        m_cancel = true; // stop a scan with the old settings
        m_fullPending = true;
        m_busy = true;
    }
    m_cv.notify_all();
}

IndexConfig IndexManager::config() const
{
    std::lock_guard<std::mutex> l(m_mutex);
    return m_config;
}

void IndexManager::rescan()
{
    {
        std::lock_guard<std::mutex> l(m_mutex);
        m_fullPending = true;
        m_busy = true;
    }
    m_cv.notify_all();
}

void IndexManager::requestRefresh(std::vector<RefreshRequest> requests)
{
    if (!m_dbDir.empty()) {
        // Our own index file changing must not trigger an update.
        requests.erase(std::remove_if(requests.begin(), requests.end(),
                                      [this](const RefreshRequest &r) {
                                          return r.path == m_dbDir && !r.recursive;
                                      }),
                       requests.end());
    }
    if (requests.empty())
        return;
    {
        std::lock_guard<std::mutex> l(m_mutex);
        if (m_pendingRefresh.empty())
            m_refreshDue = Clock::now() + std::chrono::milliseconds(m_debounceMs);
        if (m_pendingRefresh.size() < 200000) {
            for (RefreshRequest &r : requests)
                m_pendingRefresh.push_back(std::move(r));
        }
        m_busy = true;
    }
    m_cv.notify_all();
}

IndexPtr IndexManager::snapshot() const
{
    std::lock_guard<std::mutex> l(m_mutex);
    return m_index;
}

QString IndexManager::statusText() const
{
    std::lock_guard<std::mutex> l(m_mutex);
    return m_status;
}

QString IndexManager::scanNotes() const
{
    std::lock_guard<std::mutex> l(m_mutex);
    return m_notes;
}

QString IndexManager::watcherText() const
{
    return QString::fromStdString(m_watcher->describe());
}

bool IndexManager::waitIdle(int timeoutMs)
{
    std::unique_lock<std::mutex> l(m_mutex);
    return m_cv.wait_for(l, std::chrono::milliseconds(timeoutMs), [this] {
        return !m_busy && !m_fullPending && !m_loadPending && m_pendingRefresh.empty();
    });
}

void IndexManager::publish(std::shared_ptr<Index> ix)
{
    {
        std::lock_guard<std::mutex> l(m_mutex);
        m_index = std::move(ix);
    }
    m_dirty = true;
    emit indexChanged();
}

void IndexManager::setState(State s, const QString &text)
{
    m_state = s;
    QString status = text;
    if (status.isEmpty()) {
        IndexPtr ix = snapshot();
        if (ix) {
            const QLocale loc;
            status = tr("%1 files, %2 folders · indexed %3")
                         .arg(loc.toString(qulonglong(ix->fileCount)),
                              loc.toString(qulonglong(ix->folderCount)),
                              QDateTime::fromMSecsSinceEpoch(ix->builtAtMs).toString(QStringLiteral("HH:mm:ss")));
        } else {
            status = tr("No index yet");
        }
    }
    {
        std::lock_guard<std::mutex> l(m_mutex);
        m_status = status;
    }
    emit statusChanged(status);
}

void IndexManager::restartWatcher(const std::vector<std::string> &journalRoots)
{
    const IndexConfig cfg = config();
    m_watcher->stop();
    if (cfg.watch)
        m_watcher->start(cfg.nativeRoots(), journalRoots, snapshot());
}

void IndexManager::saveIfDirty()
{
    const Persistence mode = m_persistence.load();
    if (m_dbPath.isEmpty() || mode == Persistence::None || !m_dirty.exchange(false))
        return;
    IndexPtr ix = snapshot();
    IndexConfig cfg = config();
    MasterKeyPtr key = masterKey();
    if (mode == Persistence::Encrypted && !key)
        return; // locked: keep the existing encrypted file as it is
    if (ix)
        saveIndex(*ix, m_dbPath, cfg.fingerprint(), nullptr,
                  mode == Persistence::Encrypted ? key.get() : nullptr);
    m_lastSave = Clock::now();
}

void IndexManager::setPersistence(Persistence p)
{
    m_persistence = p;
    if (p == Persistence::None)
        forgetSaved();
    else
        m_dirty = true; // rewrite in the new form at the next save
}

void IndexManager::setMasterKey(MasterKeyPtr key)
{
    std::lock_guard<std::mutex> l(m_mutex);
    m_key = std::move(key);
}

MasterKeyPtr IndexManager::masterKey() const
{
    std::lock_guard<std::mutex> l(m_mutex);
    return m_key;
}

void IndexManager::forgetSaved()
{
    if (!m_dbPath.isEmpty())
        shredFile(m_dbPath);
}

void IndexManager::lock()
{
    saveIfDirty();
    {
        std::lock_guard<std::mutex> l(m_mutex);
        m_cancel = true;
        m_fullPending = false;
        m_loadPending = false;
        m_pendingRefresh.clear();
    }
    waitIdle(60000);
    m_watcher->stop();
    {
        std::lock_guard<std::mutex> l(m_mutex);
        m_index.reset();
        m_key.reset();
        m_status = tr("Locked");
    }
    m_dirty = false;
    m_state = State::Locked;
    emit indexChanged();
    emit statusChanged(tr("Locked"));
}

void IndexManager::saveNow()
{
    saveIfDirty();
}

void IndexManager::run()
{
    std::unique_lock<std::mutex> lk(m_mutex);
    while (!m_quit) {
        const auto now = Clock::now();
        const bool refreshReady = !m_pendingRefresh.empty() && now >= m_refreshDue;
        const bool periodic = m_config.rescanMinutes > 0 && m_index
            && now - m_lastFull >= std::chrono::minutes(m_config.rescanMinutes);

        if (m_loadPending) {
            m_loadPending = false;
            const IndexConfig cfg = m_config;
            const MasterKeyPtr keyCopy = m_key;
            lk.unlock();
            setState(State::Loading, tr("Loading saved index…"));
            QString err;
            const MasterKeyPtr &key = keyCopy;
            std::shared_ptr<Index> ix;
            if (m_persistence.load() != Persistence::None)
                ix = loadIndex(m_dbPath, cfg.fingerprint(), &err, key.get());
            if (ix) {
                publish(std::move(ix));
                m_dirty = false;
            }
            lk.lock();
            continue;
        }

        if (m_fullPending || periodic) {
            m_fullPending = false;
            m_pendingRefresh.clear(); // the scan sees those changes anyway
            m_cancel = false;
            m_busy = true;
            const IndexConfig cfg = m_config;
            const uint64_t gen = m_configGen;
            lk.unlock();

            std::vector<std::string> journal;
#ifdef _WIN32
            if (cfg.useNtfsMft && isElevated()) {
                for (const std::string &r : cfg.nativeRoots()) {
                    if (isDriveRoot(r))
                        journal.push_back(r);
                }
            }
#endif
#ifndef __linux__
            // Watch first so changes made during the scan are not lost.
            restartWatcher(journal);
#endif
            setState(State::Scanning, tr("Scanning…"));
            auto lastEmit = Clock::now();
            Scanner sc(cfg, &m_cancel, [this, &lastEmit](size_t n, const std::string &where) {
                const auto t = Clock::now();
                if (t - lastEmit < std::chrono::milliseconds(150))
                    return;
                lastEmit = t;
                const QString w = QString::fromStdString(where);
                QString head = tr("Scanning: %1 entries").arg(QLocale().toString(qulonglong(n)));
                {
                    std::lock_guard<std::mutex> l(m_mutex);
                    if (!m_scanReady.isEmpty())
                        head += QStringLiteral(" (") + m_scanReady + QLatin1Char(')');
                    m_status = head;
                }
                emit progress(n, w);
                emit statusChanged(w.isEmpty() ? head : head + QStringLiteral(" · ") + w);
            });
            // Like Everything with a fresh database: each drive becomes searchable as
            // soon as it is scanned. A complete index (loaded or from the last scan)
            // stays in place instead until the new scan has finished.
            sc.setRootDone([this, gen](std::shared_ptr<Index> part, size_t done, size_t total) {
                {
                    std::lock_guard<std::mutex> l(m_mutex);
                    if (gen != m_configGen
                        || (m_index && (!m_index->partial || m_index->size() > part->size())))
                        return;
                    m_scanReady = tr("%1 of %2 locations searchable").arg(done).arg(total);
                    m_status = tr("Scanning: %1 entries (%2)")
                                   .arg(QLocale().toString(qulonglong(part->size())), m_scanReady);
                }
                publish(std::move(part));
                emit statusChanged(statusText());
            });
            std::shared_ptr<Index> ix = sc.scanAll();
            {
                std::lock_guard<std::mutex> l(m_mutex);
                m_scanReady.clear();
            }
            QString notes;
            for (const std::string &n : sc.notes())
                notes += QString::fromStdString(n) + QLatin1Char('\n');

            bool current;
            {
                std::lock_guard<std::mutex> l(m_mutex);
                current = gen == m_configGen;
                if (current)
                    m_notes = notes.trimmed();
            }
            if (ix && current) {
                publish(std::move(ix));
                m_lastFull = Clock::now();
#ifdef __linux__
                restartWatcher({});
#endif
                saveIfDirty();
            }
            setState(State::Idle, QString());
            lk.lock();
            continue;
        }

        if (refreshReady && m_index) {
            std::vector<RefreshRequest> reqs = std::move(m_pendingRefresh);
            m_pendingRefresh.clear();
            m_busy = true;
            const IndexConfig cfg = m_config;
            const uint64_t gen = m_configGen;
            IndexPtr base = m_index;
            lk.unlock();
            setState(State::Updating, tr("Updating %1 changed folders…").arg(reqs.size()));
            m_cancel = false;
            Scanner sc(cfg, &m_cancel);
            std::shared_ptr<Index> ix = applyRefresh(*base, reqs, sc);
            bool current;
            {
                std::lock_guard<std::mutex> l(m_mutex);
                current = gen == m_configGen && !m_fullPending;
            }
            if (ix && current)
                publish(std::move(ix));
            setState(State::Idle, QString());
            lk.lock();
            // Leave a gap so a busy disk cannot keep the worker rebuilding non-stop.
            if (!m_pendingRefresh.empty())
                m_refreshDue = std::max(m_refreshDue, Clock::now() + std::chrono::milliseconds(m_debounceMs));
            continue;
        }
        if (refreshReady && !m_index)
            m_pendingRefresh.clear();

        // Nothing to do right now.
        m_busy = false;
        m_cv.notify_all();
        if (m_dirty && Clock::now() - m_lastSave > std::chrono::minutes(5)) {
            lk.unlock();
            saveIfDirty();
            lk.lock();
            continue;
        }
        auto until = Clock::now() + std::chrono::seconds(30);
        if (!m_pendingRefresh.empty())
            until = std::min(until, m_refreshDue);
        m_cv.wait_until(lk, until);
        if (m_fullPending || m_loadPending || (!m_pendingRefresh.empty() && Clock::now() >= m_refreshDue))
            m_busy = true;
    }
    m_busy = false;
    m_cv.notify_all();
}

} // namespace us

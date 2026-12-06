// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Owns the live index. All scanning and updating happens on one background
// thread that builds a new snapshot and swaps it in. snapshot() only copies a
// shared pointer under a short lock, so searching never waits for a scan.
#pragma once

#include "config.h"
#include "crypto.h"
#include "index.h"
#include "update.h"

#include <QObject>
#include <QString>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace us {

class Watcher;

class IndexManager : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Loading, Scanning, Updating, Locked };
    // Plain: saved index file. Encrypted: saved only with a master key.
    // None: never saved; any saved file is shredded.
    enum class Persistence { Plain, Encrypted, None };

    explicit IndexManager(QObject *parent = nullptr);
    ~IndexManager() override;

    // Empty path = do not load or save an index file.
    void setDatabasePath(const QString &path);
    QString databasePath() const { return m_dbPath; }
    void setPersistence(Persistence p);
    Persistence persistence() const { return m_persistence.load(); }
    // Key for the encrypted index (null = locked: nothing is loaded or saved).
    void setMasterKey(MasterKeyPtr key);
    MasterKeyPtr masterKey() const;
    // Saves (if allowed), then drops the index from memory and stops watching.
    // start() again (after setMasterKey) to unlock.
    void lock();
    // Shreds the saved index file.
    void forgetSaved();
    // How long to gather change events before applying them (default 1000 ms).
    void setUpdateDelay(int ms) { m_debounceMs = ms; }
    // Cipher for the encrypted index file (rewritten at the next save).
    void setCipher(Cipher c);

    // Memory limit (MiB, 0 = none). When the index would take more memory than the
    // limit, a plain saved index is read in place from its file (memory-mapped), so
    // the system keeps only the parts in use in memory. Encrypted and forget-on-restart
    // indexes always stay in memory. Applied in the background.
    void setMemoryLimitMiB(int mib);
    int memoryLimitMiB() const { return m_limitMiB.load(); }
    // Memory USearch itself needs besides the index (counted against the limit).
    static constexpr uint64_t kOverheadBytes = 64ull << 20;
    struct MemoryInfo {
        uint64_t indexBytes = 0; // size of the index data
        bool onDisk = false;     // read in place from the index file
        uint64_t changeBytes = 0; // live-update changes held in memory until the next save
        bool canUseDisk = false; // a plain saved index (not encrypted, not forgotten)
    };
    MemoryInfo memoryInfo() const;

    // Loads the saved index (if it matches config), then rescans in the background.
    void start(const IndexConfig &config, bool loadSaved = true);
    // New settings: rescans in the background; the old index stays searchable.
    void setConfig(const IndexConfig &config);
    IndexConfig config() const;
    void rescan();
    // Thread-safe; watchers call this.
    void requestRefresh(std::vector<RefreshRequest> requests);

    IndexPtr snapshot() const;
    State state() const { return m_state.load(); }
    QString statusText() const;
    QString scanNotes() const;
    QString watcherText() const;
    // Blocks until the worker has nothing to do (tests, CLI).
    bool waitIdle(int timeoutMs);
    // Saves now if anything changed since the last save.
    void saveNow();

signals:
    void indexChanged();
    void statusChanged(const QString &text);
    void progress(qulonglong entries, const QString &where);

private:
    void run();
    void publish(std::shared_ptr<Index> ix);
    void setState(State s, const QString &text);
    void restartWatcher(const std::vector<std::string> &journalRoots);
    void saveIfDirty();
    // Reads the current index from its file or from memory, as the limit says.
    void applyMemoryLimit();
    // After a live update: saves early (disk) or compacts in memory when changes pile up.
    void compactIfNeeded();
    bool overLimit(uint64_t bytes) const;
    bool canUseDisk() const;

    QString m_dbPath;
    int m_debounceMs = 1000;

    mutable std::mutex m_mutex; // guards everything below up to m_quit
    std::condition_variable m_cv;
    IndexConfig m_config;
    IndexPtr m_index;
    bool m_fullPending = false;
    bool m_loadPending = false;
    std::vector<RefreshRequest> m_pendingRefresh;
    std::chrono::steady_clock::time_point m_refreshDue;
    bool m_busy = false;
    bool m_quit = false;
    QString m_status;
    QString m_notes;
    QString m_scanReady; // "2 of 6 locations searchable" while a first scan runs
    uint64_t m_configGen = 0;
    bool m_memoryCheck = false; // the limit changed: re-check in the background

    MasterKeyPtr m_key;
    std::atomic<Persistence> m_persistence{Persistence::Plain};
    std::atomic<Cipher> m_cipher{Cipher::XChaCha20};
    std::atomic<int> m_limitMiB{0};
    std::recursive_mutex m_saveMutex; // one save / memory switch at a time
    std::atomic<bool> m_cancel{false};
    std::atomic<State> m_state{State::Idle};
    std::atomic<bool> m_dirty{false};
    std::chrono::steady_clock::time_point m_lastSave;
    std::chrono::steady_clock::time_point m_lastFull;
    std::unique_ptr<Watcher> m_watcher;
    std::string m_dbDir;
    std::thread m_thread;
};

} // namespace us

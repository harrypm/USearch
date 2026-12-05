// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "duplicates.h"

#include "monocypher.h"

#include <QFile>
#include <QString>

#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <thread>

namespace us {

namespace {

constexpr qint64 kPrefix = 64 * 1024;
using Digest = std::array<uint8_t, 32>;

// Hashes up to `limit` bytes (all when limit < 0). False if the file cannot be read
// or its size changed since it was indexed.
bool hashFile(const std::string &path, int64_t expectSize, qint64 limit, Digest &out,
              ContentCheckProgress *progress, const std::atomic<bool> *cancel, uint64_t *read)
{
    QFile f(QString::fromStdString(path));
    if (!f.open(QIODevice::ReadOnly) || f.size() != expectSize)
        return false;
    crypto_blake2b_ctx ctx;
    crypto_blake2b_init(&ctx, 32);
    std::vector<char> buf(1 << 20);
    qint64 left = limit < 0 ? f.size() : std::min<qint64>(limit, f.size());
    while (left > 0) {
        if (cancel && cancel->load(std::memory_order_relaxed))
            return false;
        const qint64 n = f.read(buf.data(), std::min<qint64>(left, qint64(buf.size())));
        if (n <= 0)
            return false;
        crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t *>(buf.data()), size_t(n));
        left -= n;
        *read += uint64_t(n);
        if (progress)
            progress->bytesDone += uint64_t(n);
    }
    crypto_blake2b_final(&ctx, out.data());
    return true;
}

} // namespace

ContentCheckResult groupByContent(const Index &ix, const std::vector<std::vector<uint32_t>> &candidates,
                                  ContentCheckProgress *progress, const std::atomic<bool> *cancel)
{
    ContentCheckResult res;
    // 1. Split by size; only same-size files can have the same contents.
    struct Job {
        size_t order;               // first member's position, for the output order
        std::vector<uint32_t> ids;
    };
    std::vector<Job> jobs;
    size_t order = 0;
    for (const auto &cand : candidates) {
        std::map<int64_t, std::vector<uint32_t>> bySize;
        std::vector<int64_t> sizeOrder;
        for (uint32_t id : cand) {
            if (ix.isDir(id))
                continue;
            auto &v = bySize[ix.entries[id].size];
            if (v.empty())
                sizeOrder.push_back(ix.entries[id].size);
            v.push_back(id);
        }
        for (int64_t sz : sizeOrder) {
            auto &v = bySize[sz];
            if (v.size() >= 2)
                jobs.push_back({order++, std::move(v)});
        }
    }
    uint64_t total = 0;
    uint32_t files = 0;
    for (const Job &j : jobs) {
        files += uint32_t(j.ids.size());
        const int64_t sz = ix.entries[j.ids[0]].size;
        // Most a file can cost: its first 64 KiB, then (if that matches) all of it.
        total += uint64_t(sz > kPrefix ? sz + kPrefix : sz) * j.ids.size();
    }
    if (progress) {
        progress->bytesTotal = total;
        progress->filesTotal = files;
    }

    // 2. Hash, a few groups at a time (one thread per group: each file is read once in order).
    std::vector<std::vector<std::vector<uint32_t>>> found(jobs.size());
    std::mutex mtx;
    std::atomic<size_t> next{0};
    auto worker = [&] {
        uint64_t read = 0;
        std::vector<std::string> bad;
        for (;;) {
            const size_t j = next.fetch_add(1);
            if (j >= jobs.size() || (cancel && cancel->load()))
                break;
            const std::vector<uint32_t> &ids = jobs[j].ids;
            const int64_t size = ix.entries[ids[0]].size;
            // Quick pass: first 64 KiB.
            std::map<Digest, std::vector<uint32_t>> quick;
            std::vector<Digest> quickOrder;
            for (uint32_t id : ids) {
                Digest d{};
                const std::string p = ix.path(id);
                if (!hashFile(p, size, kPrefix, d, progress, cancel, &read)) {
                    if (!(cancel && cancel->load()))
                        bad.push_back(p);
                    if (progress)
                        ++progress->filesDone;
                    continue;
                }
                auto &v = quick[d];
                if (v.empty())
                    quickOrder.push_back(d);
                v.push_back(id);
            }
            for (const Digest &qd : quickOrder) {
                const std::vector<uint32_t> &same = quick[qd];
                if (same.size() < 2 || size <= kPrefix) {
                    if (same.size() >= 2)
                        found[j].push_back(same); // the prefix was the whole file
                    if (progress)
                        progress->filesDone += uint32_t(same.size());
                    continue;
                }
                // Full pass for files whose start matches.
                std::map<Digest, std::vector<uint32_t>> full;
                std::vector<Digest> fullOrder;
                for (uint32_t id : same) {
                    Digest d{};
                    const std::string p = ix.path(id);
                    const bool ok = hashFile(p, size, -1, d, progress, cancel, &read);
                    if (progress)
                        ++progress->filesDone;
                    if (!ok) {
                        if (!(cancel && cancel->load()))
                            bad.push_back(p);
                        continue;
                    }
                    auto &v = full[d];
                    if (v.empty())
                        fullOrder.push_back(d);
                    v.push_back(id);
                }
                for (const Digest &fd : fullOrder) {
                    if (full[fd].size() >= 2)
                        found[j].push_back(full[fd]);
                }
            }
        }
        std::lock_guard<std::mutex> l(mtx);
        res.bytesRead += read;
        res.unreadable.insert(res.unreadable.end(), bad.begin(), bad.end());
    };
    const unsigned threads = std::min<unsigned>(4, std::max<size_t>(1, jobs.size()));
    std::vector<std::thread> pool;
    for (unsigned i = 1; i < threads; ++i)
        pool.emplace_back(worker);
    worker();
    for (std::thread &t : pool)
        t.join();
    if (cancel && cancel->load()) {
        res.cancelled = true;
        return res;
    }
    for (auto &groups : found) {
        for (auto &g : groups)
            res.groups.push_back(std::move(g));
    }
    std::sort(res.unreadable.begin(), res.unreadable.end());
    return res;
}

} // namespace us

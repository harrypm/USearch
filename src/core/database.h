// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "crypto.h"
#include "index.h"

#include <QByteArray>
#include <QString>

namespace us {

// A read-only memory mapping of a whole file. The file stays usable while it is
// mapped: saving a new index over it works on every platform (on Windows the
// mapped file is moved aside first and deleted once nothing reads it).
class MappedFile {
public:
    static std::shared_ptr<MappedFile> open(const QString &path, QString *error = nullptr);
    ~MappedFile();
    MappedFile(const MappedFile &) = delete;
    MappedFile &operator=(const MappedFile &) = delete;

    const char *data() const { return m_data; }
    size_t size() const { return m_size; }

    // Called before path is replaced or deleted while this process still reads it:
    // moves the mapped file aside (always on Windows, where a mapped file cannot be
    // replaced; everywhere when shred is set) and deletes it once nothing reads it,
    // overwriting it with zeros first when shred is set. False if it could not be moved.
    static bool releasePath(const QString &path, bool shred = false);
    // Deletes copies left behind by a crash ("<path>.old-*").
    static void removeLeftovers(const QString &path);

private:
    MappedFile() = default;
    const char *m_data = nullptr;
    size_t m_size = 0;
    QString m_path;      // current name (changes when moved aside)
    bool m_retired = false;
    bool m_shred = false;
#ifdef _WIN32
    void *m_file = nullptr;
    void *m_section = nullptr;
#else
    int m_fd = -1;
#endif
    friend struct MappedRegistry;
};

// Writes the index atomically (temp file + rename). fingerprint identifies the
// settings it was built with. With a key the file is encrypted (see crypto.h).
bool saveIndex(const Index &ix, const QString &file, const QByteArray &fingerprint,
               QString *error = nullptr, const MasterKey *key = nullptr,
               Cipher cipher = Cipher::XChaCha20);

// How a plain (not encrypted) index file is read.
enum class LoadMode {
    Memory, // copied into memory
    Mapped, // read in place from the file: the system keeps only the parts in use in memory
};

// Loads an index. Returns null if missing, damaged, from another version,
// encrypted without (or with the wrong) key, or (when fingerprint is not empty)
// built with different settings. Encrypted and older files are always read into memory.
std::shared_ptr<Index> loadIndex(const QString &file, const QByteArray &fingerprint,
                                 QString *error = nullptr, const MasterKey *key = nullptr,
                                 LoadMode mode = LoadMode::Memory);

} // namespace us

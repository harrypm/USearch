// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "crypto.h"
#include "index.h"

#include <QByteArray>
#include <QString>

namespace us {

// Writes the index atomically (temp file + rename). fingerprint identifies the
// settings it was built with. With a key the file is encrypted (see crypto.h).
bool saveIndex(const Index &ix, const QString &file, const QByteArray &fingerprint,
               QString *error = nullptr, const MasterKey *key = nullptr);

// Loads an index. Returns null if missing, damaged, from another version,
// encrypted without (or with the wrong) key, or (when fingerprint is not empty)
// built with different settings.
std::shared_ptr<Index> loadIndex(const QString &file, const QByteArray &fingerprint,
                                 QString *error = nullptr, const MasterKey *key = nullptr);

} // namespace us

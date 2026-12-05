// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "index.h"

#include <QByteArray>
#include <QString>

namespace us {

// Writes the index atomically (temp file + rename). fingerprint identifies the
// settings it was built with.
bool saveIndex(const Index &ix, const QString &file, const QByteArray &fingerprint,
               QString *error = nullptr);

// Loads an index. Returns null if missing, damaged, from another version, or
// (when fingerprint is not empty) built with different settings.
std::shared_ptr<Index> loadIndex(const QString &file, const QByteArray &fingerprint,
                                 QString *error = nullptr);

} // namespace us

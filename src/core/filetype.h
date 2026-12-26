// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// File type names for the Type column, by extension only (no disk access):
//   Windows      the shell's names, as in Explorer ("MP3 File", "File folder")
//   Linux        the system MIME database through Qt ("MP3 audio", "PDF document")
//   macOS/other  Qt's built-in MIME database (its names are plainer, e.g. "Portable
//                Document Format"); types it cannot describe show as "XYZ file"
#pragma once

#include <QString>

#include <string_view>

namespace us {

// foldedExt: the lower-case extension without the dot (Index::foldedExtension), "" for none.
// Folders give "Folder" ("File folder" on Windows), files without an extension "File",
// unknown extensions "XYZ file" (Windows: "XYZ File"). Cached; safe from any thread.
QString fileTypeName(std::string_view foldedExt, bool isDir);

} // namespace us

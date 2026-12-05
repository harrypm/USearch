# USearch – Universal Search

Instant file name search for Windows, macOS and Linux, in the spirit of
Everything, built on the design of [FSearch](https://github.com/cboxdoerfer/fsearch)
with a Qt 6 interface.

**Searching never waits for the index.** Each index is a read-only snapshot.
Rescans and live updates build a new snapshot in the background and swap it in
when it is ready, so you keep searching the previous one in the meantime.

## Features

- Results update as you type. Searches are spread over all CPU cores: a
  1.1 million entry index answers in a few milliseconds.
- Live updates without a full rescan:
  - Windows: NTFS change journal (when run as administrator) or folder
    change notifications.
  - Linux: inotify.
  - macOS: FSEvents.
- Windows, run as administrator: whole NTFS drives are read straight from the
  master file table, like Everything. Without admin rights USearch walks the
  folders on several threads instead.
- The index is saved on exit, so search works right away at the next start
  while a fresh scan runs.
- FSearch/Everything-style query syntax (Help → Search syntax).
- Sort by name, path, size or date. Open, show in folder, copy paths, and drag
  results into other apps.
- Optional "forget on restart" mode, or a KeePass-style encrypted index file (master password
  and/or key file).
- Dark theme by default (View → Theme: Dark, Light or System).
- `usearch-cli` gives the same engine on the command line.

## Privacy and the saved index

An index is a map of everything on your drives, so Settings → Privacy & security offers:

- **Default:** the index is saved on exit and loaded at the next start, so search works straight away.
- **Forget the index on every restart:** the index is kept in memory only. It is never written to
  disk, and any saved copy is overwritten and deleted at start and exit. Every start, and every
  reboot, scans from scratch.
- **Encrypt the saved index (KeePass-style):** set a master password and, optionally, a key file
  (Create… makes one). USearch asks you to unlock it at startup. File → Lock index
  (Ctrl+Shift+L) clears the index from memory until you unlock it again. If you don't unlock,
  "Scan without it" builds a fresh index and saves nothing that session.

How the encryption works:
- Key: composite key = BLAKE2b(BLAKE2b(password) ‖ BLAKE2b(key file)), stretched with Argon2id
  (128 MiB, 4 passes, random salt).
- Data: encrypted with XChaCha20-Poly1305 in 1 MiB chunks, with a fresh nonce on every save.
  The header goes into every chunk's authentication check and the last chunk is marked, so a
  wrong key, tampering or a cut-off file is detected rather than read.
- Implementation: [Monocypher](https://monocypher.org) 4.0.2, vendored in `third_party/`. Its
  Argon2id is checked against the RFC 9106 test vector.
- `usearch-cli` opens an encrypted index with `--password-stdin` and/or `--key-file`.

Limits: overwriting a file before deleting it is best effort. SSD wear levelling and file
system snapshots can keep old blocks, so turn encryption or forgetting on *before* the first
scan you care about.

## Search syntax

| Query | Matches |
|---|---|
| `foo bar` | names containing both |
| `foo \| bar`, `foo OR bar` | either |
| `!foo`, `NOT foo` | not containing foo |
| `( … )` | grouping |
| `"a b"` | text with spaces |
| `*.mp4`, `img_??.jpg` | wildcards, matched against the whole name |
| `music/beatles` | a path separator searches the full path |
| `ext:mp4;mkv` | extensions |
| `file:`, `folder:` | only files or only folders (`file:foo` works too) |
| `size:>1gb`, `size:10kb..2mb`, `size:large` | size (`empty` `tiny` `small` `medium` `large` `huge` `gigantic`) |
| `dm:today`, `dm:2024-05`, `dm:>2024-01-01`, `dm:2023..2024` | date modified |
| `parent:C:\Users` | direct children of a folder |
| `case:` `path:` `regex:` `exact:` | per-term modifiers, e.g. `regex:"^\d+\.txt$"` |

## Command line

```
usearch-cli --root ~/Music "*.flac size:>50mb"
usearch-cli --sort size --desc --limit 20 "file: dm:thisyear"
usearch-cli "report ext:pdf"        # uses the GUI's settings and saved index
```

`usearch --root <folder>` starts the GUI on a folder without changing the saved settings.

## Building

Requires Qt 6.4 or newer, CMake 3.19 or newer, and a C++17 compiler.

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- **Windows (MSYS2 UCRT64):**
  `pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,qt6-base}`, or run `build-ucrt64.sh test`.
- **Debian/Ubuntu:** `apt install cmake ninja-build g++ qt6-base-dev qt6-qpa-plugins libgl1-mesa-dev`
- **macOS:** Qt from the Qt installer, Homebrew (`brew install qt`) or
  `pip install aqtinstall && aqt install-qt mac desktop 6.8.3 clang_64`. Pass
  `-DCMAKE_PREFIX_PATH=<qt>/6.8.3/macos`.

The NTFS master file table test (`tst_ntfs`) runs only in an elevated
(administrator) shell and is skipped otherwise.

## How it works

| Part | File |
|---|---|
| Flat entry array with parent links and one name pool; name-sorted order is built once per snapshot | `src/core/index.*` |
| Parallel folder walk | `src/core/scanner.*` |
| Direct NTFS master file table reader | `src/core/ntfs_mft.*` |
| "This folder changed" requests become a new snapshot that copies everything else | `src/core/update.*` |
| Watchers | `src/core/watcher_win.cpp`, `watcher_linux.cpp`, `watcher_mac.cpp` |
| Background worker: load, scan, update, swap, save | `src/core/indexmanager.*` |
| Query parser and matcher, parallel search and sort | `src/core/query.*`, `src/core/search.*` |

## License

GPL-2.0-or-later, the same as FSearch. See [LICENSE](LICENSE).
USearch is an independent C++/Qt implementation of FSearch's design. It
contains no FSearch source code.

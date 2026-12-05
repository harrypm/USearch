<p align="center">
  <img src="assets/icons/usearch-256.png" alt="USearch" width="110">
</p>

<h1 align="center">USearch — Universal Search</h1>

<p align="center">
  Instant file name search for Windows, macOS and Linux. Searching never waits for the index.
</p>

<p align="center">
  <a href="https://github.com/harrypm/USearch/releases/latest"><img alt="Release" src="https://img.shields.io/github/v/release/harrypm/USearch?label=release"></a>
  <a href="https://github.com/harrypm/USearch/actions/workflows/ci.yml"><img alt="CI" src="https://github.com/harrypm/USearch/actions/workflows/ci.yml/badge.svg?branch=main"></a>
  <img alt="Platforms" src="https://img.shields.io/badge/platforms-Windows%20%7C%20macOS%20%7C%20Linux-blue">
  <a href="#license"><img alt="License: GPL-2.0-or-later" src="https://img.shields.io/badge/license-GPL--2.0--or--later-lightgrey"></a>
</p>

<p align="center">
  <a href="https://github.com/harrypm/USearch/releases/latest"><b>Download</b></a> ·
  <a href="#install">Install</a> ·
  <a href="#search-syntax">Search syntax</a> ·
  <a href="#pins-and-duplicates">Pins and duplicates</a> ·
  <a href="#privacy">Privacy</a> ·
  <a href="#updates">Updates</a> ·
  <a href="docs/building.md">Building</a>
</p>

<p align="center">
  <img src="docs/images/usearch-main.png" alt="USearch: every file and folder listed by name, two pinned items on top" width="900">
</p>

---

USearch is in the spirit of Everything and built on the design of [FSearch](https://github.com/cboxdoerfer/fsearch), with a Qt 6 interface. Each index is a read-only snapshot: rescans and live updates build a new one in the background and swap it in, so you keep searching while the index updates.

## What it does
- Results as you type, spread over all CPU cores (4.3 million entries: about 25 ms per search)
- Windows as administrator: whole NTFS drives read straight from the master file table (2 million entries in under 4 s); otherwise a parallel folder walk
- Live updates without a rescan: NTFS change journal or folder notifications (Windows), inotify (Linux), FSEvents (macOS)
- Each drive becomes searchable as soon as it is scanned; the index is saved and loads at the next start in a fraction of a second
- Everything/FSearch-style query language: `ext:`, `size:`, `dm:`, `file:`, `folder:`, `parent:`, wildcards, regex, AND / OR / NOT
- Pinned favourites at the top of the results
- Duplicate finder (`dupe:`) with a content check
- Optional privacy modes: forget the index on every restart, or a KeePass-style encrypted index
- Updates itself: a daily check, checked downloads (SHA256), optional automatic install
- Dark theme by default (Light and System in View → Theme)
- `usearch-cli`: the same engine in a terminal

## Install
Download for your platform from the [latest release](https://github.com/harrypm/USearch/releases/latest). Every release lists `SHA256SUMS.txt` for checking the files.

| Platform | Download | How |
|---|---|---|
| Windows | `usearch_X.Y.Z_windows_x86_64_setup.exe` | Setup for your account (no admin), Start menu entry, uninstall in Settings → Apps |
| Windows (portable) | `usearch_X.Y.Z_windows_x86_64_portable.zip` | Unzip anywhere, run `usearch.exe` |
| Linux (Debian / Ubuntu) | `usearch_X.Y.Z_linux_amd64.deb`, `…_arm64.deb` | `sudo apt install ./usearch_X.Y.Z_linux_amd64.deb` |
| Linux (any) | `usearch_X.Y.Z_linux_x86_64.AppImage`, `…_aarch64.AppImage` | `chmod +x`, then run it |
| macOS Apple silicon | `usearch_X.Y.Z_macos_arm64.app.zip` | Unzip, move USearch.app to Applications |
| macOS Intel | `usearch_X.Y.Z_macos_x86_64.app.zip` | |
| macOS (both) | `usearch_X.Y.Z_macos_universal.app.zip` | One app for Intel and Apple silicon |

macOS builds are unsigned: the first time, right-click USearch.app → Open.

On Windows, **File → Always run as administrator** (or the ⚡ button in the status bar) switches on fast NTFS indexing.

## Searching
Type in the box: results update with every key. Enter opens the selected file, Ctrl+Enter shows it in its folder, Ctrl+C copies paths, and you can drag results into other apps. Click a column header to sort by name, path, size or date.

<p align="center">
  <img src="docs/images/usearch-search.png" alt="Searching ext:tbc;flac size:>5mb: eight capture and music files" width="900">
</p>

### Search syntax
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
| `pinned:` | only pinned items |
| `dupe:`, `dupe:name`, `dupe:size` | only items that have duplicates |

Help → Search syntax shows the same table in the app.

## Pins and duplicates
**Pins.** Ctrl+D (or right-click → Pin to top) pins the selected files and folders. Pinned items that match the search are listed first, in bold; with an empty search, all of them are. `pinned:` lists only them, and Search → Unpin all clears them.

**Duplicates.** Search → Find duplicates, or type:
- `dupe:` — same name and size
- `dupe:name` — same name
- `dupe:size` — same size (files only)

Combine it with anything else, e.g. `dupe:size size:>100mb` or `dupe: ext:jpg`. Each set of duplicates stays together, every other set is shaded, and the status bar shows how much space the extra copies take. **Check duplicates by content** (Search menu or right-click) then reads the candidates and keeps only files that are byte-for-byte identical. It hashes the first 64 KiB of each file, and the whole file only when the starts match.

<p align="center">
  <img src="docs/images/usearch-duplicates.png" alt="dupe: after the content check: seven identical files in three sets" width="900">
</p>

The screenshots use made-up files from `tools/make_demo_data.py`.

## Privacy
An index maps everything on your drives. **Settings → Privacy & security**:
- **Default:** the index is saved on exit and loaded at the next start.
- **Forget the index on every restart:** the index lives in memory only. Any saved copy is overwritten and deleted at start and exit, and every start scans from scratch.
- **Encrypt the saved index (KeePass-style):** a master password and/or a key file (Create… makes one). USearch asks to unlock it at startup; File → Lock index (Ctrl+Shift+L) clears it from memory. **Strength** sets how hard the password is to guess: Fast (Argon2id 32 MiB × 3), Standard (128 MiB × 4) or Strong (512 MiB × 6). Changing it asks for the password again.

Encryption: composite key BLAKE2b(BLAKE2b(password) ‖ BLAKE2b(key file)), Argon2id with a random salt, XChaCha20-Poly1305 in 1 MiB chunks, using [Monocypher](https://monocypher.org) 4.0.2 (in `third_party/`). A wrong key, tampering or a cut-off file is detected, not read.

Overwriting a file before deleting it is best effort: SSDs and file system snapshots can keep old blocks, so turn encryption or forgetting on *before* the first scan you care about.

## Updates
USearch checks for a new release once a day and shows **⬆ USearch X.Y.Z is available** in the status bar; Help → Check for updates checks at once. The update window shows what is new and offers **Install now**, **Skip this version** or **Later**.

**Settings → Updates:**
- **Check for updates once a day and tell me** (on by default)
- **Always install updates automatically**: download in the background and install when USearch closes
- **Source**: the releases API to use (empty = this GitHub repository)

Every download is checked against the release's `SHA256SUMS.txt` and refused if the sum is missing or differs. Only published releases are offered (no drafts or pre-releases). The install starts after USearch has closed, so the index is saved first:

| Copy | Update |
|---|---|
| Windows installer | runs the new setup silently into the same folder |
| Windows portable | unzips over its folder (your own files there stay) |
| AppImage | replaces the AppImage file |
| `.deb` | `pkexec apt-get install` of the new package |
| macOS | replaces USearch.app |

`usearch-cli --check-update` and `usearch-cli --update` do the same from a terminal (close the window first). Builds from source check but never install.

## Command line
```
usearch --root D:\Captures --search "ext:tbc"    # GUI on one folder, with a search typed in
usearch --profile work                           # separate settings and saved index
usearch-cli "report ext:pdf"                     # uses the GUI's settings and saved index
usearch-cli --root ~/Music "*.flac size:>50mb"
usearch-cli --sort size --desc --limit 20 "file: dm:thisyear"
usearch-cli --stats "dupe:size size:>100mb"      # duplicate sets, blank line between sets
```

## Building
Qt 6.4 or newer, CMake 3.19 or newer and a C++17 compiler. See [docs/building.md](docs/building.md) for each platform, the tests, how it works inside, and how releases are made.

## License
GPL-2.0-or-later, the same as FSearch. See [LICENSE](LICENSE). USearch is an independent C++/Qt implementation of FSearch's design and contains no FSearch source code.

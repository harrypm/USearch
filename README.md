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
- Live updates without a rescan: NTFS change journal or folder notifications (Windows), inotify and the mount table (Linux: drives appear and disappear as they are plugged in), FSEvents (macOS)
- Each drive becomes searchable as soon as it is scanned; the index is saved and loads at the next start in a fraction of a second
- Everything/FSearch-style query language: `ext:`, `size:`, `dm:`, `file:`, `folder:`, `parent:`, wildcards, regex, AND / OR / NOT
- Search all drives, or only the ones you tick (the index keeps them all)
- Pinned favourites at the top of the results
- Duplicate finder (`dupe:`) with a content check
- Memory limit (256 MB by default, up to 16 GB): a large index is read straight from its file instead of being held in memory
- Optional privacy modes: forget the index on every restart, or an encrypted index (XChaCha20-Poly1305 or AES-256)
- Updates itself: a daily check, checked downloads (SHA256), optional automatic install
- Filter drop-down (Folders, Files, Audio, Pictures, Videos…) and Type / Extension columns, as in FSearch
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

The Linux downloads are self-contained: they bring their own Qt and libraries, and run on any x86_64 or arm64 distribution from 2018 on (Debian 10+, Ubuntu 20.04+, Mint 20+, Fedora, RHEL / Alma / Rocky 8+, openSUSE, Arch). The AppImage needs no libfuse2.

macOS builds are unsigned: the first time, right-click USearch.app → Open.

On Windows, **File → Always run as administrator** (or the ⚡ button in the status bar) switches on fast NTFS indexing.

## Searching
Type in the box: results update with every key. Enter opens the selected file, Ctrl+Enter shows it in its folder, Ctrl+C copies paths, and you can drag results into other apps. Delete moves the selected files to the Bin and Shift+Delete deletes them for good (also on the right-click menu and in File); both ask first. Drives, mount points and indexed locations are never deleted. What you select stays selected while results update. Click a column header to sort by name, path, type, extension, size or date.

**Filter.** The drop-down next to the search box shows only one kind of result: Folders, Files, Applications, Archives, Audio, Documents, Pictures or Videos (FSearch's lists). It works with any query, also in regex mode, and is remembered.

**View menu.** Show or hide the status bar, the filter and a Search button. **View → Columns** (or right-click the column header) turns the Path, Type, Extension, Size and Date Modified columns on and off; Type (off at first) is the file's kind as the system names it, e.g. "MP3 Audio File" on Windows. The Path column (Name, when Path is off) takes the width that is left, so the list always fills the window.

**Search in.** The button next to the search box (also Search → Search in) limits results to the drives or indexed folders you tick: one, or several together. **All locations** searches everything again. Only the results change; every location stays indexed and up to date. The status bar says where you are searching, and the choice is remembered.

**Drives on Linux.** Besides your home folder, USearch indexes the folders drives are mounted in: `/media/<user>` (Debian, Ubuntu, Mint), `/run/media/<user>` (Fedora, Arch, openSUSE) and `/mnt`. Drives plugged in or unplugged while it runs are added or removed live. Search in lists every drive mounted inside an indexed location (label, file system, size), so you can search one USB drive or disk on its own. A folder you add in Settings that lies inside another indexed folder is indexed once, as its own location.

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

## Memory
**Settings → Indexing & memory → Memory limit:** 256 MB (default), 1, 2, 4, 8 or 16 GB.

When the index needs more memory than the limit, USearch reads it straight from its index file instead of keeping a copy in memory. The system keeps the parts in use cached and can drop them when other programs need the memory. With a higher limit, a large index is held in memory as before.

Live updates change only what changed: a removed file is marked deleted, a new one is added at the end, and only the small blocks of entries that change are copied into memory. The rest stays shared with the index file. The regular save (every 5 minutes when something changed) writes the changes into the file and reads it from there again, so nothing extra is written.

Measured on a 4.3 million entry index (402 MB of index data, Windows, files changing every 10 to 60 seconds):

| | 1.0.0 | 1.0.1 |
|---|---|---|
| USearch window, with live updates | ~890 MB (peak working set 1.3 GB) | 105–165 MB after the start-up scan |
| `usearch-cli` loading the index | 341 ms, 932 MB peak | 52 ms, 57 MB peak |
| Search matching everything | 72 ms | 65–79 ms |

A full scan (at start and on F5) builds the new index in memory, so memory goes over the limit until that scan is saved. An encrypted or forgotten index is never written to disk unencrypted, so it always stays in memory; live updates still copy only what they change. The settings show where the index is right now.

## Privacy
An index maps everything on your drives. **Settings → Privacy**:
- **Default:** the index is saved and loaded at the next start.
- **Don't save the index:** it lives in memory only. Any saved copy is overwritten with zeros and deleted, and every start scans from scratch.
- **Encrypt the saved index with a master password:** a password and/or a key file (Create… makes one). USearch asks for it at startup; File → Lock index (Ctrl+Shift+L) clears the index from memory.
  - **Cipher:** XChaCha20-Poly1305 (default) or AES-256. Both use a 256-bit key. Changing the cipher re-encrypts the file without asking for the password.
  - **Password strength:** how hard the password is to guess: Fast (Argon2id 32 MiB × 3), Standard (128 MiB × 4) or Strong (512 MiB × 6). Changing it asks for the password again.

Encryption: composite key BLAKE2b(BLAKE2b(password) ‖ BLAKE2b(key file)), Argon2id with a random salt, then 1 MiB chunks with a 16-byte tag each:
- **XChaCha20-Poly1305**, using [Monocypher](https://monocypher.org) 4.0.2 (in `third_party/`).
- **AES-256** in counter mode with a keyed BLAKE2b tag per chunk (encrypt-then-MAC, every tag checked before anything is decrypted). AES comes from the system: Windows CNG, macOS CommonCrypto, OpenSSL on Linux. It is checked against the NIST SP 800-38A test vectors.

Either way, a wrong key, tampering or a cut-off file is detected, not read.

Overwriting a file before deleting it is best effort: SSDs and file system snapshots can keep old blocks, so turn encryption or forgetting on *before* the first scan you care about.

## Updates
USearch checks for a new release once a day and shows **⬆ USearch X.Y.Z is available** in the status bar and the Help menu; Help → Check for updates checks at once. The update window shows the release notes, the file it will install and its size, and offers **Install now**, **Skip this version**, **Open release page** or **Later**.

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
usearch-cli --sort kind "ext:mp3;pdf;mkv"            # sort by file type name (type / ext: by extension)
usearch-cli --stats "dupe:size size:>100mb"      # duplicate sets, blank line between sets
usearch-cli --in D:\ --in K:\ "report"           # only on these drives (repeatable)
```

## Building
Qt 6.4 or newer, CMake 3.19 or newer and a C++17 compiler. See [docs/building.md](docs/building.md) for each platform, the tests, how it works inside, and how releases are made.

## License
GPL-2.0-or-later, the same as FSearch. See [LICENSE](LICENSE). USearch is an independent C++/Qt implementation of FSearch's design and contains no FSearch source code.

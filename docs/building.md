# Building USearch

Requires Qt 6.2 or newer, CMake 3.19 or newer, and a C++17 compiler.

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- **Windows (MSYS2 UCRT64):** `pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,qt6-base,qt6-tools}`, or run `./build-ucrt64.sh test`. It also puts the Qt and runtime DLLs next to `usearch.exe`, so an elevated restart never picks up another Qt from `PATH`.
- **Debian 12+ / Ubuntu 22.04+ / Mint 21+:** `apt install cmake ninja-build g++ qt6-base-dev qt6-qpa-plugins libgl1-mesa-dev libssl-dev` (libssl-dev: AES-256 for the encrypted index)
- **Fedora:** `dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel openssl-devel`; **Arch:** `pacman -S cmake ninja qt6-base openssl`
- **Older distributions** (no Qt 6 packages): use the release AppImage or .deb, which bring their own Qt.
- **macOS:** Qt from the Qt installer, Homebrew (`brew install qt`) or `pip install aqtinstall && aqt install-qt mac desktop 6.8.3 clang_64`; pass `-DCMAKE_PREFIX_PATH=<qt>/6.8.3/macos`.

`-DUSEARCH_BUILD_TESTS=OFF` skips the tests.

## Tests
| Suite | Covers |
|---|---|
| `tst_query` | query parser and matcher, result filters, file type names, sorting, a 1 million entry index |
| `tst_scanner` | folder walk, excludes, live update = full scan (also 24 rounds of random changes, compared with a full scan after each), per-drive partial index, index file (read in place, saved over while in use, older format) |
| `tst_manager` | searching while a scan runs, live updates, saved index, first scan shown drive by drive, memory limit, search in chosen locations, search in one drive inside a location, a location inside another indexed once |
| `tst_mounts` | Linux: a drive mounted and unmounted inside an indexed folder appears and disappears live (mounts a tmpfs in its own user and mount namespace; skipped where those are not allowed) |
| `tst_ntfs` | master file table read = folder walk (runs only in an elevated shell) |
| `tst_crypto` | Argon2id test vector (RFC 9106), AES-256-CTR test vectors (NIST SP 800-38A), both ciphers: encryption, tampering, key strength presets, privacy modes |
| `tst_dupes` | `dupe:` grouping, content check, pins |
| `tst_update` | versions, release picking, SHA256 refusal, release notes for the update window, the install helper end to end (portable zip / AppImage / .app) |
| `tst_gui` | the window: typing, sorting, live updates, pins, duplicates, settings tabs, themes, a group selection kept through live updates and sorting, Delete / Shift+Delete (asks first, Bin or for good, refuses drive roots, locations and mount points), the update window (whole notes, opens at the top, buttons), the View menu (filter, columns, status bar, search button, list fills the window, all remembered) |

`USEARCH_GRAB_DIR=<folder>` makes `tst_gui` save pictures of the update window and the first-open window there; with `USEARCH_NOTES_FILE=<release body .md>` it also shows real release notes in the update window (`update-dialog-real.png`). On Windows, run the tests from cmd or Windows PowerShell, or with `PSModulePath` unset: PowerShell 7 passes its module path on, and the install helper test's `powershell.exe Compress-Archive` then fails.

CI (`.github/workflows/ci.yml`) runs them on Linux x86_64 and arm64 (Ubuntu 24.04, and Ubuntu 22.04 for the oldest Qt, 6.2), macOS and Windows (GitHub-hosted runners, and the local Forgejo runners with the same labels).

## Releases
`.github/workflows/release.yml` builds every download:

| Platform | Files | Made by |
|---|---|---|
| Linux x86_64 / aarch64 | `.deb`, `.AppImage` | `packaging/linux/` in an AlmaLinux 8 container (see below) |
| Windows x86_64 | `_setup.exe`, `_portable.zip` | `windeployqt6`, `packaging/windows/usearch.iss` (Inno Setup 6, per-user) |
| macOS | `_x86_64`, `_arm64`, `_universal` `.app.zip` | `packaging/macos/build-app.sh` (universal Qt, `lipo -thin`, ad-hoc signed) |

Each package is started in the job before it is uploaded.

### Linux packages
Both Linux downloads are self-contained: they bring Qt (6.8, built from source), OpenSSL and every other library they use, and need only what every Linux desktop has (glibc 2.28 or newer, libstdc++, X11/xcb, fontconfig, freetype, zlib). They are built on AlmaLinux 8, the oldest glibc still in wide use, so they run on Debian 10, Ubuntu 20.04, RHEL 8 and everything newer, x86_64 and aarch64. The .deb installs the bundle in `/opt/usearch` with `usearch` and `usearch-cli` in `/usr/bin`; the AppImage uses the static runtime (no libfuse2 needed) and carries its icon (`.DirIcon`, and the hicolor set for desktop integration).

The bundled Qt has the X11 (xcb) platform only: on Wayland desktops the window runs through XWayland, which keeps window placement (opened in the middle of the screen) working everywhere. A build from source uses your distribution's Qt and runs natively on Wayland.

| Script | Does |
|---|---|
| `packaging/linux/setup-el8.sh` | installs the compiler and libraries in AlmaLinux 8, builds Qt into `/opt/qt6` (cached in CI) |
| `packaging/linux/build-release.sh <out>` | builds, runs the tests, then `package.sh` |
| `packaging/linux/package.sh <build> <version> <out>` | bundles (linuxdeploy), checks nothing unbundled is needed, writes the AppImage and the .deb |
| `packaging/linux/test-package.sh <out>` | installs and starts both on a distribution (CLI, and the window under Xvfb) |

The release workflow tries both packages on Debian 10, Ubuntu 20.04, 22.04 and 24.04, Debian 13, Fedora, openSUSE Tumbleweed and Arch before publishing. Locally, with podman or docker:
```
podman run --rm -v "$PWD:/src" -w /src almalinux:8 sh -c \
  'sh packaging/linux/setup-el8.sh && sh packaging/linux/build-release.sh dist'
podman run --rm -v "$PWD:/src:ro" -v "$PWD/dist:/dist:ro" ubuntu:20.04 sh /src/packaging/linux/test-package.sh /dist
``` Release packages are built with `-DUSEARCH_RELEASE_PACKAGE=ON`, which lets them install updates; `-DUSEARCH_UPDATE_URL=<releases API>` changes where they look (default: this GitHub repository). To release:
1. Set `project(USearch VERSION X.Y.Z)` in `CMakeLists.txt`.
2. Write `docs/release-notes/vX.Y.Z.md`.
3. Push the tag `vX.Y.Z`.

The tag must match the version. The workflow publishes the release with `SHA256SUMS.txt` and a downloads table (`gh release create` on GitHub, the API on Forgejo). Running the workflow by hand only builds the packages, as artifacts.

## README screenshots
```
python tools/make_demo_data.py <folder>          # made-up files, some duplicated
subst U: <folder>                                # Windows: short, neutral paths
usearch --no-elevate --fresh --profile demo --root U:\ --screenshot docs/images/usearch-main.png
usearch --no-elevate --profile demo --root U:\ --search "dupe:" --screenshot-content-check --screenshot docs/images/usearch-duplicates.png
```
`--screenshot` waits for the scan, saves the window's own pixels and quits. `--profile demo` keeps the demo settings and pins (`HKCU\Software\USearch\USearch-demo`) apart from your own.

## How it works
| Part | File |
|---|---|
| Flat entry array with parent links and one name pool, in 4096-entry blocks; entry ids stay the same between live updates, and a new snapshot shares every block it does not change | `src/core/index.*` |
| Parallel folder walk; NTFS drives first, each drive published when done | `src/core/scanner.*` |
| Direct NTFS master file table reader | `src/core/ntfs_mft.*` |
| "This folder changed" requests: the folder is compared with the disk; removed entries are marked deleted, new ones added at the end, changed ones updated in a copied block, folder totals adjusted | `src/core/update.*` |
| Watchers (Linux also watches the mount table: a drive mounted inside an indexed folder is read, an unmounted one dropped) | `src/core/watcher_win.cpp`, `watcher_linux.cpp`, `watcher_mac.cpp` |
| Mounted drives (Search in, Linux defaults), a location inside another one indexed once | `src/core/config.*`, `src/core/scanner.*` |
| Background worker: load, scan, update, swap, save; memory limit (read the index in place from its file, compact live-update changes at each save) | `src/core/indexmanager.*` |
| Index file: aligned sections read in place (memory-mapped), saved compacted, an older format copied once | `src/core/database.*` |
| Query parser and matcher, result filters (`SearchOptions::filter`, ANDed with the query), parallel search and sort, pins, `dupe:` grouping | `src/core/query.*`, `src/core/search.*` |
| File type names for the Type column and its sort (Windows shell names, Qt's MIME database elsewhere), cached per extension | `src/core/filetype.*` |
| Duplicate content check | `src/core/duplicates.*` |
| Move to the Bin, delete for good, what is never deleted | `src/core/fileops.*` |
| Encrypted index | `src/core/crypto.*`, `src/core/database.*` |
| Update checks, checked downloads, install helper, release notes cleaned up for the update window | `src/core/updater.*` |
| The update window (notes as markdown without HTML, so `<user>` in a path stays text) | `src/gui/updatedialog.*` |

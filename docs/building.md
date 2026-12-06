# Building USearch

Requires Qt 6.4 or newer, CMake 3.19 or newer, and a C++17 compiler.

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- **Windows (MSYS2 UCRT64):** `pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,qt6-base,qt6-tools}`, or run `./build-ucrt64.sh test`. It also puts the Qt and runtime DLLs next to `usearch.exe`, so an elevated restart never picks up another Qt from `PATH`.
- **Debian / Ubuntu:** `apt install cmake ninja-build g++ qt6-base-dev qt6-qpa-plugins libgl1-mesa-dev libssl-dev` (libssl-dev: AES-256 for the encrypted index)
- **macOS:** Qt from the Qt installer, Homebrew (`brew install qt`) or `pip install aqtinstall && aqt install-qt mac desktop 6.8.3 clang_64`; pass `-DCMAKE_PREFIX_PATH=<qt>/6.8.3/macos`.

`-DUSEARCH_BUILD_TESTS=OFF` skips the tests.

## Tests
| Suite | Covers |
|---|---|
| `tst_query` | query parser and matcher, sorting, a 1 million entry index |
| `tst_scanner` | folder walk, excludes, live update = full scan (also 24 rounds of random changes, compared with a full scan after each), per-drive partial index, index file (read in place, saved over while in use, older format) |
| `tst_manager` | searching while a scan runs, live updates, saved index, first scan shown drive by drive, memory limit, search in chosen locations |
| `tst_ntfs` | master file table read = folder walk (runs only in an elevated shell) |
| `tst_crypto` | Argon2id test vector (RFC 9106), AES-256-CTR test vectors (NIST SP 800-38A), both ciphers: encryption, tampering, key strength presets, privacy modes |
| `tst_dupes` | `dupe:` grouping, content check, pins |
| `tst_update` | versions, release picking, SHA256 refusal, the install helper end to end (portable zip / AppImage / .app) |
| `tst_gui` | the window: typing, sorting, live updates, pins, duplicates, settings tabs, themes |

CI (`.github/workflows/ci.yml`) runs them on Linux x86_64 and arm64, macOS and Windows (GitHub-hosted runners, and the local Forgejo runners with the same labels).

## Releases
`.github/workflows/release.yml` builds every download:

| Platform | Files | Made by |
|---|---|---|
| Linux x86_64 / aarch64 | `.deb`, `.AppImage` | CPack (DEB), `packaging/linux/build-appimage.sh` (linuxdeploy + Qt plugin) |
| Windows x86_64 | `_setup.exe`, `_portable.zip` | `windeployqt6`, `packaging/windows/usearch.iss` (Inno Setup 6, per-user) |
| macOS | `_x86_64`, `_arm64`, `_universal` `.app.zip` | `packaging/macos/build-app.sh` (universal Qt, `lipo -thin`, ad-hoc signed) |

Each package is started in the job before it is uploaded. Release packages are built with `-DUSEARCH_RELEASE_PACKAGE=ON`, which lets them install updates; `-DUSEARCH_UPDATE_URL=<releases API>` changes where they look (default: this GitHub repository). To release:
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
| Watchers | `src/core/watcher_win.cpp`, `watcher_linux.cpp`, `watcher_mac.cpp` |
| Background worker: load, scan, update, swap, save; memory limit (read the index in place from its file, compact live-update changes at each save) | `src/core/indexmanager.*` |
| Index file: aligned sections read in place (memory-mapped), saved compacted, an older format copied once | `src/core/database.*` |
| Query parser and matcher, parallel search and sort, pins, `dupe:` grouping | `src/core/query.*`, `src/core/search.*` |
| Duplicate content check | `src/core/duplicates.*` |
| Encrypted index | `src/core/crypto.*`, `src/core/database.*` |
| Update checks, checked downloads, install helper | `src/core/updater.*` |

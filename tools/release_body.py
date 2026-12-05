#!/usr/bin/env python3
# USearch - Universal Search. SPDX-License-Identifier: GPL-2.0-or-later
#
# Builds a release page body in the MISRC-GUI layout:
#   the hand-written notes (docs/release-notes/<tag>.md: # Highlights ...),
#   then a ## Downloads table (one row per package, one column per CPU),
#   then a > [!NOTE] box.
# GitHub's generated "What's Changed" / "Full Changelog" is appended by
# `gh release create --generate-notes`.
#
#   python tools/release_body.py <notes.md> <dist dir> <tag> <base url> > body.md
# <base url> is the repo page, e.g. https://github.com/harrypm/USearch
import os
import sys

# (row label, column, file suffix). Columns: x86_64, arm64.
ROWS = [
    ("Windows 10 / 11 - installer", [("x86_64", "_windows_x86_64_setup.exe")]),
    ("Windows 10 / 11 - portable", [("x86_64", "_windows_x86_64_portable.zip")]),
    ("macOS 12+ - universal", [("x86_64", "_macos_universal.app.zip"), ("arm64", "_macos_universal.app.zip")]),
    ("macOS 12+ - single CPU", [("x86_64", "_macos_x86_64.app.zip"), ("arm64", "_macos_arm64.app.zip")]),
    ("Linux - AppImage", [("x86_64", "_linux_x86_64.AppImage"), ("arm64", "_linux_aarch64.AppImage")]),
    ("Linux - .deb (Ubuntu 24.04+)", [("x86_64", "_linux_amd64.deb"), ("arm64", "_linux_arm64.deb")]),
]
COLUMNS = [("x86_64", "x86_64 (Intel / AMD)"), ("arm64", "arm64 (Apple Silicon / aarch64)")]

NOTE = """> [!NOTE]
> Not sure which one? Windows: the **installer**. macOS: **universal**. Linux: the **AppImage**
> (or the `.deb` on Ubuntu). Every copy can update itself (Help > Check for updates).
>
> macOS builds are not signed by Apple: the first time, right-click USearch.app > Open.
> Each file can be checked against `SHA256SUMS.txt`."""


def table(files, tag, base):
    used = set()
    head = "| Platform | " + " | ".join(title for _, title in COLUMNS) + " |"
    lines = [head, "|---" * (len(COLUMNS) + 1) + "|"]
    for label, cells in ROWS:
        by_col = {}
        for col, suffix in cells:
            match = [f for f in files if f.endswith(suffix)]
            if match:
                by_col[col] = match[0]
                used.add(match[0])
        if not by_col:
            continue
        row = [label]
        for col, _ in COLUMNS:
            f = by_col.get(col)
            row.append(f"[{f}]({base}/releases/download/{tag}/{f})" if f else "-")
        lines.append("| " + " | ".join(row) + " |")
    other = [f for f in files if f not in used and f != "SHA256SUMS.txt"]
    if other:  # never hide a file the build produced
        lines.append("| Other | " + "<br>".join(f"[{f}]({base}/releases/download/{tag}/{f})" for f in other)
                     + " |" + " |" * (len(COLUMNS) - 1))
    return "\n".join(lines)


def main():
    notes_path, dist, tag, base = sys.argv[1:5]
    base = base.rstrip("/")
    notes = ""
    if os.path.exists(notes_path):
        with open(notes_path, encoding="utf-8") as f:
            notes = f.read().strip()
    files = sorted(os.listdir(dist))
    body = [notes, "## Downloads", table(files, tag, base), NOTE]
    sys.stdout.write("\n\n".join(p for p in body if p) + "\n")


if __name__ == "__main__":
    main()

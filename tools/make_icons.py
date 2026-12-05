#!/usr/bin/env python3
# USearch - Universal Search. SPDX-License-Identifier: GPL-2.0-or-later
#
# Renders assets/usearch.svg to PNGs with rsvg-convert, then packs them into
# usearch.ico (Windows) and usearch.icns (macOS). No Python packages needed.
#   python tools/make_icons.py
import os
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SVG = os.path.join(ROOT, "assets", "usearch.svg")
OUT = os.path.join(ROOT, "assets", "icons")
SIZES = [16, 24, 32, 48, 64, 128, 256, 512, 1024]


def render():
    tool = shutil.which("rsvg-convert") or r"C:\msys64\ucrt64\bin\rsvg-convert.exe"
    os.makedirs(OUT, exist_ok=True)
    for s in SIZES:
        dst = os.path.join(OUT, f"usearch-{s}.png")
        subprocess.run([tool, "-w", str(s), "-h", str(s), "-o", dst, SVG], check=True)


def png(size):
    with open(os.path.join(OUT, f"usearch-{size}.png"), "rb") as f:
        return f.read()


def make_ico():
    sizes = [16, 24, 32, 48, 64, 128, 256]
    images = [png(s) for s in sizes]
    header = struct.pack("<HHH", 0, 1, len(sizes))
    offset = 6 + 16 * len(sizes)
    entries = b""
    for s, data in zip(sizes, images):
        dim = 0 if s >= 256 else s  # 0 means 256
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    with open(os.path.join(OUT, "usearch.ico"), "wb") as f:
        f.write(header + entries + b"".join(images))


def make_icns():
    # PNG-based icns entries
    types = [(b"icp4", 16), (b"icp5", 32), (b"icp6", 64), (b"ic07", 128), (b"ic08", 256),
             (b"ic09", 512), (b"ic10", 1024), (b"ic11", 32), (b"ic12", 64), (b"ic13", 256),
             (b"ic14", 512)]
    body = b""
    for t, s in types:
        data = png(s)
        body += t + struct.pack(">I", len(data) + 8) + data
    with open(os.path.join(OUT, "usearch.icns"), "wb") as f:
        f.write(b"icns" + struct.pack(">I", len(body) + 8) + body)


if __name__ == "__main__":
    render()
    make_ico()
    make_icns()
    for name in sorted(os.listdir(OUT)):
        print(name, os.path.getsize(os.path.join(OUT, name)))
    sys.exit(0)

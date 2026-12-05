#!/usr/bin/env python3
"""Creates a made-up folder tree for USearch screenshots and demos.

    python tools/make_demo_data.py <folder>

Everything in it is dummy data: names, sizes and contents are invented. Some
files are byte-for-byte copies (for dupe: and the content check), one has the
same name and size as a copy but other bytes, and dates are spread over a few
years so date filters have something to show.
"""
import os
import random
import sys
import time

FILES = [
    # (path, size in bytes, content seed: same seed + size = same bytes)
    ("Captures/2019-07-14 Summer Fete VHS/summer_fete_tape1.tbc", 48_000_000, "fete1"),
    ("Captures/2019-07-14 Summer Fete VHS/summer_fete_tape1_chroma.tbc", 24_000_000, "fete1c"),
    ("Captures/2019-07-14 Summer Fete VHS/summer_fete_tape1.flac", 6_200_000, "fete1a"),
    ("Captures/2019-07-14 Summer Fete VHS/summer_fete_tape1.log", 18_400, "fete1l"),
    ("Captures/2021-03-02 Hi8 Holiday/holiday_hi8_side_a.tbc", 36_000_000, "hol"),
    ("Captures/2021-03-02 Hi8 Holiday/holiday_hi8_side_a.flac", 4_100_000, "hola"),
    ("Captures/2023-11-20 Betamax Concert/concert_beta.tbc", 52_000_000, "beta"),
    ("Captures/2023-11-20 Betamax Concert/concert_beta.mkv", 31_000_000, "betamkv"),
    ("Music/The Example Band/First Album/01 Opening.flac", 21_000_000, "m1"),
    ("Music/The Example Band/First Album/02 Second Song.flac", 25_500_000, "m2"),
    ("Music/The Example Band/First Album/03 Slow One.flac", 19_800_000, "m3"),
    ("Music/The Example Band/First Album/cover.jpg", 412_000, "cover"),
    ("Music/Placeholder Trio/Live Session/01 Intro.wav", 9_600_000, "w1"),
    ("Music/Placeholder Trio/Live Session/02 Long Jam.wav", 44_000_000, "w2"),
    ("Photos/2022/IMG_2041.jpg", 3_480_000, "p2041"),
    ("Photos/2022/IMG_2042.jpg", 3_120_000, "p2042"),
    ("Photos/2022/IMG_2043.jpg", 2_960_000, "p2043"),
    ("Photos/2023/IMG_3310.jpg", 4_050_000, "p3310"),
    ("Photos/2023/IMG_3311.heic", 1_880_000, "p3311"),
    ("Backup/Old Laptop/Photos/IMG_2041.jpg", 3_480_000, "p2041"),   # copy
    ("Backup/Old Laptop/Photos/IMG_2042.jpg", 3_120_000, "p2042"),   # copy
    ("Backup/USB Stick/IMG_2041.jpg", 3_480_000, "p2041"),           # copy
    ("Backup/USB Stick/IMG_3310.jpg", 4_050_000, "other"),           # same name and size, other bytes
    ("Documents/Invoices/invoice-2024-031.pdf", 88_000, "inv31"),
    ("Documents/Invoices/invoice-2024-032.pdf", 91_000, "inv32"),
    ("Documents/Invoices/invoice-2025-007.pdf", 86_500, "inv7"),
    ("Documents/Manuals/VCR service manual.pdf", 12_400_000, "manual"),
    ("Documents/Manuals/Capture card quick start.pdf", 1_250_000, "quick"),
    ("Documents/notes.txt", 2_300, "notes"),
    ("Downloads/capture-tools-setup.exe", 18_200_000, "setup"),
    ("Downloads/capture-tools-setup (1).exe", 18_200_000, "setup"),  # copy
    ("Downloads/VCR service manual.pdf", 12_400_000, "manual"),      # copy
    ("Downloads/sample-test-pattern.png", 640_000, "pattern"),
    ("Projects/USearch/README.md", 9_800, "readme"),
    ("Projects/USearch/src/main.cpp", 4_200, "maincpp"),
    ("Projects/Tape Archive/catalogue.csv", 56_000, "cat"),
    ("Projects/Tape Archive/labels/T001 label.png", 820_000, "t1"),
    ("Projects/Tape Archive/labels/T002 label.png", 790_000, "t2"),
]

FOLDERS = ["Captures/2024-08-01 To Do", "Projects/Tape Archive/exports"]


def content(seed, size):
    rnd = random.Random(seed)
    block = bytes(rnd.getrandbits(8) for _ in range(4096))
    full, rest = divmod(size, len(block))
    return block * full + block[:rest]


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    root = sys.argv[1]
    start = time.mktime((2019, 6, 1, 12, 0, 0, 0, 0, -1))
    span = time.mktime((2025, 11, 1, 12, 0, 0, 0, 0, -1)) - start
    rnd = random.Random(42)
    for rel, size, seed in FILES:
        path = os.path.join(root, *rel.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(content(seed, size))
        t = start + rnd.random() * span
        os.utime(path, (t, t))
    for rel in FOLDERS:
        os.makedirs(os.path.join(root, *rel.split("/")), exist_ok=True)
    # Folders get the newest date of what they hold (deepest first), like a real disk.
    for dirpath, dirnames, filenames in sorted(os.walk(root), key=lambda w: -w[0].count(os.sep)):
        times = [os.path.getmtime(os.path.join(dirpath, n)) for n in dirnames + filenames]
        t = max(times) if times else start + rnd.random() * span
        os.utime(dirpath, (t, t))
    total = sum(s for _, s, _ in FILES)
    print(f"{len(FILES)} files, {total / 1e6:.0f} MB in {root}")


if __name__ == "__main__":
    main()

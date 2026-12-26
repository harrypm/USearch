// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Release notes shaped like the v1.0.2 notes on GitHub: "<user>" in a path (which Qt's
// markdown reader took for an HTML tag and hid the rest), a GitHub alert, a Downloads
// table, a code block, and GitHub's "Full Changelog" line.
#pragma once

static const char kSampleReleaseNotes[] =
    "# Highlights\r\n"
    "\r\n"
    "Linux downloads that run on systems from 2018 on.\r\n"
    "\r\n"
    "## Mounted drives\r\n"
    "\r\n"
    "- By default Linux indexes your home folder plus /media/<user>, /run/media/<user> and /mnt\r\n"
    "- Drives plugged in or unplugged inside an indexed folder are added or removed live\r\n"
    "\r\n"
    "## Notes for C#\r\n"
    "\r\n"
    "```\r\n"
    "# not a heading\r\n"
    "> [!NOTE]\r\n"
    "## Downloads\r\n"
    "```\r\n"
    "\r\n"
    "## Upgrading from 1.0.1\r\n"
    "\r\n"
    "- Same index file as 1.0.1: nothing is scanned again\r\n"
    "\r\n"
    "## Downloads\r\n"
    "\r\n"
    "| Platform | x86_64 (Intel / AMD) | arm64 (Apple Silicon / aarch64) |\r\n"
    "|---|---|---|\r\n"
    "| Windows 10 / 11 - installer | [usearch_1.0.2_windows_x86_64_setup.exe](https://example.invalid/a.exe) | - |\r\n"
    "\r\n"
    "> [!NOTE]\r\n"
    "> Not sure which one? Windows: the **installer**.\r\n"
    "\r\n"
    "\r\n"
    "**Full Changelog**: https://github.com/harrypm/USearch/compare/v1.0.1...v1.0.2\r\n"
    "\r\n"
    "> [!WARNING]\r\n"
    "> Back up your index first.\r\n";

#!/usr/bin/env python3
# Lists every place that names the welle.io version (src/welle-gui/_current_version,
# vcpkg.json, Windows installer, Flatpak metainfo step of linux.yml, man pages)
# and checks that they agree with _current_version or with a given version.
# Read-only: it never changes a file. Part of the Claude Code skill
# "bump-version" (SKILL.md next to this file).
#
#   python3 -I .claude/skills/bump-version/check_version.py [--expect VERSION] [--root DIR]
#
# Exit code 1 if a place disagrees or can't be found, 2 for an invalid
# version, otherwise 0.
#
# This file was generated with the help of an AI assistant (Claude Code).
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation; either version 2 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, write to the Free Software
# Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA

import argparse
import json
import re
import sys
from pathlib import Path

# X.Y or X.Y.Z, optionally "-dev". CMake needs the numeric prefix (Windows
# manifest of welle-io.exe, Android version code, SOVERSION of libwelle).
VERSION_RE = re.compile(r"^\d+\.\d+(\.\d+)?(-dev)?$")

VERSION_FILE = "src/welle-gui/_current_version"
VCPKG_JSON = "vcpkg.json"
INSTALLER = "windows_installer.iss"
LINUX_YML = ".github/workflows/linux.yml"
MAN_PAGES = ("src/welle-gui/doc/man/welle-io.1", "src/welle-cli/doc/man/welle-cli.1")

# Lines with a version and a git hash: (file, label, regex). The commented
# line is the toggle between a development and a stable build.
HASH_LINES = (
    (INSTALLER, "AppVersion", re.compile(r"^AppVersion=(\S+)-\{#GitHash\}\s*$")),
    (INSTALLER, ";AppVersion (toggle)", re.compile(r"^;AppVersion=(\S+)-\{#GitHash\}\s*$")),
    (LINUX_YML, "APPDATA_DATE_VERSION", re.compile(r'^\s*APPDATA_DATE_VERSION="(\S+)-\$GIT_HASH"\s*$')),
    (LINUX_YML, "#APPDATA_DATE_VERSION (toggle)", re.compile(r'^\s*#APPDATA_DATE_VERSION="(\S+)-\$GIT_HASH"\s*$')),
)


def read(root, name):
    try:
        return (root / name).read_text(encoding="utf-8")
    except OSError:
        return None


def find_lines(text, regex):
    """All values the regex captures, with their line numbers."""
    return [(n, m.group(1)) for n, line in enumerate(text.splitlines(), 1)
            if (m := regex.match(line))]


def main():
    parser = argparse.ArgumentParser(
        description="Checks that every place naming the welle.io version agrees.")
    parser.add_argument("--expect", help="version to check against (default: _current_version)")
    parser.add_argument("--root", default=Path(__file__).resolve().parents[3], type=Path,
                        help="root of the welle.io repository")
    args = parser.parse_args()
    root = args.root

    current = read(root, VERSION_FILE)
    if current is None:
        print(f"error: {VERSION_FILE} not found under {root}")
        return 2
    current = current.strip()
    expect = args.expect or current
    if not VERSION_RE.match(expect):
        print(f"error: invalid version '{expect}' (expected X.Y, X.Y.Z, X.Y-dev or X.Y.Z-dev)")
        return 2

    dev = expect.endswith("-dev")
    base = expect[:-len("-dev")] if dev else expect
    toggle = base if dev else base + "-dev"

    rows = []  # (place, found, expected, ok)

    def add(place, found, want, ok=None):
        rows.append((place, found, want, found == want if ok is None else ok))

    add(VERSION_FILE, current, expect)

    vcpkg = read(root, VCPKG_JSON)
    try:
        found = json.loads(vcpkg).get("version-string") if vcpkg else None
    except ValueError:
        found = None
    add(f"{VCPKG_JSON} version-string", found, expect)

    for name, label, regex in HASH_LINES:
        text = read(root, name)
        hits = find_lines(text, regex) if text else []
        want = toggle if "toggle" in label else expect
        if not hits:
            add(f"{name} {label}", None, want)
        for n, value in hits:
            add(f"{name}:{n} {label}", value, want)
        if len(hits) > 1:
            add(f"{name} {label}", f"{len(hits)} lines", "1 line")

    # help2man writes the version into the 4th field of the .TH line
    word = re.compile(r"(?<![\w.-])" + re.escape(expect) + r"(?![\w.-])")
    for name in MAN_PAGES:
        text = read(root, name)
        th = next((l for l in text.splitlines() if l.startswith(".TH ")), None) if text else None
        fields = re.findall(r'"([^"]*)"', th) if th else []
        source = fields[2] if len(fields) >= 3 else None
        add(f"{name} .TH", source, f"contains {expect}",
            source is not None and word.search(source) is not None)

    width = max(len(r[0]) for r in rows)
    fwidth = max(len(str(r[1])) for r in rows)
    bad = 0
    print(f"{'place':<{width}} | {'found':<{fwidth}} | expected | status")
    for place, found, want, ok in rows:
        status = "ok" if ok else "MISMATCH"
        bad += not ok
        print(f"{place:<{width}} | {str(found):<{fwidth}} | {want} | {status}")
    print()
    print(f"version: {expect} ({'development' if dev else 'stable'}), "
          f"{bad} mismatch{'es' if bad != 1 else ''}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

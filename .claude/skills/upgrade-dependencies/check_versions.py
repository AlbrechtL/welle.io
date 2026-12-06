#!/usr/bin/env python3
# Lists the pinned versions of Qt and the third-party libraries of welle.io
# (CI workflows, Flatpak manifest, vcpkg, docs), checks that the places of one
# dependency agree with each other and compares them with the newest upstream
# versions. Read-only: it never changes a file. Part of the Claude Code skill
# "upgrade-dependencies" (SKILL.md next to this file).
#
#   python3 -I .claude/skills/upgrade-dependencies/check_versions.py [--offline] [--root DIR]
#
# Exit code 1 if the places of a dependency disagree, otherwise 0.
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
import concurrent.futures
import json
import re
import shutil
import subprocess
import sys
import urllib.request
from pathlib import Path

USER_AGENT = "dependency-version-check/1.0"
TIMEOUT = 30

# Files that name the Qt version used by CI and by the developers
# (not the minimum version 6.8, which is a separate decision).
QT_FILES = [
    ".github/workflows/linux.yml",
    ".github/workflows/macos.yml",
    ".github/workflows/windows.yml",
    "README.md",
    "AGENTS.md",
    "docs/development/building.md",
    ".vscode/settings.json",
]
QT_FULL = re.compile(r"(?:Qt[/\\ ]|QT_VERSION: '|^\s*version: ')(6\.\d+\.\d+)")
# src/tests/README.md names only major.minor in its CI table
QT_MINOR_FILE = "src/tests/README.md"
QT_MINOR = re.compile(r"Ubuntu 24\.04 .*Qt (6\.\d+)\b")


class Pin:
    def __init__(self, dep, file, line, current, group=None):
        self.dep, self.file, self.line, self.current = dep, file, line, current
        self.group = group or dep  # pins of one group must agree
        self.latest = ""
        self.status = ""


# ---------------------------------------------------------------- helpers

def version_key(text):
    return tuple(int(n) for n in re.findall(r"\d+", text))


def tag_pattern(tag):
    """'debian/2.11.2-1' -> regex that matches the same kind of tag."""
    return re.compile("^" + re.sub(r"\\?\d+", r"\\d+", re.escape(tag)) + "$")


def run(cmd):
    try:
        out = subprocess.run(cmd, capture_output=True, text=True, timeout=TIMEOUT)
    except (OSError, subprocess.TimeoutExpired):
        return None
    return out.stdout if out.returncode == 0 else None


def http_get(url):
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    try:
        with urllib.request.urlopen(req, timeout=TIMEOUT) as resp:
            return resp.read().decode("utf-8", "replace")
    except OSError:
        return None


def git_tags(url):
    """{tag: commit} of a remote repository, annotated tags peeled."""
    out = run(["git", "ls-remote", "--tags", url])
    if out is None:
        return None
    tags = {}
    for line in out.splitlines():
        sha, ref = line.split("\t")
        name = ref[len("refs/tags/"):]
        if name.endswith("^{}"):
            tags[name[:-3]] = sha  # peeled commit wins
        else:
            tags.setdefault(name, sha)
    return tags


def git_head(url):
    out = run(["git", "ls-remote", url, "HEAD"])
    return out.split()[0] if out else None


def newest_tag(tags, like):
    pattern = tag_pattern(like)
    matching = [t for t in tags if pattern.match(t)]
    return max(matching, key=version_key) if matching else None


def pypi_latest(name):
    text = http_get(f"https://pypi.org/pypi/{name}/json")
    return json.loads(text)["info"]["version"] if text else None


# ---------------------------------------------------------------- read pins

def read(root, rel):
    path = root / rel
    return path.read_text(encoding="utf-8").splitlines() if path.exists() else []


def find_qt(root):
    pins = []
    for rel in QT_FILES:
        for n, line in enumerate(read(root, rel), 1):
            for m in QT_FULL.finditer(line):
                pins.append(Pin("Qt", rel, n, m.group(1), "qt"))
    for n, line in enumerate(read(root, QT_MINOR_FILE), 1):
        m = QT_MINOR.search(line)
        if m:
            pins.append(Pin("Qt (major.minor)", QT_MINOR_FILE, n, m.group(1), "qt"))
    return pins


def find_windows(root):
    pins = []
    rel = ".github/workflows/windows.yml"
    for n, line in enumerate(read(root, rel), 1):
        m = re.search(r"aqtinstall\.git@([0-9a-f]{7,40})", line)
        if m:
            pins.append(Pin("aqtinstall (git pin)", rel, n, m.group(1)))
        m = re.search(r"ZADIG_URL: '.*/download/(v[\d.]+)/(zadig-[\d.]+)\.exe'", line)
        if m:
            pins.append(Pin("Zadig (libwdi)", rel, n, f"{m.group(1)} {m.group(2)}"))
    return pins


def find_flatpak(root):
    """Runtime and modules of the Flatpak manifest (line based, no YAML lib)."""
    rel = "io.welle.welle-gui.yml"
    pins, module, url = [], None, None
    for n, line in enumerate(read(root, rel), 1):
        s = line.strip()
        m = re.match(r"runtime-version: '?([^'\s]+)'?", s)
        if m:
            pins.append(Pin("KDE runtime (Flatpak)", rel, n, m.group(1)))
        m = re.match(r"- name: (\S+)", s)
        if m and line.startswith("  - "):
            module, url = m.group(1), None
        m = re.match(r"url: '?([^'\s]+)'?", s)
        if m:
            url = m.group(1)
        m = re.match(r"(tag|commit): '?([^'\s]+)'?", s)
        if m and module and url:
            pin = Pin(f"{module} (Flatpak)", rel, n, m.group(2))
            pin.kind, pin.url = m.group(1), url
            if module == "libairspy":
                pin.group = "airspy"
            pins.append(pin)
    return pins


def find_vcpkg(root):
    pins = []
    for n, line in enumerate(read(root, "vcpkg.json"), 1):
        m = re.search(r'"builtin-baseline":\s*"([0-9a-f]+)"', line)
        if m:
            pins.append(Pin("vcpkg baseline", "vcpkg.json", n, m.group(1)))
    rel = "cmake/vcpkg-ports/airspy/vcpkg.json"
    for n, line in enumerate(read(root, rel), 1):
        m = re.search(r'"version":\s*"([^"]+)"', line)
        if m:
            pins.append(Pin("airspy (vcpkg port)", rel, n, m.group(1), "airspy"))
    return pins


def find_docs(root):
    pins = []
    rel = "docs/requirements.txt"
    for n, line in enumerate(read(root, rel), 1):
        m = re.match(r"([A-Za-z0-9_.-]+)\s*([<>=!~].*)", line.strip())
        if m:
            pin = Pin(f"{m.group(1)} (website)", rel, n, m.group(2))
            pin.package = m.group(1)
            pins.append(pin)
    return pins


# ---------------------------------------------------------------- consistency

def check_consistency(pins):
    problems = []
    groups = {}
    for p in pins:
        groups.setdefault(p.group, []).append(p)
    qt = groups.get("qt", [])
    full = [p.current for p in qt if p.dep == "Qt"]
    if full:
        main = max(set(full), key=full.count)
        minor = ".".join(main.split(".")[:2])
        for p in qt:
            expected = main if p.dep == "Qt" else minor
            if p.current != expected:
                p.status = "MISMATCH"
                problems.append(f"{p.file}:{p.line}: Qt {p.current}, elsewhere {expected}")
    airspy = groups.get("airspy", [])
    versions = {p.current.lstrip("v") for p in airspy}
    if len(versions) > 1:
        for p in airspy:
            p.status = "MISMATCH"
        problems.append("airspy: Flatpak tag and vcpkg overlay port differ: "
                        + ", ".join(f"{p.current} ({p.file})" for p in airspy))
    return problems


# ---------------------------------------------------------------- upstream

def latest_qt():
    base = "https://download.qt.io/official_releases/qt/"
    text = http_get(base)
    if not text:
        return None
    minors = sorted(set(re.findall(r'href="(6\.\d+)/"', text)), key=version_key)
    result = {}
    for minor in minors[-3:]:
        sub = http_get(base + minor + "/")
        patches = re.findall(r'href="(6\.\d+\.\d+)/"', sub or "")
        if patches:
            result[minor] = max(patches, key=version_key)
    return result


def resolve_qt(pins):
    qt = [p for p in pins if p.group == "qt"]
    if not qt:
        return
    releases = latest_qt()
    for p in qt:
        if releases is None:
            p.latest = "n/a"
            continue
        newest = releases[max(releases, key=version_key)]
        minor = ".".join(p.current.split(".")[:2])
        same_minor = releases.get(minor)
        if p.dep != "Qt":
            p.latest = ".".join(newest.split(".")[:2])
        elif same_minor and same_minor != newest:
            p.latest = f"{newest} (patch {same_minor})"
        else:
            p.latest = newest
        if not p.status:
            p.status = "ok" if p.latest.split()[0] == p.current else "update"


def resolve_git(pin):
    if pin.kind == "commit":
        head = git_head(pin.url)
        pin.latest = head[:12] if head else "n/a"
        if head:
            pin.status = pin.status or ("ok" if head.startswith(pin.current) else "new commits")
        return
    tags = git_tags(pin.url)
    tag = newest_tag(tags, pin.current) if tags else None
    pin.latest = tag or "n/a"
    if tag:
        pin.status = pin.status or ("ok" if tag == pin.current else "update")


def resolve_other(pin, airspy_tag):
    if pin.dep == "KDE runtime (Flatpak)":
        # flathub can be configured per user and system-wide; without
        # --user/--system flatpak would ask which one to use
        branches = []
        for installation in ("--user", "--system"):
            out = run(["flatpak", "remote-ls", installation, "flathub", "--runtime", "--columns=ref"])
            branches = re.findall(r"^(?:runtime/)?org\.kde\.Platform/[^/]+/([\d.]+)$", out or "", re.M)
            if branches:
                break
        if branches:
            pin.latest = max(branches, key=version_key)
            pin.status = "ok" if pin.latest == pin.current else "update"
        else:
            pin.latest = "n/a (no flathub remote)"
    elif pin.dep == "vcpkg baseline":
        tags = git_tags("https://github.com/microsoft/vcpkg")
        if not tags:
            pin.latest = "n/a"
            return
        releases = {t: c for t, c in tags.items() if re.match(r"^\d{4}\.\d{2}\.\d{2}$", t)}
        newest = max(releases, key=version_key)
        current_tag = next((t for t, c in releases.items() if c == pin.current), None)
        pin.current += f" ({current_tag})" if current_tag else " (no release tag)"
        pin.latest = f"{releases[newest][:12]} ({newest})"
        pin.status = "ok" if current_tag == newest else "update"
    elif pin.dep == "airspy (vcpkg port)":
        pin.latest = airspy_tag.lstrip("v") if airspy_tag else "n/a"
        if airspy_tag:
            pin.status = pin.status or ("ok" if pin.latest == pin.current else "update")
    elif pin.dep == "aqtinstall (git pin)":
        release = pypi_latest("aqtinstall")
        pin.latest = f"release {release}" if release else "n/a"
        pin.status = "check"  # still needed? see the comment in windows.yml
    elif pin.dep == "Zadig (libwdi)":
        out = run(["gh", "api", "repos/pbatard/libwdi/releases/latest",
                   "--jq", '.tag_name + " " + ([.assets[].name | select(test("^zadig-[0-9.]+\\\\.exe$"))] | first | rtrimstr(".exe"))']) \
            if shutil.which("gh") else None
        if out:
            pin.latest = out.strip()
        else:
            tags = git_tags("https://github.com/pbatard/libwdi")
            tag = newest_tag(tags, "v1.5.1") if tags else None
            pin.latest = f"{tag} (zadig name unknown)" if tag else "n/a"
        if pin.latest != "n/a":
            pin.status = "ok" if pin.latest.split()[0] == pin.current.split()[0] else "update"
    elif hasattr(pin, "package"):
        release = pypi_latest(pin.package)
        pin.latest = release or "n/a"
        if release:
            upper = re.search(r"<\s*([\d.]+)", pin.current)
            outside = upper and version_key(release) >= version_key(upper.group(1))
            pin.status = "above range" if outside else "ok (in range)"


def resolve_upstream(pins):
    git_pins = [p for p in pins if hasattr(p, "kind")]
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        jobs = [pool.submit(resolve_qt, pins)]
        jobs += [pool.submit(resolve_git, p) for p in git_pins]
        concurrent.futures.wait(jobs)
        airspy = next((p.latest for p in git_pins if p.dep == "libairspy (Flatpak)"), None)
        others = [p for p in pins if p.group != "qt" and not hasattr(p, "kind")]
        concurrent.futures.wait([pool.submit(resolve_other, p, airspy) for p in others])


# ---------------------------------------------------------------- output

def print_table(pins, offline):
    headers = ["Dependency", "Place", "Current"] + ([] if offline else ["Latest"]) + ["Status"]
    rows = []
    for p in pins:
        row = [p.dep, f"{p.file}:{p.line}", p.current]
        if not offline:
            row.append(p.latest or "n/a")
        row.append(p.status or ("" if offline else "n/a"))
        rows.append(row)
    widths = [max(len(str(r[i])) for r in rows + [headers]) for i in range(len(headers))]
    for row in [headers, ["-" * w for w in widths]] + rows:
        print("  ".join(str(c).ljust(w) for c, w in zip(row, widths)).rstrip())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--offline", action="store_true",
                        help="only list the pins and check their consistency")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[3],
                        help="welle.io source tree (default: the one of this script)")
    args = parser.parse_args()

    root = args.root.resolve()
    pins = find_qt(root) + find_windows(root) + find_flatpak(root) + find_vcpkg(root) + find_docs(root)
    if not pins:
        sys.exit(f"No pinned versions found below {root}")
    problems = check_consistency(pins)
    if not args.offline:
        resolve_upstream(pins)
    print_table(pins, args.offline)
    if problems:
        print("\nInconsistent places:")
        for problem in problems:
            print("  " + problem)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

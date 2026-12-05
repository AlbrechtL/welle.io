---
name: upgrade-dependencies
description: Check and upgrade the pinned versions of Qt and the third-party libraries of welle.io (CI workflows, Flatpak manifest and KDE runtime, vcpkg baseline and airspy overlay port, Zadig, docs). Use when asked to upgrade, update or bump Qt, the KDE runtime, vcpkg, a Flatpak module (faad2, rtl-sdr, airspy, hackrf, SoapySDR, ...) or "the dependencies", or to check whether newer versions exist.
argument-hint: "[check | <dependency> [<version>]]"
---

# Upgrade dependencies

Versions of Qt and the third-party libraries are pinned in several files. This
skill finds every place, checks upstream, changes all places of one dependency
together and verifies the result.

`$ARGUMENTS`: `check` (or nothing) only reports. `<dependency> [<version>]`
upgrades one dependency, e.g. `qt 6.13.0`, `faad2`, `vcpkg`, `kde-runtime 6.12`.
Without a version use the newest stable release.

## Step 1: current pins and upstream versions

```sh
python3 -I .claude/skills/upgrade-dependencies/check_versions.py            # with upstream
python3 -I .claude/skills/upgrade-dependencies/check_versions.py --offline  # pins only
```

The script reads the pins from the files themselves (it has no version list of
its own), prints `dependency | place | current | latest | status` and exits
with 1 if the places of one dependency disagree (Qt everywhere, airspy Flatpak
tag vs. vcpkg port). It never changes files. Tools it can't use (no
`flatpak`, no `gh`, no network) show up as `n/a`.

For `check`: show the table, recommend what is worth upgrading (security or
bug fixes, needed features; patch releases of Qt are usually safe), stop.

If the script misses a place that names a version (a new workflow, a new doc
page), extend its file lists (`QT_FILES`, `find_*`) and the table below in the
same change.

## Inventory

| Dependency | Places | Upstream |
|---|---|---|
| Qt (CI and development) | `.github/workflows/linux.yml` (job `test`, `version:`), `macos.yml` (`version:`), `windows.yml` (`env.QT_VERSION`); `README.md`, `AGENTS.md`, `docs/development/building.md` (several), `.vscode/settings.json` (`~/Qt/<ver>/gcc_64`); `src/tests/README.md` CI table (only `6.x`) | download.qt.io/official_releases/qt/ |
| aqtinstall pin | `windows.yml` `aqtsource` (git commit) and its comment | PyPI `aqtinstall` |
| KDE runtime | `io.welle.welle-gui.yml` `runtime-version` | `flatpak remote-ls --user flathub --runtime` |
| Flatpak modules | `io.welle.welle-gui.yml`: libfaad (`debian/<ver>-<rev>` on salsa; since 2.12 it needs the `faac` module, FAAC 3 `faac-<ver>`: upgrade both together), librtlsdr, libairspy, libhackrf, SoapySDR by `tag:`; SoapyHackRF, SoapyRemote, mirisdr by `commit:` | `git ls-remote --tags <url>` |
| vcpkg (Windows libraries) | `vcpkg.json` `builtin-baseline` (commit of a vcpkg release tag `YYYY.MM.DD`) | `git ls-remote --tags https://github.com/microsoft/vcpkg` |
| airspy vcpkg port | `cmake/vcpkg-ports/airspy/vcpkg.json` `version`, `portfile.cmake` `SHA512`; same version as the Flatpak libairspy tag | GitHub tags of airspyone_host |
| Zadig | `windows.yml` `ZADIG_URL` and `ZADIG_SHA256` | GitHub releases of pbatard/libwdi |
| Website | `docs/requirements.txt` (ranges; `mkdocs<2` on purpose, see comment) | PyPI |

Not part of this skill, only on explicit request:

* GitHub Actions (`uses: ...@vN`): dependabot (`.github/dependabot.yml`).
* The minimum Qt version 6.8 (Debian 13 job in `linux.yml`, `building.md`,
  `README.md`, `AGENTS.md`, `CMakeLists.txt`) and the C++ standard.
* Runner images (`ubuntu-24.04`, `macos-15`, `macos-26`, `windows-latest`,
  `windows-11-arm`, `debian:trixie`) and `python-version`.
* `android.yml` and Android code (AGENTS.md: Android is not worked on). Don't
  use QML APIs newer than Qt 6.5, also after a Qt upgrade.
* apt and brew packages (versions of the distribution), Flathub
  `shared-modules` (cloned at CI time, not pinned), `.qtcreator/` (ignored).

## Step 2: before changing anything

* Confirm the target version with the user if it isn't given.
* Read the release notes / changelog between the old and the new version and
  note breaking changes. Qt: new deprecation warnings in QML fail the GUI
  tests (every QML warning fails a test), changes to Qt Multimedia, Charts,
  Quick Controls Material.
* Qt: check that the version exists for every CI target and module:
  `linux_gcc_64`, `linux_gcc_arm64`, macOS (`clang_64`), `win64_msvc2022_64`,
  `win64_msvc2022_arm64`, modules `qtcharts qtmultimedia qtshadertools`
  (`pip install aqtinstall` into a venv in the scratchpad,
  `aqt list-qt <host> desktop --arch <ver>` and `--modules <ver> <arch>`).
  The Windows job pins aqtinstall to a git commit because the release 3.3.0
  didn't know the Windows layout of Qt 6.11+. If a newer aqtinstall release
  exists, check whether the pin can go (remove `aqtsource` and its comment);
  if the new Qt needs a newer aqtinstall, move the pin to that commit.
* KDE runtime: its Qt version lags behind the CI Qt. The Flatpak build must
  still meet the minimum Qt version.
* vcpkg: use the commit of a release tag, not master. Check that the ports
  `fftw3`, `faad2`, `mpg123`, `rtlsdr` and the dependencies of the airspy port
  (`libusb`, `pthreads`) still exist (`ports/<name>/vcpkg.json` at that tag).
* Flatpak `commit:` pins (no releases upstream): look at the commits between
  the pinned one and HEAD (`gh api repos/<owner>/<repo>/compare/<old>...<new>`)
  and only update for a reason.

## Step 3: change all places

* Change every place of the dependency from the inventory. Afterwards:
  `git grep -nF '<old version>'` may only show places that mean something else
  (minimum version, changelogs, comments about the old version).
* Run the script again: no `MISMATCH`, the upgraded dependency shows `ok`.
* airspy: change the Flatpak tag and the vcpkg port together. New SHA512 of
  the archive that `vcpkg_from_github` downloads:
  `curl -sL https://github.com/airspy/airspyone_host/archive/v<ver>.tar.gz | sha512sum`
* Zadig: new URL and `sha256sum` of the downloaded exe.
* Update comments that name the version (e.g. the aqtinstall comment).
* Don't touch the user's uncommitted work in the same files; change only the
  version lines.

## Step 4: verify

Say in the report which checks ran locally and which only CI can do.

* **Qt**: needs a local Qt in `~/Qt/<ver>/gcc_64`. If it is missing, ask the
  user to install it with `~/Qt/MaintenanceTool` (with Qt Charts, Qt
  Multimedia, Qt Shader Tools); don't install it yourself. Then, in a new
  build directory (not the user's `build/`; with a `builddir/` in the tree
  configuring hangs, see AGENTS.md):
  ```sh
  cmake -B <scratchpad>/build-qt<ver> -DBUILD_TESTS=ON \
        -DCMAKE_PREFIX_PATH=$HOME/Qt/<ver>/gcc_64 \
        -DWELLE_TEST_DATA_DIR=$PWD/../welle.io-test-data
  cmake --build <scratchpad>/build-qt<ver> -j$(nproc)
  ctest --test-dir <scratchpad>/build-qt<ver> -j8 --output-on-failure
  QT_QUICK_BACKEND=software ctest --test-dir <scratchpad>/build-qt<ver> -L gui --output-on-failure
  ```
  Also build a Debug configuration (`-DCMAKE_BUILD_TYPE=Debug`), -O0 has
  found link errors before. Look at a few screenshots
  (`WELLE_TEST_SCREENSHOT_DIR`) for visual changes of the Material style.
* **KDE runtime / Flatpak modules**: `flatpak run
  --command=flatpak-builder-lint org.flatpak.Builder manifest
  io.welle.welle-gui.yml` (as in `linux.yml`) and a local `flatpak-builder --force-clean --user --install-deps-from=flathub
  --repo=<scratchpad>/repo <scratchpad>/builddir io.welle.welle-gui.yml`
  (slow; ask first; never use `builddir/` inside the repository). Needs
  `shared-modules` (cloned by CI, see `linux.yml` job `qtbuild`).
* **vcpkg, airspy port, Zadig**: only Windows can build them: Windows CI
  (`windows.yml`) or the Windows test VM. The vcpkg cache key hashes
  `vcpkg.json` and `cmake/vcpkg-ports/**`, so the first CI run rebuilds all
  libraries (slow, not an error).
* **Website**: `mkdocs build --strict` (see AGENTS.md "Website").

## Step 5: commit and report

* Don't commit unless the user asks. If asked: one commit per dependency,
  only the changed files (`git add <files>`), e.g.
  `build(deps): update Qt to 6.13.0` with a body that says why (fixes,
  features) and what was verified. Push only when asked; then watch the
  workflows with `gh run list --branch master` / `gh run watch`.
* Report a table `dependency | old | new`, the release notes that matter,
  the checks that ran and the ones left for CI.

---

*This file was generated with the help of an AI assistant (Claude Code).*

# Notes for AI coding agents

welle.io is a DAB/DAB+ software defined radio: a decoder library
(`src/backend`, `src/libs`), the Qt 6 / QML desktop application `welle-io`
(`src/welle-gui`) and the command line tool `welle-cli`. See `README.md`.

## Who the programs are for (personas)

Use these personas to judge whether a request fits, before writing code.
They come from the issues, pull requests and docs up to 2026-12
(`#<n>` = GitHub issue or PR). If a request fits no persona or matches a
declined idea below, tell the maintainer, name the persona or the issue,
and then do what the maintainer decides. Don't refuse on your own.

### welle-io (GUI): "an easy to use DAB software radio"

Goal from `docs/info.md`: the radio for everyday listening. The standard
mode belongs to the listener, technical things go into expert mode.

1. **Listener (main persona).** Desktop or laptop with Windows 11, Linux
   (Flatpak) or macOS and a cheap rtl-sdr stick. Knows nothing about DAB
   and doesn't use a terminal. Wants to install, scan, play, keep
   favourites, see logos, DLS and slides, and use volume, media keys and
   MPRIS. Problems in the issues are drivers (Zadig), "no stations found"
   (antenna, gain), audio dropouts and packages. For this persona the
   defaults must work, no setting may be required, and errors must say
   what to do. A feature in the standard mode must be useful to most
   listeners ("99 % use the default sound card", #22).
2. **DIY and kiosk radio builder.** Raspberry Pi 2 or newer with the 7"
   display (800 x 480, touch, full screen), sometimes a car PC. Wants a
   radio without keyboard: big touch targets, no scrolling at 800 x 480,
   low CPU load, the last station starting by itself, and recovery after
   a replug or suspend (#404). The OS is their job: no cursor hiding
   (#184), no buttons that run OS commands (#903), no audio device
   selection (#22, #116, #613).
3. **Reception enthusiast (expert mode).** Radio hobbyist and DX-er who
   tunes the antenna, compares SDRs and looks for weak or distant
   ensembles. Uses the spectrum, constellation, impulse response, null
   symbol/TII, service details, gain, coherent demodulator, RAW I/Q
   recorder and the device settings (Airspy, SoapySDR, rtl_tcp, V4L2).
   Wants more measurements (TII #949 and #282, technical data #210,
   MER/BER #878). This belongs in expert mode and must not slow down or
   clutter the standard mode.
4. **Tester and analyst (minor).** Plays RAW files and uses `--dump-file`
   (XPADxpert) and `--smoke-test`. Supported through command line options
   and expert mode, not through new standard-mode UI.

Declined or not planned for the GUI:

* Audio recording or a record button (#36, #653, #916): "welle.io is a
  radio listen program". Alternatives are `--dump-file`, a virtual sound
  card and the RAW I/Q recorder in expert mode.
* Exporting DLS or station data, song logs, channel lists (#866, #666,
  #667). Point to welle-cli (`/mux.json`) instead.
* Use cases for very few users: GPS logging and coverage maps (#38),
  OS command buttons (#903). These are a job for scripts.
* Other broadcast systems: FM (#122), HD Radio (#340), DVB (#192). They
  were closed without any work being done. L-band was removed (#929).
* Old platforms: Windows 7 (#354, #867), Qt older than 6.8 (#855), old
  distributions (#505). Android is unmaintained (see Rules).

### welle-cli: headless receiver and DAB monitoring

"The aim for welle-cli is monitoring for DAB broadcasters" (#712, #926).
It runs without Qt and has its own maintainer (mpbraendli, also of the web
interface). It shares only the backend with welle-io.

1. **Ensemble monitor (main persona).** Broadcast engineers, network
   operators and the Opendigitalradio community. welle-cli runs 24/7
   under systemd on a Raspberry Pi or a server, mostly in carousel mode
   (`-C`, `-P`). They read `/mux.json` from scripts and monitoring
   systems (e.g. DAB+ Monitor, #911) and watch SNR, FIC/RS/AAC errors,
   TII, impulse response and spectrum. Requests: stability over days
   (#911, #913, #915, #843, #919), a cheap status/sync endpoint (#905,
   #911), MER/BER (#878), announcements (#788). For this persona
   robustness comes before features: bounded memory, threads and sockets,
   HTTP that never blocks, and JSON fields that are only added, never
   renamed or removed.
2. **Home streaming integrator.** A Raspberry Pi with an rtl-sdr as a
   DAB-to-LAN gateway for VLC, Kodi, MPD, enigma2, moOde, Lyrion or Sonos
   (#616, #807). Uses `/mp3/<SId>`, `/flac/`, m3u playlists (#659, #885),
   tuning by URL (#559, #740) and by service id (#663, #862), and DLS
   metadata (#602). Supported as far as the HTTP API reaches. A
   TVHeadend-like server for several ensembles (#712) is a different aim.
3. **Command line user.** Plays to ALSA (`-c`, `-p`), dumps (`-D`), reads
   I/Q files, schedules with cron (#844), reads the DAB time with curl
   and jq (#393, #654). Wants options, help text and exit codes that are
   correct and work without a terminal.

Not in welle-cli:

* **A new direction becomes a separate program** in this repository that
  uses the backend (`radio-controller.h`, the library from #858). Examples
  are an ensemble recorder or archive (#657), a PPP-RTK extractor (#854)
  and a headless player with a display (welle-pi, #966). Such features
  don't go into welle-cli, so that it isn't broken.
* Large mixed changes (#926, #970): split them into small, separately
  reviewable steps. The web UI, the inputs and the backend are separate
  changes.
* Remote control of welle-cli from the welle-io app (#306), and I/Q input
  from a sound card (#607, the bandwidth is too small).
* ETI input (#199, #926): "not interesting for most GUI users". For
  welle-cli it is possible only as a small, separate change.

### Other people who are affected

* **SDR owners**: native drivers are welcome as pull requests (#872),
  otherwise use SoapySDR. Remote SDRs: rtl_tcp yes; SoapyRemote (#603)
  and SpyServer (#683) are open.
* **Packagers** (Flathub, Debian, Fedora, MacPorts, Homebrew, FreeBSD):
  stable CMake options, reproducible builds (#678), no new required
  dependencies without need, metainfo (#720, #888).
* **Translators**: see "Translations".

### Checklist for a request

1. Which program and which persona does it serve? If none, ask.
2. welle-io: does it help the listener without making the standard mode
   harder? Technical things go into expert mode. A niche use case gets
   declined, or goes to welle-cli or a script.
3. welle-cli: does it serve monitoring or integration through the
   command line or HTTP, and does it keep long-running stability? A new
   direction becomes a separate program.
4. Backend: does it help both programs, without breaking the other one?
5. Was it declined before (lists above)? Then name the issue before you
   start.

## Rules

* **Never commit or push** unless the user explicitly asks for it. Leave the
  changes in the working tree.
* The working tree often contains the user's own uncommitted work. Don't
  revert, stash, reformat or commit it. If you are asked to commit, commit
  only your own files (`git add <files>`, not `git add -A`).
* The development branch is **`master`**; releases are tags (`vX.Y`).
  There is no `next` branch any more.
* Never rewrite the history of `master` or force push it. On pull request
  branches, rewriting history and force pushing (`git push
  --force-with-lease`) is wanted where possible and sensible, so that the
  commits stay clean: fold review fixes into the commit they belong to and
  rebase onto `master` instead of adding fix-up or merge commits.
* Commit messages, if asked for: `type(scope): summary` (`feat(gui):`,
  `fix(backend):`, `test(gui):`, `docs:` …), English, body explains what
  and why.
* Android is not worked on at the moment: don't change `android.yml` or
  Android specific code, but don't use QML APIs newer than Qt 6.5 either.
* New source files: a short description and the GPL v2+ text, plus the line
  "This file was generated with the help of an AI assistant (Claude Code)."
  **No copyright line and no author line.** Banners of existing files (also
  copied SDR-J code) keep their copyright lines; if a larger part of an
  existing file was written with an AI assistant, add a line saying so.
* Technical documentation of a feature goes into `docs/development/` (e.g.
  `docs/development/spi-station-logos.md`), user documentation into
  `docs/user-guide/` or `docs/devices/`, **not into `README.md`**. `docs/` is
  the source of the website www.welle.io (MkDocs, see "Website" below).
* Backend changes have to be reviewable: change as few existing files and
  lines as possible, extend existing classes instead of adding new base
  classes or moving code (e.g. the SPI subchannel reuses `DabAudio` with a
  `DabProcessor`). A new file is not required: code that is part of an
  existing class's job (e.g. a helper of `OfdmDecoder`, a format
  conversion of an input) goes into that class's files; use new,
  self-contained files only for a component of its own. Split the
  work into commits that each build and pass their tests: bug fixes first
  and separately, then backend, then GUI. Check intermediate commits in a
  `git worktree` before reporting them as done.
* Don't change `welle-cli` unless asked; it may be used as a read-only tool.

## Building

```sh
cmake -B build -DBUILD_TESTS=ON \
      -DCMAKE_PREFIX_PATH=$HOME/Qt/6.12.1/gcc_64 \
      -DWELLE_TEST_DATA_DIR=$PWD/../welle.io-test-data
cmake --build build -j$(nproc)
```

* `BUILD_WELLE_IO` (GUI) is on by default. Qt 6.8 or newer is required,
  including the Qt Linguist tools (`Qt6LinguistTools`, compiles the
  translations). CMake is the only build system, there are no qmake files.
* If a `builddir/` (flatpak-builder output) exists in the repository,
  configuring with the GUI hangs: qmlimportscanner follows
  `builddir/var/run -> /run`. Remove `builddir/` (ask first) or configure a
  copy without it.
* New QML files must be added to `src/welle-gui/resources.qrc`.
* The versions of Qt and the third-party libraries are pinned in several
  files (workflows, Flatpak manifest, vcpkg, docs). To check or upgrade them
  use the skill `upgrade-dependencies` (`.claude/skills/upgrade-dependencies/`).
* The welle.io version is also named in several files (`_current_version`,
  `vcpkg.json`, installer, `linux.yml`, man pages). To change it use the
  skill `bump-version` (`.claude/skills/bump-version/`).

## Website

`docs/` and `mkdocs.yml` are the website https://www.welle.io (MkDocs with
Material for MkDocs, details in `docs/development/website.md`).

```sh
python3 -m venv /tmp/mkdocs && /tmp/mkdocs/bin/pip install -r docs/requirements.txt
/tmp/mkdocs/bin/mkdocs build --strict   # or: mkdocs serve
```

* New pages must be added to `nav` in `mkdocs.yml`; `--strict` fails on
  broken links. Run it after every change in `docs/`.
* `.github/workflows/pages.yml` publishes only from `master`. Don't add a
  trigger for other branches: test the website locally (`mkdocs serve`) or
  with a manual run on a branch, which only builds it.
* Keep the URLs of the old website: `devices/*.md`, `faq.md`, `info.md`,
  `contact.md`, `impressum.md`, `datenschutzerklaerung.md`, `images/` and
  `download/` must not be renamed or moved (the Flathub metainfo uses
  `images/welle-io_standard_mode.png`). `.well-known/` is the Flathub
  verification.
* Don't change the texts of `impressum.md` and `datenschutzerklaerung.md`
  without the maintainer.

## Test data

The recordings are in the **private** repository `welle.io-test-data`
(locally `../welle.io-test-data`, on GitHub `AlbrechtL/welle.io-test-data`).
They contain copyrighted broadcast content: **never copy recordings or
decoded audio into welle.io**, welle.io only contains the test code.

* `manifest.json`: every clip with what has to be decoded from it
  (ensemble, services, DAB/DAB+, bitrate, DLS and slide minimums).
* Clips are stored compressed (`clips/<id>.<format>.iq.zst`); unpack them
  with `scripts/prepare_test_data.py --unpack`.
* The tests find the data with `WELLE_TEST_DATA_DIR` (environment variable or
  CMake cache variable). Without it the tests that need recordings skip.
* GitHub Actions checks the repository out with the secret
  `WELLE_TEST_DATA_TOKEN` (composite action `.github/actions/test-data`).
  CI always uses the newest test data commit: limits in `manifest.json` must
  be met by `master`, not only by a feature branch.
* Useful clips: `odr_dabmod` (synthetic, DAB + DAB+, DLS, slides; the main
  clip of the UI tests), `uk_11d_2020` (real, with programme types),
  `au_syd_9a` (24 services).
* The IQ clips (8–30 s) are too short for data services such as SPI, whose
  carousels take 10–15 minutes. `spi/*.bin` are recorded SPI subchannels
  instead (the logical frames after channel decoding, a few MB) and listed
  in the `"spi"` section of `manifest.json` (bitrate, packet address,
  expected logos). Each becomes `backend.spi.<id>`. Record new ones with
  `spi_capture` (see "Live reception"); the expectations come from a replay
  (`spi_capture --replay`), because the decoding is deterministic.

## Automated tests

CTest, details in `src/tests/README.md`.

| Command | Runs |
|---|---|
| `ctest --test-dir build -j8` | Everything |
| `ctest --test-dir build -L unit` / `-L backend` / `-L cli` / `-L gui` | One group |
| `ctest --test-dir build -R gui.ui.playback --output-on-failure` | One test |
| `build/src/tests/tst_ui_settings switchesLanguage` | One test function |

* `backend.recording.<clip>` decodes every recording of the manifest and
  compares it with its expectations, `backend.coherent.<clip>` the same with
  the coherent demodulator (`docs/development/coherent-demodulation.md`).
  `build/src/tests/demod_compare <out.json>` compares both demodulators on
  all recordings and in SNR sweeps.
* `cli.*` (`src/tests/cli/`) run the built `welle-cli` binary as a black
  box (options, files it writes, its web server); `cli.recording.<clip>`
  compares `mux.json` with the manifest.
* `gui.*` start the real user interface. `gui.ui.<area>`
  (`src/tests/gui/ui/tst_ui_<area>.cpp`) click through `MainView.qml` with
  real mouse and keyboard events while a recording plays as RAW file input,
  and compare what is shown with the manifest.
* The UI harness (`UiApp` in `src/tests/gui/ui/ui_app.h`, base class
  `UiTestCase`) finds elements by `objectName`, refuses clicks on covered or
  moving items, checks that nothing sticks out of the window and that every
  control has an accessible name. **Every QML warning fails the test.**
* Run the GUI tests with both renderers before saying the UI works:
  `ctest -L gui` (OpenGL if available) and
  `QT_QUICK_BACKEND=software ctest -L gui`.
* Changing the UI means changing or adding UI tests in the same change. A
  new file `gui/ui/tst_ui_<area>.cpp` becomes `gui.ui.<area>` when CMake
  runs again.
* Prove that a new test can fail (e.g. by breaking the code temporarily),
  then restore the code.
* CI runs all tests on Linux (x86_64, arm64; GUI also with the software
  renderer), macOS (arm64, Intel) and Windows (x64, ARM64) in the build job
  of `linux.yml`, `macos.yml` and `windows.yml`, before packaging. A test
  that can't work on a platform skips itself (`QSKIP` with the reason), the
  workflows don't exclude tests. See "GitHub Actions" in
  `src/tests/README.md`.
* The package workflows install the packages and run
  `src/tests/smoke/smoke_test.py` with `welle-io --smoke-test` (CTest
  `gui.smoke_option` runs it with the build). See "Smoke tests of the
  packages" in `src/tests/README.md`.

## Live reception (rtl_tcp)

The maintainer can provide an rtl_tcp server for live reception; ask for
its address, it isn't written down here. Ensembles received there with SPI
(station logos): 11D (WDR-EPG, 8 kbit/s, packet address 1) and 5C (EPG
Deutschland, 24 kbit/s, packet address 3).

* The server serves **one client at a time**: don't run two receivers at
  once, and check that the user's welle.io isn't connected.
* `build/src/tests/spi_capture <host> <port> <channel> <seconds> <dir>`
  receives the SPI services of an ensemble, saves the logos and the logical
  frames of each SPI subchannel; `spi_capture --replay <file> <kbit/s>
  <address> <dir>` decodes such a file again and lists every MOT object.
* welle-cli works as a quick probe of an ensemble without changing it:
  `build/welle-cli -c 11D -F rtl_tcp,<host>:<port> -g -1 -w 18001 -C 1`
  and read `http://localhost:18001/mux.json`. Use a new port for each run
  and stop it with `pkill -x welle-cli` (not `pkill -f`, which also matches
  the shell running the command).
* Don't run CPU heavy work (e.g. `ctest -j4`) during a live capture with a
  Debug build: the receiver loses samples, which shows up as thousands of
  CRC errors.
* SPI carousels are slow: a complete cycle takes 10–15 minutes, and EPG
  Deutschland sends its SI object only once per cycle. Logos can only be
  assigned to stations after the SI object, so the first logos can take up
  to about 15 minutes. That is not a decoder problem.
* To test the real GUI without touching the user's settings, run it
  offscreen with a copy of the settings:
  `XDG_CONFIG_HOME=<tmp>/cfg XDG_DATA_HOME=<tmp>/data QT_QPA_PLATFORM=offscreen build/welle-io`
  (the user's settings are in `~/.config/welle.io/welle.io.conf`).

## DAB specifications

The relevant ETSI documents: EN 300 401 (DAB: FIC/FIGs, packet mode, FEC
for packet mode), EN 301 234 (MOT), TS 101 756 (registered tables, e.g.
user application types), TS 102 818 (SPI XML) and TS 102 371 (SPI binary
encoding and transport). etsi.org blocks curl and wget; WebFetch saves the
PDF to a file, which `pdftotext -layout` converts to searchable text.

## UI screenshots for AI assistants

There is no display; the tests render offscreen and can save screenshots,
which an assistant can then look at (read the PNG files):

```sh
WELLE_TEST_SCREENSHOT_DIR=/tmp/shots ctest --test-dir build -L gui
# or one test
WELLE_TEST_SCREENSHOT_DIR=/tmp/shots build/src/tests/tst_ui_responsive
```

* The tests save the important states, e.g. `responsive-360x640-dark.png`,
  `playback-cards-800x480.png`, `settings-1200.png`,
  `dashboard-all-views.png`, `navigation-drawer.png`.
* For another state, add `app.resize(width, height)` and
  `app.screenshot("name")` to a test (or write a small one) and run it.
* `WELLE_TEST_LANGUAGE=de_DE.UTF-8` shows the UI in German (default:
  English). `QT_QPA_PLATFORM=xcb` shows the window on a real display instead.
* With OpenGL (the default if Mesa/GL is available) the screenshots look
  like the app on a desktop, including Material shadows. With
  `QT_QUICK_BACKEND=software` shadows and other shader effects are missing;
  that is expected, the UI shows borders instead.
* The harness already handles the offscreen quirks: a 2560 x 1600 offscreen
  screen, the window is created at that size and then resized (the OpenGL
  surface keeps its first size), empty grabs are repeated.
* Check screenshots at small sizes too, e.g. 360 x 640 (phone) and
  800 x 480 (Raspberry Pi 7" display; must work without scrolling).

## User interface (QML)

Structure and conventions: `src/welle-gui/QML/README.md`. In short:

* Material 3 style, design tokens in `controls/Theme.qml` (no hard-coded
  colors or sizes), elevation via `Theme.elevation()` (0 with the software
  renderer).
* No global ids such as `mainWindow` in components: shared state
  (`StationLists`, `Player`, `MotSlideModel`) is created in `MainView.qml`
  and passed down as properties.
* Every element a test uses gets a stable, untranslated `objectName`; every
  icon-only control an `Accessible.name`.
* `Settings` keys (QSettings) of existing installations must not change.
* Responsive: phone layout below 600 px window width, now playing side by
  side from 840 px pane width.

## Translations

`src/welle-gui/i18n/*.ts`. After changing or moving texts:

```sh
cmake --build build --target update_translations   # lupdate
```

The build compiles the `.ts` files into `.qm` files (lrelease) and embeds
them as `:/i18n/<language>.qm` into welle-io and the GUI tests
(`welle_add_translations()` in `CMakeLists.txt`); `.qm` files are not
committed. lupdate scans a fixed file list (`welle_io_translation_sources`),
the same on every platform, so texts of platform specific files (Android,
V4L2) don't become obsolete. Qt 6.8 has no `QM_OUTPUT_DIRECTORY` for
`qt_add_lrelease`; the `.ts` files use the `OUTPUT_LOCATION` property.

`qsTr()` uses the file name as context, so moving a file moves its texts;
lupdate's same-text heuristic keeps the translations. Combo box entries use
`QT_TRANSLATE_NOOP("Settings", ...)`. German translations are maintained,
add them for new texts.

## Pitfalls seen in this code base

* QTest installs its own message handler in `qExec()`; a handler installed
  before is replaced (the UI harness installs its QML warning collector when
  the UI starts).
* A delegate property named like a model role (`stationName`) hides the role.
* A layout inside a layout has `Layout.fillWidth`/`fillHeight` true by
  default; set it to false for fixed sizes.
* Sizes in a layout that depend on the layout's own size cause "recursive
  rearrange" warnings.
* A string list as model of a ComboBox is no JS `Array` in QML.
* `ChartView.theme` has no change signal.
* Click only after animations (drawer, StackView) have finished:
  `waitForPage()`, wait for `position >= 1`.
* GUI tests run with their own temporary settings and data folders
  (`isolateUserData()` in `gui_test_main.h`), so they neither read nor change
  the settings and caches (e.g. station logos) of an installed welle.io.
  `XDG_*` only works on Linux: the tests use INI settings (`QSettings::setPath`)
  everywhere and the `QStandardPaths` test mode on macOS and Windows. New
  persistent data has to use `QSettings` or `QStandardPaths`.
* Qt splits `QT_QPA_PLATFORM` options at `:`, so Windows paths with a drive
  letter can't be passed there (offscreen `configfile`).
* `QStandardPaths::AppDataLocation` is `~/.local/share/welle.io/welle.io`
  (organization and application name are both "welle.io"); the station
  logos are in its `logos/` folder.
* `src/libs/fec` is C code: include `fec.h` inside `extern "C" { }`,
  otherwise linking fails.
* FIG 0/3 entries are 5 bytes, 7 only with the CAOrg flag; FIG 0/8 and
  0/13 carry SCIdS, not the component number. Such parsing errors show up
  as packet mode components without subchannel (subchannel -1).
* FFTW plans must not be created in parallel threads: several receivers in
  one process crash. Tools that decode in parallel use processes.
* Packets with address 1022 are packet FEC data without CRC. Without FEC
  handling they look like a burst of CRC errors every 103 packets.
* The example in annex C of TS 102 371 uses wrong values for the
  multimedia `type`; annex F (normative) is right.

---

*This file was generated with an AI assistant (Claude Code).*

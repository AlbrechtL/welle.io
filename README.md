[welle.io](https://www.welle.io)
=====================
welle.io is an open source DAB and DAB+ software defined radio (SDR) for Windows, Linux, macOS and the Raspberry Pi. It supports rtl-sdr (RTL2832U), Airspy, rtl_tcp, SoapySDR, Linux kernel SDR devices (V4L2) and I/Q raw files.

The user documentation is on the project website **https://www.welle.io**. Its source is in [docs/](docs/).

**Build status**
- Linux (Flatpak x86_64 and arm64): [![Linux build](https://github.com/AlbrechtL/welle.io/actions/workflows/linux.yml/badge.svg)](https://github.com/AlbrechtL/welle.io/actions/workflows/linux.yml)
- macOS 15 (arm64 and Intel x86_64, also tested on 26 and 27): [![macOS build](https://github.com/AlbrechtL/welle.io/actions/workflows/macos.yml/badge.svg)](https://github.com/AlbrechtL/welle.io/actions/workflows/macos.yml)
- Windows (Installer x86_64 and arm64): [![Windows build](https://github.com/AlbrechtL/welle.io/actions/workflows/windows.yml/badge.svg)](https://github.com/AlbrechtL/welle.io/actions/workflows/windows.yml)
- Android (APK): build workflow is currently disabled because a new, skilled maintainer for Android package is required to fix bug https://github.com/AlbrechtL/welle.io/issues/814# in the workflow.

## Two programs

The repository builds two programs on top of the same DAB decoder library.

### welle-io: the desktop application

`welle-io` is the radio for everyday listening, written with Qt 6 and QML (Material 3). It scans for stations, plays DAB and DAB+, and shows the station logos, the scrolling text (DLS) and the slideshow (MOT). It adapts to the window size, from a phone-sized screen or the 7" Raspberry Pi display up to the desktop.

![welle.io standard mode: station list and now playing](docs/images/welle-io_standard_mode.png)

The *expert mode* adds views for analyzing the signal and the ensemble: spectrum, constellation diagram, impulse response, null symbol, service details, receiver gain, a RAW I/Q recorder and the console output.

![welle.io expert mode with spectrum, constellation, impulse response and service details](docs/images/welle-io_expert_mode.png)

Documentation: [Usage](docs/user-guide/usage.md) (command line options and keyboard shortcuts).

### welle-cli: headless receiver and DAB monitoring

`welle-cli` runs without a display and without Qt, e.g. on a server or a Raspberry Pi. It can

* play a programme directly (ALSA),
* dump the FIC and all programmes to files,
* run a web server that streams the programmes (MP3 or FLAC) and shows the ensemble in the browser: services, DLS, slides, SNR, spectrum, constellation, impulse response and TII transmitter information. With the carousel mode (`-C`) it decodes the programmes one after the other, which makes it a monitor for a whole ensemble,
* provide the same data as JSON (`/mux.json`) for scripts and monitoring systems,
* run permanently as a systemd service.

```sh
welle-cli -c 12A -C 1 -w 7979    # then open http://localhost:7979/
```

Documentation: [welle-cli](docs/user-guide/welle-cli.md), [Web interface](docs/user-guide/welle-cli-web-interface.md).

## Download

* **Windows**: [GitHub releases](https://github.com/AlbrechtL/welle.io/releases)
* **Linux**: [Flatpak on Flathub](https://flathub.org/apps/io.welle.welle-gui) (recommended) or the [packages of your distribution](https://repology.org/project/welle.io/versions)
* **macOS**, **FreeBSD** and more: see [Installation](docs/user-guide/installation.md)
* **Developer version**: [welle.io nightly builds](https://welle-io-nightlies.albrechtloh.de/) (Windows, Linux, macOS). PLEASE BE WARNED: they are created automatically and untested.

If you discovered an issue please open a new [issue](https://github.com/AlbrechtL/welle.io/issues).

## Building

Linux is the recommended operating system for developing welle.io. The Windows build is only supported by the CI ([windows.yml](.github/workflows/windows.yml)); building on Windows locally may work as described in [Building](docs/development/building.md#windows-11), but it isn't supported.

Quick start on Linux with CMake (Qt 6.8 or newer, see [Building](docs/development/building.md) for the dependencies and for Windows and macOS):

```sh
cmake -B build -DCMAKE_PREFIX_PATH=$HOME/Qt/6.12.1/gcc_64
cmake --build build -j$(nproc)
```

This builds `welle-io` and `welle-cli`. Only welle-cli, without Qt: `-DBUILD_WELLE_IO=OFF`. Automated tests: `-DBUILD_TESTS=ON`, then `ctest --test-dir build` (see [src/tests/README.md](src/tests/README.md)).

## Source code

| Folder | Content |
|---|---|
| [src/backend/](src/backend/) | DAB decoder: OFDM, FIC, MSC, DAB/DAB+ audio, PAD (DLS, MOT), SPI, TII |
| [src/input/](src/input/) | Input devices: rtl-sdr, rtl_tcp, Airspy, SoapySDR, V4L2, RAW files |
| [src/libs/](src/libs/) | Bundled third-party libraries (faad2, FEC, kiss_fft, mpg123, JSON) |
| [src/welle-gui/](src/welle-gui/) | The desktop application `welle-io` (Qt 6 / QML, structure in [QML/README.md](src/welle-gui/QML/README.md)) |
| [src/welle-cli/](src/welle-cli/) | The command line tool `welle-cli` and its web interface |
| [src/tests/](src/tests/) | Automated tests (unit, backend, CLI and GUI tests with CTest) |
| [docs/](docs/) | The website www.welle.io (MkDocs), user and developer documentation |

## Development

You can join the welle.io development. Please visit the [development documentation](docs/development/index.md): building, code conventions, translating, the website and technical documentation of the decoder. Notes for AI coding agents are in [AGENTS.md](AGENTS.md).

## Acknowledgement

I would like to thanks to following open source projects. Without these great works this program would not be possible
* [qt-dab](https://github.com/JvanKatwijk/qt-dab) (In 2017 we forked welle.io from  qt-dab)
* [dablin](https://github.com/Opendigitalradio/dablin)
* [Opendigitalradio](https://www.opendigitalradio.org/)
* FFTW
* Qt

## Sponsors

<table>
 <tbody>
  <tr>
   <td align="center"><img alt="[SignPath]" src="https://avatars.githubusercontent.com/u/34448643" height="30"/></td>
   <td>Free code signing on Windows provided by <a href="https://signpath.io/?utm_source=foundation&utm_medium=github&utm_campaign=welle">SignPath.io</a>, certificate by <a href="https://signpath.org/?utm_source=foundation&utm_medium=github&utm_campaign=welle">SignPath Foundation</a></td>
  </tr>
 </tbody>
</table>

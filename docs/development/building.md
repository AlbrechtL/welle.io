# Building

## General information

The following libraries and their development files are needed:

* Qt 6.8 or newer (with Qt Charts, Qt Multimedia and the Qt Linguist tools,
  which are part of every Qt installation from the Qt installer; Debian and
  Ubuntu packages: `qt6-tools-dev` and `qt6-l10n-tools`)
* libfftw3
* libfaad
* librtlsdr
* libusb
* libmpg123
* libairspy
* libmp3lame
* libsoapysdr

welle-cli (`-DBUILD_WELLE_IO=OFF`) doesn't need Qt.

## Debian / Ubuntu Linux

This section shows how to compile welle.io on Debian or Ubuntu (tested with
Ubuntu 24.04).

1. Install the base requirements

    ```sh
    sudo apt install git build-essential
    ```

2. Install the following non-Qt packages

    ```sh
    sudo apt install libfaad-dev libmpg123-dev libfftw3-dev librtlsdr-dev libusb-1.0-0-dev mesa-common-dev libglu1-mesa-dev libpulse-dev libsoapysdr-dev libairspy-dev libmp3lame-dev libflac++-dev xxd
    ```

3. Install Qt with the
   [Qt online installer](https://www.qt.io/download-qt-installer-oss). It is
   recommended to use the newest Qt version. Besides Qt you need the
   additional Qt libraries:
    * Qt Charts
    * Qt Multimedia

4. Clone welle.io

    ```sh
    git clone https://github.com/AlbrechtL/welle.io.git
    ```

5. Start Qt Creator and open the file `CMakeLists.txt` in the folder
   `welle.io`, or build with [CMake](#cmake) on the command line.
6. Build welle.io
7. Run welle.io and enjoy it

## Windows 11

This section shows how to compile welle.io on Windows 11 with CMake, Visual
Studio 2022 and Qt for MSVC, for x64 or ARM64 (Windows on Arm). It is the
same build that GitHub Actions uses for the installers
(`.github/workflows/windows.yml`). Windows 10 should also work but is not
tested. The examples use Qt 6.12.1 in `C:\Qt`; replace the version with the
one you have installed.

All libraries except Qt (FFTW, faad2, mpg123, libusb, rtl-sdr, Airspy) are
built from source by [vcpkg](https://vcpkg.io). `vcpkg.json` lists them and
pins their versions (`builtin-baseline`); `cmake/vcpkg-ports/airspy` builds
the Airspy library, for which vcpkg has no port. CMake starts vcpkg itself,
the first build of the libraries takes a while. welle-cli isn't
built on Windows.

!!! note "qmake and MinGW"
    The Windows build used to be made with qmake, MinGW and the prebuilt
    libraries of the repository `welle.io-win-libs`. This is no longer
    supported: Qt has no MinGW build for ARM64, and the prebuilt Airspy
    library needed the Visual C++ 2010 redistributable (admin rights).

### Install the tools

1. Install [Git for Windows](https://git-scm.com/download/win).
2. Install the
   [Build Tools for Visual Studio 2022](https://visualstudio.microsoft.com/downloads/#build-tools-for-visual-studio-2022)
   (or Visual Studio 2022) with the workload *Desktop development with C++*.
   It contains the compiler, CMake and Ninja. For ARM64 also select the
   component *MSVC v143 - VS 2022 C++ ARM64/ARM64EC build tools*.
3. Install Qt with the
   [Qt online installer](https://www.qt.io/download-qt-installer-oss). Select
   these components:
    * *Qt → Qt 6.12.1 → MSVC 2022 64-bit* (x64) or *MSVC 2022 ARM64* (ARM64)
    * *Qt → Qt 6.12.1 → Additional Libraries → Qt Charts*
    * *Qt → Qt 6.12.1 → Additional Libraries → Qt Multimedia*
    * *Qt → Qt 6.12.1 → Qt Shader Tools*
    * *Qt → Developer and Designer Tools → Qt Creator* (optional)

    You can add missing components later with the *Qt Maintenance Tool*
    (`C:\Qt\MaintenanceTool.exe`).
4. Install [Python 3](https://www.python.org/downloads/windows/) (only for
   the tests with recordings) and, to create the installer,
   [Inno Setup 6](https://jrsoftware.org/isinfo.php).

### Get the source code

Clone welle.io and vcpkg, and check out the vcpkg version of
`builtin-baseline` in `welle.io\vcpkg.json`:

```powershell
cd $env:USERPROFILE\Documents\src
git clone https://github.com/AlbrechtL/welle.io.git
git clone https://github.com/microsoft/vcpkg.git
$baseline = (Get-Content welle.io\vcpkg.json -Raw | ConvertFrom-Json).'builtin-baseline'
git -C vcpkg checkout $baseline
.\vcpkg\bootstrap-vcpkg.bat -disableMetrics
```

### Build on the command line

The CMake presets `windows-x64` and `windows-arm64` (`CMakePresets.json`)
contain all settings. They need two environment variables: `VCPKG_ROOT`
(the vcpkg folder) and `QT_ROOT_DIR` (the Qt folder of the compiler).

1. Open the *x64 Native Tools Command Prompt for VS 2022* (on Windows on
   Arm: *ARM64 Native Tools Command Prompt for VS 2022*) from the start
   menu and start PowerShell in it with `powershell`.
2. Set the environment variables (for this window only)

    ```powershell
    $env:VCPKG_ROOT = "$env:USERPROFILE\Documents\src\vcpkg"
    $env:QT_ROOT_DIR = "C:\Qt\6.12.1\msvc2022_64"    # ARM64: msvc2022_arm64
    $env:PATH = "$env:QT_ROOT_DIR\bin;$env:PATH"
    ```

3. Configure and build welle.io (ARM64: `windows-arm64`)

    ```powershell
    cd $env:USERPROFILE\Documents\src\welle.io
    cmake --preset windows-x64
    cmake --build --preset windows-x64
    ```

    The program is `build\windows-x64\welle-io.exe`; it runs with Qt on the
    `PATH` (step 2). CMake copies the DLLs of vcpkg next to it.

4. Run the tests (see [Tests](#tests)); the recordings need
   `-DWELLE_TEST_DATA_DIR=<folder of welle.io-test-data>` in step 3

    ```powershell
    ctest --test-dir build\windows-x64 -L "unit|backend" --output-on-failure
    ```

### Build with Qt Creator

1. Start Qt Creator and open `welle.io\CMakeLists.txt`. Qt Creator shows the
   presets of `CMakePresets.json` as kits.
2. Select *Windows x64 (MSVC, vcpkg)* or *Windows ARM64 (MSVC, vcpkg)* and
   set `VCPKG_ROOT` and `QT_ROOT_DIR` in *Projects → Build → Build
   Environment* (or as system environment variables before Qt Creator
   starts).
3. Build and run welle.io (*Ctrl+R*).

### Create the installer

`cmake --install` creates a folder that runs on a computer without Qt and
without Visual C++ redistributable: welle-io.exe, the DLLs of vcpkg, Qt with
its plugins and QML modules (`windeployqt`) and the Visual C++ runtime DLLs.
[Inno Setup](https://jrsoftware.org/isinfo.php) makes the installer from it
(`windows_installer.iss`):

```powershell
cmake --install build\windows-x64 --prefix installer
scripts\windows-check-dlls.ps1 installer x64
& "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" /DGitHash=$(git rev-parse --short HEAD) /DArch=x64 /DSourceDir=installer windows_installer.iss
```

`scripts\windows-check-dlls.ps1` checks that every DLL that the files import
is in the folder or part of Windows, and that all files are built for the
architecture (`x64` or `arm64`). GitHub Actions also adds Zadig to the
folder before running Inno Setup.

The installer can be used without admin rights ("Install for me only",
in `%LOCALAPPDATA%\Programs\welle.io`) or for all users (in Program Files).
On the command line, `/CURRENTUSER` or `/ALLUSERS` selects the mode.

To receive with an rtl-sdr stick, Windows needs the WinUSB driver, see
[rtl-sdr](../devices/rtl_sdr.md#windows-set-up).

## macOS

The CMake build is tested on the macOS 15 GitHub-hosted runners for both
Apple Silicon (ARM64) and Intel (AMD64/x86_64). Install the build dependencies
with [Homebrew](https://brew.sh/):

```sh
brew install cmake ninja qt fftw faad2 mpg123 lame librtlsdr dylibbundler
```

Configure and build the application bundle and the command line tool:

```sh
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt)" \
  -DRTLSDR=ON
cmake --build build --parallel
```

The resulting application is `build/welle-io.app`. To make a self-contained
bundle for another Mac, deploy its Qt and Homebrew libraries and apply an
ad-hoc signature:

```sh
scripts/macos-deploy.sh "$(brew --prefix qt)"
```

GitHub Actions performs this build and also tests the packages on newer
macOS versions. Each deployed application bundle is archived as
`YYYYMMDD_GITHASH_macOSVERSION_welle-io_ARCH.zip` and kept as a workflow
artifact. Pushes to `master` or branches starting with `next` also upload the
package to the nightly server when its credentials are configured. As these
CI packages use an ad-hoc signature, macOS may require the user to approve
them in *Privacy & Security* before opening. A stable release still requires
Developer ID signing and Apple notarization and remains a manual release
step.

## Android and FreeBSD

These operating systems are not maintained at the moment. You can find the
original build instructions in the old
[README.md](https://github.com/AlbrechtL/welle.io/blob/fdcd3c588a6e592b9640aad71648dcf6228fa98f/README.md).

## CMake

As an alternative to Qt Creator, CMake can be used to build welle.io after
installing the dependencies and cloning the repository. On Linux, you can
also use CMake to build [welle-cli](../user-guide/welle-cli.md), the command
line tool that does not require Qt.

1. Create a build directory inside the repository and change into it

    ```sh
    mkdir build
    cd build
    ```

2. Run CMake. To enable support for rtl-sdr add the flag `-DRTLSDR=1`
   (requires librtlsdr) and for SoapySDR add `-DSOAPYSDR=1` (requires
   SoapySDR compiled with support for each desired hardware, e.g. UHD for
   Ettus USRP, LimeSDR, Airspy or HackRF). By default, CMake builds both
   welle-io and welle-cli. Use `-DBUILD_WELLE_IO=OFF` or
   `-DBUILD_WELLE_CLI=OFF` to compile only the one you need.

    ```sh
    cmake ..
    ```

    or to enable support for both rtl-sdr and SoapySDR:

    ```sh
    cmake .. -DRTLSDR=1 -DSOAPYSDR=1
    ```

    If you wish to use KISS FFT instead of FFTW (e.g. to compare
    performance), use `-DKISS_FFT=ON`.

    !!! tip "Qt installed with the Qt online installer"
        The online installer does not put Qt into a system path, so CMake
        fails with `Could not find a package configuration file provided by
        "Qt6"`. Tell CMake where Qt is installed by setting
        `CMAKE_PREFIX_PATH` to the kit directory
        (`<Qt install dir>/<version>/<kit>`). The default install directory
        is `~/Qt`. (On Windows, use the presets, see [Windows 11](#windows-11).)

        Make sure the following components are selected in the installer for
        your Qt version: *Desktop (gcc_64 / macOS)* (contains the Qt
        Linguist tools that compile the translations), *Qt Multimedia* and
        *Qt Charts* (under *Additional Libraries*). You can add missing
        components later with the *Qt Maintenance Tool*.

        === "Linux"

            ```sh
            cmake .. -DCMAKE_PREFIX_PATH=$HOME/Qt/6.12.1/gcc_64
            ```

        === "macOS"

            ```sh
            cmake .. -DCMAKE_PREFIX_PATH=$HOME/Qt/6.12.1/macos
            ```

        Alternatively set the environment variable once:
        `export CMAKE_PREFIX_PATH=$HOME/Qt/6.12.1/gcc_64`. If you have
        changed the prefix path after a failed run, delete the `build`
        directory (or `CMakeCache.txt`) first, because CMake caches the
        failed lookup.

3. Run make (or use the created project file, depending on the selected
   generator)

    ```sh
    make
    ```

4. Install it (as super-user)

    ```sh
    make install
    ```

5. Run welle.io and enjoy it

## Tests

`-DBUILD_TESTS=ON` builds the automated tests; run them with
`ctest --test-dir build`. See
[src/tests/README.md](https://github.com/AlbrechtL/welle.io/blob/master/src/tests/README.md).

## Profiling

If you build with CMake and add `-DPROFILING=ON`, welle-io generates a few
`.csv` files and a graphviz `.dot` file that can be used to analyse and
understand which parts of the backend use CPU resources. Use
`dot -Tpdf profiling.dot > profiling.pdf` to generate a graph visualisation.
Search the source code for the `PROFILE()` macro to see where the profiling
marks are placed.

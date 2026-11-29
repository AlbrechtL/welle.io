; -- 64Bit.iss --
; Demonstrates installation of a program built for the x64 (a.k.a. AMD64)
; architecture.
; To successfully run this installation and the program it installs,
; you must have a "x64" edition of Windows.

; SEE THE DOCUMENTATION FOR DETAILS ON CREATING .ISS SCRIPT FILES!

; #define GitHash "unkonwn_git_hash" ; uncomment for debugging

; Architecture of the build: x64 or arm64 (ISCC /DArch=arm64), and the folder
; with the files to install ("cmake --install", see
; docs/development/building.md; ISCC /DSourceDir=...)
#ifndef Arch
  #define Arch "x64"
#endif
#ifndef SourceDir
  #define SourceDir "installer"
#endif
#if Arch == "x64"
  #define ArchAllowed "x64compatible"
#elif Arch == "arm64"
  #define ArchAllowed "arm64"
#else
  #error Arch must be x64 or arm64
#endif

[Setup]
AppName=welle.io
AppVersion=3.0-unstable-{#GitHash}
;AppVersion=2.7-{#GitHash}
WizardStyle=modern
DefaultDirName={autopf}\welle.io
DefaultGroupName=welle.io
UninstallDisplayIcon={app}\welle-io.exe
Compression=lzma2
SolidCompression=yes
OutputDir=.
; x64: runs on x64 and on Windows 11 on Arm (emulated), arm64: only on
; Windows on Arm. Both install in 64-bit mode (native Program Files and
; registry view).
ArchitecturesAllowed={#ArchAllowed}
ArchitecturesInstallIn64BitMode={#ArchAllowed}
OutputBaseFilename=welle-io_install_{#Arch}
LicenseFile=COPYING
SetupIconFile=src\welle-gui\icons\icon.ico
; welle.io needs no system-wide components (the Visual C++ runtime is in the
; installation folder), so it can be installed without admin rights:
; "Install for me only" installs to %LOCALAPPDATA%\Programs\welle.io
; ({autopf} = {userpf}), "Install for all users" to Program Files with
; admin rights. /CURRENTUSER and /ALLUSERS select the mode on the command
; line. An existing installation is updated in its mode (UsePreviousPrivileges,
; default yes), e.g. an installation of an older version in Program Files.
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline

[Files]
Source: "{#SourceDir}/*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[InstallDelete]
; Every installation brings the complete set of DLLs and Qt plugins. Remove
; the ones of the installed version first, so that no outdated plugin stays,
; e.g. a Qt plugin of the MinGW builds of older versions, which can't be used
; with the Visual C++ build of Qt.
Type: files; Name: "{app}\*.dll"
Type: filesandordirs; Name: "{app}\generic"
Type: filesandordirs; Name: "{app}\iconengines"
Type: filesandordirs; Name: "{app}\imageformats"
Type: filesandordirs; Name: "{app}\multimedia"
Type: filesandordirs; Name: "{app}\networkinformation"
Type: filesandordirs; Name: "{app}\platforminputcontexts"
Type: filesandordirs; Name: "{app}\platforms"
Type: filesandordirs; Name: "{app}\position"
Type: filesandordirs; Name: "{app}\qml"
Type: filesandordirs; Name: "{app}\qmltooling"
Type: filesandordirs; Name: "{app}\sqldrivers"
Type: filesandordirs; Name: "{app}\styles"
Type: filesandordirs; Name: "{app}\tls"
Type: filesandordirs; Name: "{app}\translations"
; The Visual C++ 2010 redistributable installer of older versions
Type: files; Name: "{app}\vcredist_x64_2010.exe"

[Icons]
Name: "{group}\welle.io"; Filename: "{app}\welle-io.exe"

[Run]
Filename: "{app}\welle-io.exe"; Description: "Start welle.io after finishing installation."; Flags: nowait postinstall skipifsilent

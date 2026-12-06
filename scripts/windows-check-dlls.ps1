# Check that the files of the Windows installer run on a plain Windows 10/11:
# every DLL that an .exe or .dll imports (also delay-loaded) must be part of
# the folder or of Windows itself, and every binary must be built for the
# architecture of the installer. Visual C++ runtimes (msvcp*, vcruntime*, ...)
# are not part of Windows: they must be in the folder, otherwise welle.io
# would need a VC++ redistributable (#939). They fail even if this machine has
# them installed (the GitHub runners do).
# Used by .github/workflows/windows.yml for the folder of "cmake --install"
# and for the installed welle.io.
#
# Usage: powershell -File scripts\windows-check-dlls.ps1 <folder> [x64|arm64]
# Reads the PE headers itself, needs no dumpbin or objdump.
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

param(
    [Parameter(Mandatory = $true)][string]$Folder,
    [ValidateSet("x64", "arm64")][string]$Arch = "x64"
)

$ErrorActionPreference = "Stop"
$Folder = (Resolve-Path $Folder).Path
$system32 = Join-Path $env:SystemRoot "System32"
$vcRuntime = '^(msvcp\d|msvcr\d|vcruntime|ucrtbased|concrt|vcomp|vccorlib|mfc\d|atl\d)'
$machines = @{ "x64" = 0x8664; "arm64" = 0xAA64 }

# Returns machine type and the names of all imported DLLs of a PE file
function Get-PeImports([string]$Path) {
    $b = [System.IO.File]::ReadAllBytes($Path)
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    if ([BitConverter]::ToUInt32($b, $pe) -ne 0x4550) { throw "$Path is no PE file" }
    $machine = [BitConverter]::ToUInt16($b, $pe + 4)
    $sectionCount = [BitConverter]::ToUInt16($b, $pe + 6)
    $optSize = [BitConverter]::ToUInt16($b, $pe + 20)
    $opt = $pe + 24
    $magic = [BitConverter]::ToUInt16($b, $opt)
    $dirs = if ($magic -eq 0x20B) { $opt + 112 } else { $opt + 96 }  # PE32+ / PE32
    $sections = $opt + $optSize

    $toOffset = {
        param([uint32]$rva)
        for ($i = 0; $i -lt $sectionCount; $i++) {
            $s = $sections + 40 * $i
            $va = [BitConverter]::ToUInt32($b, $s + 12)
            $size = [Math]::Max([BitConverter]::ToUInt32($b, $s + 8), [BitConverter]::ToUInt32($b, $s + 16))
            if ($rva -ge $va -and $rva -lt $va + $size) {
                return [int]($rva - $va + [BitConverter]::ToUInt32($b, $s + 20))
            }
        }
        return -1
    }
    $readString = {
        param([int]$offset)
        $end = $offset
        while ($b[$end] -ne 0) { $end++ }
        return [System.Text.Encoding]::ASCII.GetString($b, $offset, $end - $offset)
    }

    $names = @()
    # Import table (data directory 1): 20 byte descriptors, name RVA at +12
    # Delay import table (data directory 13): 32 byte descriptors, name RVA at +4
    foreach ($d in @(@{ Index = 1; Size = 20; Name = 12 }, @{ Index = 13; Size = 32; Name = 4 })) {
        $rva = [BitConverter]::ToUInt32($b, $dirs + 8 * $d.Index)
        if ($rva -eq 0) { continue }
        $offset = & $toOffset $rva
        if ($offset -lt 0) { continue }
        while ($true) {
            $nameRva = [BitConverter]::ToUInt32($b, $offset + $d.Name)
            if ($nameRva -eq 0) { break }
            $names += & $readString (& $toOffset $nameRva)
            $offset += $d.Size
        }
    }
    return @{ Machine = $machine; Imports = $names }
}

# zadig is a self-contained x86 tool which is only started by the user
$binaries = Get-ChildItem -Path $Folder -Recurse -File -Include *.dll, *.exe |
    Where-Object { $_.Name -notlike "zadig*.exe" -and $_.Name -notlike "unins*.exe" }
$shipped = @{}
foreach ($b in $binaries) { $shipped[$b.Name.ToLower()] = $true }

$errors = @()
foreach ($b in $binaries) {
    $file = $b.FullName.Substring($Folder.Length + 1)
    $pe = Get-PeImports $b.FullName
    if ($pe.Machine -ne $machines[$Arch]) {
        $errors += "$file is built for machine type 0x{0:X4}, not for $Arch" -f $pe.Machine
    }
    foreach ($dll in $pe.Imports) {
        $name = $dll.ToLower()
        if ($shipped.ContainsKey($name)) { continue }
        if ($name -match '^(api|ext)-ms-win-') { continue }
        if ($name -match $vcRuntime) {
            $errors += "$file needs $dll (Visual C++ runtime, not part of Windows and not in the folder)"
        } elseif (-not (Test-Path (Join-Path $system32 $dll))) {
            $errors += "$file needs $dll, which is neither in the folder nor in Windows"
        }
    }
}

Write-Host "Checked $($binaries.Count) files ($Arch) in $Folder"
if ($binaries.Count -eq 0) { Write-Host "::error::No binaries in $Folder"; exit 1 }
if ($errors) {
    $errors | Sort-Object -Unique | ForEach-Object { Write-Host "::error::$_" }
    exit 1
}
Write-Host "All imported DLLs are part of the folder or of Windows"
exit 0

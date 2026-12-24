# SPDX-License-Identifier: MPL-2.0
# Writes bin\THIRD-PARTY-NOTICES.txt into a staged folder from what is
# really in it (tools/package-windows.cmd runs it for the GitHub zip): every
# Qt library and plugin windeployqt put there, Qt's FFmpeg when it came
# along, the VC runtime the zip carries beside the programs, and the fonts
# with their licence files. Nothing is listed that the folder does not hold,
# and nothing it holds is left out: a library no rule below knows is listed
# by its file name under "Not yet named" and printed as a WARNING (with
# -Strict, or USHELLNT_NOTICES_STRICT=1, the script fails instead), so a new
# dependency is named before a release ships with it.
#
#   tools\third-party-notices.ps1 -Stage <stage> [-Strict]
#
# The licence texts themselves are in bin\LICENSES (LGPL-3.0, the GPL-3.0
# it builds on, LGPL-2.1) and beside each font; LICENSING.md says why.
param([Parameter(Mandatory)][string]$Stage, [switch]$Strict)

$ErrorActionPreference = 'Stop'
$bin = Join-Path (Resolve-Path $Stage).Path 'bin'
if (-not (Test-Path (Join-Path $bin 'ushellnt.exe'))) { throw "no bin\ushellnt.exe in $Stage" }

function Get-Version([string]$path) {
    $v = (Get-Item -LiteralPath $path).VersionInfo
    if ($v.ProductVersion) { return $v.ProductVersion.Trim() }
    return ''
}

$qtCore = Join-Path $bin 'Qt6Core.dll'
$qtVersion = ''
if (Test-Path $qtCore) { $qtVersion = Get-Version $qtCore }

# Our own programs and libraries: the shell's, under MPL-2.0 (bin\LICENSE).
$ours = '^(ushellnt.*|.*provider.*|ushellnt_.*)\.(exe|dll)$'
$vc = '^(vcruntime140(_1)?|msvcp140(_1|_2|_atomic_wait|_codecvt_ids)?|concrt140|vccorlib140)\.dll$'
$ffmpeg = '^(av(codec|format|util|filter|device)|sw(resample|scale))-\d+\.dll$'

$qt = New-Object System.Collections.Generic.List[string]
$vcFound = New-Object System.Collections.Generic.List[string]
$ffFound = New-Object System.Collections.Generic.List[string]
$unknown = New-Object System.Collections.Generic.List[string]
foreach ($f in Get-ChildItem -LiteralPath $bin -Recurse -File -Include *.dll, *.exe | Sort-Object FullName) {
    $rel = $f.FullName.Substring($bin.Length + 1)
    $n = $f.Name.ToLower()
    if ($rel -like 'plugins\*' -or $rel -like 'themes\*' -or $rel -like 'qml\UShellNT\*') { continue } # the shell's own (MPL-2.0)
    if ($n -match $ours) { continue }
    if ($n -match $vc) { $vcFound.Add($f.Name); continue }
    if ($n -match $ffmpeg) { $ffFound.Add($f.Name); continue }
    if ($n -like 'qt6*' -or $rel -like 'qtplugins\*' -or $rel -like 'qml\*') { $qt.Add($rel); continue }
    $unknown.Add($rel)
}
if ($unknown.Count) {
    $what = "not named in tools\third-party-notices.ps1 (add a rule and its licence): " + ($unknown -join ', ')
    if ($Strict -or $env:USHELLNT_NOTICES_STRICT -eq '1') { throw $what }
    Write-Output "WARNING $what"
}

$lines = New-Object System.Collections.Generic.List[string]
$lines.Add('Third-party software in this folder')
$lines.Add('===================================')
$lines.Add('')
$lines.Add('uShellNT itself is MPL-2.0 (LICENSE). These parts keep their own licences;')
$lines.Add('this list is written from the files the folder holds when it is packed.')
$lines.Add('')
if ($qt.Count) {
    $lines.Add("Qt $qtVersion - The Qt Company Ltd and other contributors")
    $lines.Add('  Licence: LGPL-3.0 (LICENSES\LGPL-3.0-only.txt, built on LICENSES\GPL-3.0-only.txt).')
    $lines.Add('  Linked dynamically: you may replace these libraries with your own build of')
    $lines.Add("  the same Qt version. Source: https://download.qt.io/archive/qt/ ($qtVersion)")
    $lines.Add("  $($qt.Count) files: Qt's libraries (Qt6*.dll), its plugins (qtplugins\) and QML modules (qml\).")
    $lines.Add('')
}
if ($ffFound.Count) {
    $lines.Add("FFmpeg, as built and shipped by Qt Multimedia")
    $lines.Add('  Licence: LGPL-2.1-or-later (LICENSES\LGPL-2.1-or-later.txt). Source: https://ffmpeg.org/')
    $lines.Add('  Files: ' + ($ffFound -join ', '))
    $lines.Add('')
}
if ($vcFound.Count) {
    $vcVersion = Get-Version (Join-Path $bin $vcFound[0])
    $lines.Add("Microsoft Visual C++ runtime $vcVersion")
    $lines.Add("  Redistributed beside the programs under the Visual Studio licence terms for")
    $lines.Add("  Distributable Code (the files of Visual Studio's redist folder, unmodified).")
    $lines.Add('  Files: ' + ($vcFound -join ', '))
    $lines.Add('')
}
$fonts = Join-Path $bin 'fonts'
if (Test-Path $fonts) {
    foreach ($licence in Get-ChildItem -LiteralPath $fonts -Filter '*-LICENSE.txt' | Sort-Object Name) {
        $font = $licence.Name.Substring(0, $licence.Name.Length - '-LICENSE.txt'.Length)
        $lines.Add("Font: $font")
        $lines.Add("  Licence: SIL Open Font License 1.1 (fonts\$($licence.Name)), shipped unmodified.")
        $lines.Add('')
    }
}
if ($unknown.Count) {
    $lines.Add('Not yet named (each keeps its maker''s licence; to be listed here by name)')
    foreach ($u in $unknown) { $lines.Add("  $u") }
    $lines.Add('')
}
[IO.File]::WriteAllText((Join-Path $bin 'THIRD-PARTY-NOTICES.txt'), ($lines -join "`r`n") + "`r`n")
Write-Output "THIRD-PARTY-NOTICES.txt: Qt $($qt.Count) files, FFmpeg $($ffFound.Count), VC runtime $($vcFound.Count)"

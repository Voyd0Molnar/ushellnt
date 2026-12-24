# SPDX-License-Identifier: MPL-2.0
# Zips a folder the same way every time (tools/package-windows.cmd, the
# GitHub zip): the entries in ordinal order of their paths, "/" in their
# names (Windows PowerShell 5.1's Compress-Archive writes "\", which other
# unzip tools keep as part of a file's name), and one fixed time on every
# entry instead of whenever the build wrote the file. The same stage gives
# the same zip, byte for byte, and so the same SHA-256 - what the .sha256
# beside it promises. (Whether the stage itself is the same from one build
# to the next is MSVC's and windeployqt's matter.)
#
#   tools\zip-deterministic.ps1 -Folder <dir> -Zip <file> [-Source <repo>]
#
# The time: SOURCE_DATE_EPOCH (seconds since 1970, the reproducible-builds
# convention) if set, else the source's last commit (git), else 2026-01-01.
# The folder's own name is the zip's top folder.
param(
    [Parameter(Mandatory)][string]$Folder,
    [Parameter(Mandatory)][string]$Zip,
    [string]$Source = "$PSScriptRoot\.."
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$Folder = (Resolve-Path $Folder).Path.TrimEnd('\')
$top = Split-Path -Leaf $Folder

$epoch = 0
if ($env:SOURCE_DATE_EPOCH) { $epoch = [long]$env:SOURCE_DATE_EPOCH }
if ($epoch -le 0) {
    $git = Get-Command git -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($git -and (Test-Path (Join-Path $Source '.git'))) {
        $out = & $git.Source -C $Source log -1 --format=%ct 2>$null
        if ($LASTEXITCODE -eq 0 -and $out) { $epoch = [long]($out | Select-Object -First 1) }
    }
}
$when = [DateTimeOffset]::new(2026, 1, 1, 0, 0, 0, [TimeSpan]::Zero)
if ($epoch -gt 0) { $when = [DateTimeOffset]::FromUnixTimeSeconds($epoch) }
# A ZIP keeps local DOS time from 1980 with two-second steps; even seconds
# and no offset make every machine write the same bytes.
$when = [DateTimeOffset]::new($when.Year, $when.Month, $when.Day, $when.Hour, $when.Minute,
    $when.Second - ($when.Second % 2), [TimeSpan]::Zero)

$files = Get-ChildItem -LiteralPath $Folder -Recurse -File | ForEach-Object {
    [pscustomobject]@{ Path = $_.FullName; Name = ($top + '/' + $_.FullName.Substring($Folder.Length + 1).Replace('\', '/')) }
}
$sorted = [System.Collections.Generic.List[object]]::new()
foreach ($f in $files) { $sorted.Add($f) }
$sorted.Sort([Comparison[object]] { param($a, $b) [string]::CompareOrdinal($a.Name, $b.Name) })

if (Test-Path -LiteralPath $Zip) { Remove-Item -LiteralPath $Zip }
$stream = [IO.File]::Open($Zip, [IO.FileMode]::CreateNew)
try {
    $archive = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($f in $sorted) {
            $entry = $archive.CreateEntry($f.Name, [IO.Compression.CompressionLevel]::Optimal)
            $entry.LastWriteTime = $when
            $in = [IO.File]::OpenRead($f.Path)
            $out = $entry.Open()
            try { $in.CopyTo($out) } finally { $out.Dispose(); $in.Dispose() }
        }
    }
    finally { $archive.Dispose() }
}
finally { $stream.Dispose() }
Write-Output ("{0} files, every entry dated {1:yyyy-MM-dd HH:mm:ss}" -f $sorted.Count, $when)

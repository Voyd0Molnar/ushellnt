# SPDX-License-Identifier: MPL-2.0
# Mirrors a source tree (e.g. on a share) into a local folder by content:
# a file is copied only when it is new or its bytes differ, and the copy gets
# the current time. Unchanged files keep their old time, so an incremental
# build recompiles only what changed - even when the share reports file times
# hours off. Files gone from the source are deleted, and folders left empty.
# Folders named build* and .git are left out.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File sync-tree.ps1 <from> <to>
param([Parameter(Mandatory)][string]$From, [Parameter(Mandatory)][string]$To)
$ErrorActionPreference = 'Stop'

# build* names folders only: a file such as tools\build-windows.cmd is copied (it was not,
# and the VM built with its first version for weeks).
$skipFile = '(^|\\)(build[^\\]*\\|\.git(\\|$))'
$skipFolder = '(^|\\)(build[^\\]*|\.git)(\\|$)'
# Each side's base as Get-Item spells it, the same way its files' FullName
# is spelled (a share path, '..' and 8.3 names included).
$from = (Get-Item -LiteralPath $From -Force).FullName.TrimEnd('\')
New-Item -ItemType Directory -Force -Path $To | Out-Null
$to = (Get-Item -LiteralPath $To -Force).FullName.TrimEnd('\')
function Relative([string]$full, [string]$base) {
    if ($full.StartsWith($base + '\', [StringComparison]::OrdinalIgnoreCase)) {
        return $full.Substring($base.Length + 1)
    }
    throw "sync: $full is not under $base"
}
$now = Get-Date
$copied = 0; $deleted = 0
$seen = @{}

foreach ($f in Get-ChildItem -LiteralPath $from -Recurse -File -Force) {
    $rel = Relative $f.FullName $from
    if ($rel -match $skipFile) { continue }
    $seen[$rel.ToLowerInvariant()] = $true
    $dest = Join-Path $to $rel
    $same = $false
    if (Test-Path -LiteralPath $dest -PathType Leaf) {
        $d = Get-Item -LiteralPath $dest -Force
        if ($d.Length -eq $f.Length) {
            $same = (Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash -eq
                    (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash
        }
    }
    if (-not $same) {
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dest) | Out-Null
        Copy-Item -LiteralPath $f.FullName -Destination $dest -Force
        (Get-Item -LiteralPath $dest -Force).LastWriteTime = $now
        $copied++
    }
}

foreach ($d in Get-ChildItem -LiteralPath $to -Recurse -File -Force) {
    $rel = Relative $d.FullName $to
    if ($rel -match $skipFile) { continue }
    if (-not $seen.ContainsKey($rel.ToLowerInvariant())) {
        Remove-Item -LiteralPath $d.FullName -Force
        $deleted++
    }
}

# Folders left empty (a plugin removed from the tree) go too: a folder of its
# own is what the plugin checks walk.
foreach ($d in Get-ChildItem -LiteralPath $to -Recurse -Directory -Force |
         Sort-Object { $_.FullName.Length } -Descending) {
    $rel = Relative $d.FullName $to
    if ($rel -match $skipFolder) { continue }
    if (-not (Get-ChildItem -LiteralPath $d.FullName -Force | Select-Object -First 1)) {
        Remove-Item -LiteralPath $d.FullName -Force
    }
}

Write-Output "sync: $copied copied, $deleted deleted"

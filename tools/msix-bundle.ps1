# SPDX-License-Identifier: MPL-2.0
# Bundles the MSIX of each architecture into what the Store takes (run
# through tools/msix-bundle.cmd; ROADMAP 1.0):
#  1. finds ushellnt-<version>-<arch>.msix of each -Arch in its output folder
#     (tools/msix-windows.cmd -Arch <arch> made them), all of one version;
#  2. MakeAppx bundle: ushellnt-<version>.msixbundle, one download that
#     Windows installs the right architecture from;
#  3. the .msixupload for Partner Center: a zip of the bundle and each
#     architecture's .appxsym (the PDBs, for the Store's crash reports);
#  4. signs the bundle only when given a .pfx, for a local test install.
# Prints "BUNDLE <file>" and "UPLOAD <file>", or stops at the first error.
param(
    # One string, x64,arm64 (powershell -File passes no arrays).
    [string]$Arch = 'x64,arm64',
    [string]$X64Out = "$env:LOCALAPPDATA\ushellnt-package",
    [string]$Arm64Out = "$env:LOCALAPPDATA\ushellnt-package\arm64",
    [string]$Out = "$env:LOCALAPPDATA\ushellnt-package\bundle",
    [string]$Version = '',
    [string]$Pfx = ''
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'pe.ps1')
$Arch = @($Arch -split '[,\s]+' | Where-Object { $_ } | ForEach-Object { $_.ToLower() } | Sort-Object -Unique)
foreach ($a in $Arch) { if ($a -notin 'x64', 'arm64') { throw "unknown architecture $a (x64, arm64)" } }
if (-not $Arch) { throw 'no architecture given' }

# 1. One package per architecture, all of one version: the given one, or
# the newest each folder has.
$packages = @()
foreach ($a in $Arch) {
    $dir = if ($a -eq 'x64') { $X64Out } else { $Arm64Out }
    $pattern = if ($Version) { "ushellnt-$Version-$a.msix" } else { "ushellnt-*-$a.msix" }
    $found = Get-ChildItem $dir -File -Filter $pattern -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match '^ushellnt-(\d+\.\d+\.\d+\.\d+)-' } |
        Sort-Object { [version]($_.Name -replace '^ushellnt-([\d.]+)-.*$', '$1') } -Descending |
        Select-Object -First 1
    if (-not $found) { throw "no $pattern in ${dir}: run tools\msix-windows.cmd -Arch $a" }
    $packages += [pscustomobject]@{
        Arch = $a; File = $found.FullName
        Version = $found.Name -replace '^ushellnt-([\d.]+)-.*$', '$1'
    }
}
$versions = @($packages | ForEach-Object Version | Sort-Object -Unique)
if ($versions.Count -ne 1) {
    $packages | ForEach-Object { Write-Output "  $($_.Arch): $($_.File)" }
    throw "the packages are of different versions ($($versions -join ', ')): build them from one commit"
}
$Version = $versions[0]

# One identity: every architecture's package must name the same Name and
# Publisher (a test build of one and a Store build of the other would make a
# bundle the Store refuses). A test identity is fine for a local install,
# but the Store would refuse it: say so before the upload is made.
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
function Get-PackageIdentity([string]$file) {
    $zip = [IO.Compression.ZipFile]::OpenRead($file)
    try {
        $entry = $zip.GetEntry('AppxManifest.xml')
        if (-not $entry) { throw "no AppxManifest.xml in $file" }
        $reader = New-Object IO.StreamReader($entry.Open(), [Text.Encoding]::UTF8)
        try { $xml = [xml]$reader.ReadToEnd() } finally { $reader.Dispose() }
        return $xml.Package.Identity
    } finally { $zip.Dispose() }
}
$identities = @($packages | ForEach-Object {
    $id = Get-PackageIdentity $_.File
    [pscustomobject]@{ Arch = $_.Arch; Name = $id.Name; Publisher = $id.Publisher }
})
if (@($identities | ForEach-Object { "$($_.Name)|$($_.Publisher)" } | Sort-Object -Unique).Count -ne 1) {
    $identities | ForEach-Object { Write-Output "  $($_.Arch): $($_.Name), $($_.Publisher)" }
    throw 'the packages have different identities: pack each with the same -Name and -Publisher'
}
if ($identities[0].Publisher -eq 'CN=uShellNT Test') {
    Write-Output "warning: the packages have the local test identity ($($identities[0].Name)); the Store takes only Partner Center's (packaging\store\README.md)"
}

# The SDK's tools, as tools\msix-windows.ps1 finds them.
$kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
$hostDirs = if ((Get-OsArch) -eq 'arm64') { @('arm64', 'x64') } else { @('x64') }
$sdkBin = Get-ChildItem $kits -Directory -Filter '10.*' -ErrorAction SilentlyContinue |
    Sort-Object { [version]$_.Name } -Descending |
    ForEach-Object { $v = $_.FullName; $hostDirs | ForEach-Object { Join-Path $v $_ } } |
    Where-Object { Test-Path (Join-Path $_ 'makeappx.exe') } | Select-Object -First 1
if (-not $sdkBin) { throw "no Windows SDK with makeappx.exe under $kits" }
$makeappx = Join-Path $sdkBin 'makeappx.exe'
$signtool = Join-Path $sdkBin 'signtool.exe'

# 2. The bundle, from a folder holding just these packages.
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$content = Join-Path $Out 'content'
if (Test-Path $content) { Remove-Item $content -Recurse -Force }
New-Item -ItemType Directory -Path $content | Out-Null
foreach ($p in $packages) { Copy-Item $p.File $content }
$tag = ($packages | ForEach-Object Arch) -join '_'
$bundle = Join-Path $Out ('ushellnt-{0}-{1}.msixbundle' -f $Version, $tag)
& $makeappx bundle /d $content /p $bundle /bv $Version /o
if ($LASTEXITCODE -ne 0) { throw "makeappx bundle failed ($LASTEXITCODE)" }

# 4. (before the upload is zipped) A local test signature, only when asked
# for; the Store signs what it publishes itself.
if ($Pfx) {
    if (-not $env:USHELLNT_PFX_PASSWORD) { throw 'set USHELLNT_PFX_PASSWORD for the .pfx' }
    & $signtool sign /fd SHA256 /a /f $Pfx /p $env:USHELLNT_PFX_PASSWORD $bundle
    if ($LASTEXITCODE -ne 0) { throw "signtool failed ($LASTEXITCODE)" }
}
Write-Output ('BUNDLE {0} ({1:N1} MB)' -f $bundle, ((Get-Item $bundle).Length / 1MB))

# 3. The upload: the bundle and the symbols of each architecture.
$upload = Join-Path $Out ('ushellnt-{0}-{1}.msixupload' -f $Version, $tag)
$files = Join-Path $Out 'upload'
if (Test-Path $files) { Remove-Item $files -Recurse -Force }
New-Item -ItemType Directory -Path $files | Out-Null
Copy-Item $bundle $files
foreach ($p in $packages) {
    $sym = [IO.Path]::ChangeExtension($p.File, '.appxsym')
    if (Test-Path $sym) { Copy-Item $sym $files }
    else { Write-Output "warning: no $sym, the Store gets no symbols for $($p.Arch)" }
}
if (Test-Path $upload) { Remove-Item $upload -Force }
[IO.Compression.ZipFile]::CreateFromDirectory($files, $upload, [IO.Compression.CompressionLevel]::NoCompression, $false)
Remove-Item $files, $content -Recurse -Force
Write-Output ('UPLOAD {0} ({1:N1} MB)' -f $upload, ((Get-Item $upload).Length / 1MB))

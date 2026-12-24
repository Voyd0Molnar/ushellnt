# SPDX-License-Identifier: MPL-2.0
# Packs a folder staged by tools/package-windows.cmd into an MSIX (run
# through tools/msix-windows.cmd; ROADMAP 1.0):
#  1. copies the stage into a layout folder, with Assets\ made by
#     ushellnt-msix-assets from one square picture (the icon is one file);
#  2. fills packaging\windows\AppxManifest.xml.in;
#  3. MakePri (resources.pri: which Assets picture for which scale and size),
#     then MakeAppx pack, from the newest Windows 10/11 SDK;
#  4. signs it only for a local test: with a .pfx (-Pfx; its subject must be
#     the manifest's Publisher) or with -TestSign, a self-made certificate
#     for $Publisher kept in the current user's own store (Cert:\CurrentUser\My,
#     made once, nothing written to the machine's stores). Trusting it is the
#     user's step: the script prints the command. The Store signs the real
#     package itself;
#  5. zips the PDBs into an .appxsym beside it, for the Store's crash
#     reports (tools/msix-bundle.cmd puts it into the .msixupload).
# -Arch arm64 packs the arm64 stage (package-windows.cmd arm64): by default
# from %LOCALAPPDATA%\ushellnt-package\arm64, with the pictures made by the
# x64 package's ushellnt-msix-assets (-ToolsOut), which runs on this machine.
# The password of the .pfx comes from USHELLNT_PFX_PASSWORD, never from the
# command line. Prints "MSIX <file>" or stops at the first error.
param(
    [string]$Out = '',
    [string]$Source = "$PSScriptRoot\..",
    [string]$QtDir = 'C:\Qt\6.8.3\msvc2022_64',
    [string]$Icon = '',
    [string]$Name = 'uShellNT.Test',
    [string]$Publisher = 'CN=uShellNT Test',
    [string]$PublisherDisplay = 'uShellNT (test build)',
    # The app's name, exactly as reserved in Partner Center. The micro sign
    # is built from its code: Windows PowerShell 5.1 reads a .ps1 without a
    # BOM as ANSI, which would mangle it.
    [string]$DisplayName = "$([char]0x00B5)ShellNT",
    [ValidateSet('x64', 'arm64')][string]$Arch = 'x64',
    [string]$Version = '',
    [switch]$NoNotifications,
    [string]$Pfx = '',
    [switch]$TestSign,
    [string]$ToolsOut = "$env:LOCALAPPDATA\ushellnt-package"
)

$ErrorActionPreference = 'Stop'
if ($Pfx -and $TestSign) { throw 'give either -Pfx or -TestSign, not both' }
. (Join-Path $PSScriptRoot 'pe.ps1')
$Source = (Resolve-Path $Source).Path
if (-not $Out) {
    $Out = Join-Path $env:LOCALAPPDATA $(if ($Arch -eq 'x64') { 'ushellnt-package' } else { "ushellnt-package\$Arch" })
}
$Out = (Resolve-Path $Out).Path
$stage = Join-Path $Out 'stage'
if (-not (Test-Path (Join-Path $stage 'bin\ushellnt-guard.exe'))) {
    throw "no stage in ${Out}: run tools\package-windows.cmd $Arch first"
}
# Only the Store's edition goes into the MSIX (docs/store-compliance.md):
# the GitHub edition has what the Store would refuse.
$editionFile = Join-Path $stage 'bin\edition'
$edition = if (Test-Path $editionFile) { (Get-Content -Raw $editionFile).Trim() } else { 'store' }
if ($edition -ne 'store') {
    throw "the stage in $Out is the $edition edition: the MSIX takes the Store's only (tools\package-windows.cmd $Arch store)"
}
# The stage must be what the manifest will say it is: every program and DLL
# built for -Arch (an x64 Qt DLL in an arm64 package would not load).
$wrong = Get-ChildItem -Recurse -File $stage -Include *.exe, *.dll |
    Where-Object { (Get-PeMachine $_.FullName) -ne $Arch }
if ($wrong) {
    $wrong | Select-Object -First 10 | ForEach-Object { Write-Output ('  {0}: {1}' -f $_.FullName.Substring($stage.Length + 1), (Get-PeMachine $_.FullName)) }
    throw "$(@($wrong).Count) files in $stage are not built for $Arch"
}
if (-not $Icon) { $Icon = Join-Path $Source 'assets\brand\ushellnt-logo.svg' }

# The version: CMake's project() version, with .0 for the Store's last part.
if (-not $Version) {
    $m = Select-String -Path (Join-Path $Source 'CMakeLists.txt') -Pattern 'project\(\s*ushellnt\s+VERSION\s+(\d+)\.(\d+)\.(\d+)'
    if (-not $m) { throw 'no project(ushellnt VERSION x.y.z) in CMakeLists.txt' }
    $g = $m.Matches[0].Groups
    $Version = '{0}.{1}.{2}.0' -f $g[1].Value, $g[2].Value, $g[3].Value
}

# The newest SDK's tools for this machine (they pack any architecture):
# arm64 ones on Windows on ARM when the SDK has them, else x64.
$kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
$hostDirs = if ((Get-OsArch) -eq 'arm64') { @('arm64', 'x64') } else { @('x64') }
$sdkBin = Get-ChildItem $kits -Directory -Filter '10.*' -ErrorAction SilentlyContinue |
    Sort-Object { [version]$_.Name } -Descending |
    ForEach-Object { $v = $_.FullName; $hostDirs | ForEach-Object { Join-Path $v $_ } } |
    Where-Object { Test-Path (Join-Path $_ 'makeappx.exe') } | Select-Object -First 1
$sdkHelp = 'add a Windows 11 SDK (10.0.22621 or later) in the Visual Studio Installer: Modify - Individual components - "Windows 11 SDK"'
if (-not $sdkBin) { throw "no Windows SDK with makeappx.exe under ${kits}: $sdkHelp" }
$makeappx = Join-Path $sdkBin 'makeappx.exe'
$makepri = Join-Path $sdkBin 'makepri.exe'
$signtool = Join-Path $sdkBin 'signtool.exe'
$needed = @($makepri) + $(if ($Pfx -or $TestSign) { @($signtool) } else { @() })
foreach ($t in $needed) {
    if (-not (Test-Path $t)) { throw "no $t (the SDK in $sdkBin is incomplete): $sdkHelp" }
}

# The VC runtime framework's MinVersion, from the SDK that ships it.
$vclibsMin = '14.0.33519.0'
$sdkManifest = Join-Path ${env:ProgramFiles(x86)} 'Microsoft SDKs\Windows Kits\10\ExtensionSDKs\Microsoft.VCLibs.Desktop\14.0\SDKManifest.xml'
if (Test-Path $sdkManifest) {
    $retail = ([xml](Get-Content $sdkManifest -Raw)).FileList.'FrameworkIdentity-Retail'
    if ($retail -match 'MinVersion\s*=\s*([\d.]+)') { $vclibsMin = $Matches[1] }
} else {
    # Programs built with a newer toolset than the runtime they load can
    # crash (VS 17.10's std::mutex change): check the toolset in the VM.
    Write-Output "warning: no $sdkManifest, VCLibs MinVersion stays $vclibsMin - it must not be older than the VC toolset the stage was built with"
}

# 1. The layout: the stage, the pictures, the manifest.
$layout = Join-Path $Out 'msix-layout'
if (Test-Path $layout) { Remove-Item $layout -Recurse -Force }
robocopy $stage $layout /MIR /NFL /NDL /NJH /NJS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE)" }
$assets = Join-Path $layout 'Assets'
# The pictures' tool runs here: this package's own build when it can run on
# this machine, else the x64 package's (-ToolsOut) with the x64 Qt (-QtDir).
$tool = Join-Path $Out 'build\bin\ushellnt-msix-assets.exe'
if (-not ((Test-Path $tool) -and (Test-CanRun (Get-PeMachine $tool)))) {
    $tool = Join-Path $ToolsOut 'build\bin\ushellnt-msix-assets.exe'
}
if (-not (Test-Path $tool)) { throw "no ${tool}: package-windows.cmd (x64) builds it (USHELLNT_PACKAGING_TOOLS)" }
$env:PATH = "$QtDir\bin;$env:PATH"
& $tool $Icon $assets
if ($LASTEXITCODE -ne 0) { throw "ushellnt-msix-assets failed ($LASTEXITCODE)" }

# 2. The manifest (UTF-8: the display name has a micro sign).
$utf8 = New-Object Text.UTF8Encoding $false
$text = [IO.File]::ReadAllText((Join-Path $Source 'packaging\windows\AppxManifest.xml.in'), $utf8)
# Windows' notifications in the Control Center (ushellnt.notifications);
# -NoNotifications leaves the capability out.
$capability = if ($NoNotifications) { '' } else { '<uap3:Capability Name="userNotificationListener" />' }
# The oldest Windows: Qt 6.8 runs on Windows 10 1809 (x64) and on Windows 11
# only on ARM.
$minVersion = if ($Arch -eq 'arm64') { '10.0.22000.0' } else { '10.0.17763.0' }
$values = @{
    '@NAME@' = $Name; '@PUBLISHER@' = $Publisher; '@PUBLISHER_DISPLAY@' = $PublisherDisplay
    '@DISPLAY_NAME@' = $DisplayName; '@MIN_VERSION@' = $minVersion
    '@VERSION@' = $Version; '@ARCH@' = $Arch; '@VCLIBS_MIN@' = $vclibsMin
}
foreach ($k in $values.Keys) { $text = $text.Replace($k, [Security.SecurityElement]::Escape($values[$k])) }
$text = $text.Replace('@NOTIFICATIONS@', $capability)
if ($text -match '@[A-Z_]+@') { throw "manifest value not filled: $($Matches[0])" }
$manifest = Join-Path $layout 'AppxManifest.xml'
[IO.File]::WriteAllText($manifest, $text, $utf8)

# 3. resources.pri, then the package.
$priConfig = Join-Path $Out 'priconfig.xml'
& $makepri createconfig /cf $priConfig /dq en-US /pv 10.0.0 /o | Out-Null
if ($LASTEXITCODE -ne 0) { throw "makepri createconfig failed ($LASTEXITCODE)" }
& $makepri new /pr $layout /cf $priConfig /mn $manifest /of (Join-Path $layout 'resources.pri') /o | Out-Null
if ($LASTEXITCODE -ne 0) { throw "makepri new failed ($LASTEXITCODE)" }
$msix = Join-Path $Out ('ushellnt-{0}-{1}.msix' -f $Version, $Arch)
& $makeappx pack /d $layout /p $msix /o
if ($LASTEXITCODE -ne 0) { throw "makeappx pack failed ($LASTEXITCODE)" }

# 4. A local test signature, only when asked for.
if ($Pfx) {
    if (-not $env:USHELLNT_PFX_PASSWORD) { throw 'set USHELLNT_PFX_PASSWORD for the .pfx' }
    & $signtool sign /fd SHA256 /a /f $Pfx /p $env:USHELLNT_PFX_PASSWORD $msix
    if ($LASTEXITCODE -ne 0) { throw "signtool failed ($LASTEXITCODE): the certificate's subject must be $Publisher" }
}
$trustHint = $null
if ($TestSign) {
    # A code-signing certificate for $Publisher in the user's own store,
    # made once and used again; never written to the machine's stores.
    $friendly = 'uShellNT local test signing'
    $cert = Get-ChildItem Cert:\CurrentUser\My |
        Where-Object { $_.Subject -eq $Publisher -and $_.FriendlyName -eq $friendly -and $_.NotAfter -gt (Get-Date).AddDays(7) -and $_.HasPrivateKey } |
        Sort-Object NotAfter -Descending | Select-Object -First 1
    if (-not $cert) {
        $cert = New-SelfSignedCertificate -Type Custom -Subject $Publisher -KeyUsage DigitalSignature `
            -FriendlyName $friendly -CertStoreLocation 'Cert:\CurrentUser\My' -NotAfter (Get-Date).AddYears(1) `
            -TextExtension @('2.5.29.37={text}1.3.6.1.5.5.7.3.3', '2.5.29.19={text}')
        Write-Output "made a test certificate $($cert.Thumbprint) for $Publisher in Cert:\CurrentUser\My"
    }
    & $signtool sign /fd SHA256 /sha1 $cert.Thumbprint /s My $msix
    if ($LASTEXITCODE -ne 0) { throw "signtool failed ($LASTEXITCODE) with the test certificate $($cert.Thumbprint)" }
    $cer = [IO.Path]::ChangeExtension($msix, '.cer')
    Export-Certificate -Cert $cert -FilePath $cer -Type CERT | Out-Null
    $trustHint = $cer
}

# 5. The symbols: an .appxsym is a zip of the PDBs.
$symbols = Join-Path $Out 'symbols'
$appxsym = [IO.Path]::ChangeExtension($msix, '.appxsym')
if (Test-Path $appxsym) { Remove-Item $appxsym -Force }
if (Get-ChildItem $symbols -Filter *.pdb -ErrorAction SilentlyContinue) {
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::CreateFromDirectory($symbols, $appxsym, [IO.Compression.CompressionLevel]::Optimal, $false)
    Write-Output ('SYMBOLS {0} ({1:N1} MB)' -f $appxsym, ((Get-Item $appxsym).Length / 1MB))
} else {
    Write-Output "warning: no PDBs in $symbols, no .appxsym"
}
Write-Output ('MSIX {0} ({1:N1} MB)' -f $msix, ((Get-Item $msix).Length / 1MB))
if ($trustHint) {
    # Installing it is the user's step: trusting the certificate needs an
    # elevated PowerShell (the machine's Trusted People), then the VC runtime
    # framework the manifest depends on comes along.
    $vclibs = Join-Path ${env:ProgramFiles(x86)} "Microsoft SDKs\Windows Kits\10\ExtensionSDKs\Microsoft.VCLibs.Desktop\14.0\Appx\Retail\$Arch\Microsoft.VCLibs.$Arch.14.00.Desktop.appx"
    Write-Output ''
    Write-Output 'To install this test package (once per certificate, in an elevated PowerShell):'
    Write-Output "  Import-Certificate -FilePath '$trustHint' -CertStoreLocation Cert:\LocalMachine\TrustedPeople"
    Write-Output 'Then, as the user:'
    if (Test-Path $vclibs) {
        Write-Output "  Add-AppxPackage -Path '$msix' -DependencyPath '$vclibs'"
    } else {
        Write-Output "  Add-AppxPackage -Path '$msix' -DependencyPath <Microsoft.VCLibs.$Arch.14.00.Desktop.appx>"
        Write-Output "  (not in this SDK; Microsoft publishes it at https://aka.ms/Microsoft.VCLibs.$Arch.14.00.Desktop.appx)"
    }
}

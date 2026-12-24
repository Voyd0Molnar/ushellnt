# SPDX-License-Identifier: MPL-2.0
# The Windows App Certification Kit (appcert.exe) on the Store package, run
# through tools/run-wack.cmd (see there for what it needs). It:
#  1. finds the package (-Package, or the newest ushellnt-*-x64.msix in
#     tools\msix-windows.cmd's output folder) and the kit;
#  2. checks what the kit needs before it starts, and stops with the exact
#     commands when something is missing - it never changes the machine's
#     certificate stores itself (trusting a certificate is the user's
#     security decision): the package signed with a certificate this machine
#     trusts, Microsoft.VCLibs.140.00.UWPDesktop installed. With
#     USHELLNT_WACK_CERT naming a .pfx (its password in USHELLNT_PFX_PASSWORD)
#     an unsigned package is signed with it first - for this local run only;
#     the Store signs the real package;
#  3. runs "appcert reset", then "appcert test" with the report in -Out;
#  4. reads the report and writes wack-summary.txt: the overall result, then
#     every test that did not pass with its messages, required ones first.
# What the kit is expected to say about this package, and why, is in
# packaging/store/README.md ("Certification kit").
# Windows PowerShell 5.1 syntax only (tools/check-sources.py checks it).
param(
    [string]$Package = '',
    [string]$Out = (Join-Path $env:LOCALAPPDATA 'ushellnt-build\wack'),
    [string]$Kit = ''
)

$ErrorActionPreference = 'Stop'

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'the certification kit installs the package for its tests: run this from an administrator''s command prompt'
}

if (-not $Package) {
    $folder = Join-Path $env:LOCALAPPDATA 'ushellnt-package'
    $found = @(Get-ChildItem -Path $folder -Filter 'ushellnt-*-x64.msix' -File -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending)
    if ($found.Count -eq 0) { throw "no ushellnt-*-x64.msix in $folder - make one with tools\msix-windows.cmd -TestSign" }
    $Package = $found[0].FullName
}
$Package = (Resolve-Path $Package).Path

if (-not $Kit) {
    $roots = @(${env:ProgramFiles(x86)}, $env:ProgramFiles) | Where-Object { $_ }
    foreach ($r in $roots) {
        $candidate = Join-Path $r 'Windows Kits\10\App Certification Kit\appcert.exe'
        if (Test-Path $candidate) { $Kit = $candidate; break }
    }
}
if (-not $Kit -or -not (Test-Path $Kit)) {
    throw 'appcert.exe not found: install the Windows SDK component "Windows App Certification Kit", or give -Kit'
}

# What the kit needs, checked first: it fails late and obscurely otherwise.
$problems = New-Object System.Collections.ArrayList
$signature = Get-AuthenticodeSignature -FilePath $Package
if ($signature.Status -eq 'NotSigned' -and $env:USHELLNT_WACK_CERT) {
    if (-not (Test-Path $env:USHELLNT_WACK_CERT)) { throw "USHELLNT_WACK_CERT: no file $($env:USHELLNT_WACK_CERT)" }
    if (-not $env:USHELLNT_PFX_PASSWORD) { throw 'USHELLNT_WACK_CERT is set: give its password in USHELLNT_PFX_PASSWORD' }
    $sdkBin = Get-ChildItem -Path (Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin') -Directory -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match '^\d+\.' } | Sort-Object { [version]$_.Name } -Descending |
        ForEach-Object { Join-Path $_.FullName 'x64\signtool.exe' } | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $sdkBin) { throw 'signtool.exe not found in the Windows SDK' }
    Write-Host "signing $Package with $($env:USHELLNT_WACK_CERT) for this run"
    & $sdkBin sign /fd SHA256 /a /f $env:USHELLNT_WACK_CERT /p $env:USHELLNT_PFX_PASSWORD $Package
    if ($LASTEXITCODE -ne 0) { throw "signtool failed ($LASTEXITCODE): the certificate's subject must be the manifest's Publisher" }
    $signature = Get-AuthenticodeSignature -FilePath $Package
}
if ($signature.Status -eq 'NotSigned') {
    [void]$problems.Add('The package is not signed. Either:')
    [void]$problems.Add('  tools\msix-windows.cmd -TestSign        (makes it again, signed with a test certificate)')
    [void]$problems.Add('  or set USHELLNT_WACK_CERT=<test.pfx> and USHELLNT_PFX_PASSWORD, then run this again')
} elseif ($signature.Status -ne 'Valid') {
    $cer = [IO.Path]::ChangeExtension($Package, '.cer')
    [void]$problems.Add("The package's certificate is not trusted on this machine ($($signature.Status): $($signature.SignerCertificate.Subject)).")
    [void]$problems.Add('Trusting a test certificate is your decision (a change to this machine''s certificate store); if you want it,')
    [void]$problems.Add('in an administrator''s PowerShell:')
    if (Test-Path $cer) {
        [void]$problems.Add("  Import-Certificate -FilePath '$cer' -CertStoreLocation Cert:\LocalMachine\TrustedPeople")
    } else {
        [void]$problems.Add("  Import-Certificate -FilePath <the .cer beside the package> -CertStoreLocation Cert:\LocalMachine\TrustedPeople")
    }
    [void]$problems.Add('Remove it afterwards with: Get-ChildItem Cert:\LocalMachine\TrustedPeople |')
    [void]$problems.Add("  Where-Object Thumbprint -eq '$($signature.SignerCertificate.Thumbprint)' | Remove-Item")
}
$arch = if ($Package -match '-arm64\.msix$') { 'arm64' } else { 'x64' }
if (-not (Get-AppxPackage -Name 'Microsoft.VCLibs.140.00.UWPDesktop' -ErrorAction SilentlyContinue |
        Where-Object { $_.Architecture -eq $arch })) {
    $vclibs = Join-Path ${env:ProgramFiles(x86)} "Microsoft SDKs\Windows Kits\10\ExtensionSDKs\Microsoft.VCLibs.Desktop\14.0\Appx\Retail\$arch\Microsoft.VCLibs.$arch.14.00.Desktop.appx"
    [void]$problems.Add("The VC runtime framework (Microsoft.VCLibs.140.00.UWPDesktop, $arch) is not installed:")
    if (Test-Path $vclibs) { [void]$problems.Add("  Add-AppxPackage -Path '$vclibs'") }
    else { [void]$problems.Add("  Add-AppxPackage -Path <Microsoft.VCLibs.$arch.14.00.Desktop.appx from the Windows SDK>") }
}
if ($problems.Count -gt 0) {
    Write-Host 'Not started - the certification kit needs:'
    $problems | ForEach-Object { Write-Host $_ }
    exit 2
}

New-Item -ItemType Directory -Force -Path $Out | Out-Null
$report = Join-Path $Out 'report.xml'
$summaryPath = Join-Path $Out 'wack-summary.txt'
Remove-Item $report, $summaryPath -ErrorAction SilentlyContinue

Write-Host "WACK $Package"
& $Kit reset | Out-Null
& $Kit test -appxpackagepath $Package -reportoutputpath $report
if (-not (Test-Path $report)) { throw "the kit wrote no report (exit code $LASTEXITCODE)" }

[xml]$xml = Get-Content -Path $report -Raw
$overall = $xml.REPORT.OVERALL_RESULT
$lines = New-Object System.Collections.ArrayList
[void]$lines.Add("uShellNT certification kit $(Get-Date -Format 's'): $overall")
[void]$lines.Add("package: $Package")

$required = New-Object System.Collections.ArrayList
$optional = New-Object System.Collections.ArrayList
foreach ($test in $xml.SelectNodes('//TEST')) {
    $result = ''
    if ($test.RESULT) { $result = ([string]$test.RESULT.InnerText).Trim() }
    if ($result -eq 'PASS') { continue }
    $messages = @()
    foreach ($m in $test.SelectNodes('.//MESSAGE')) {
        $text = $m.GetAttribute('TEXT')
        if (-not $text) { $text = $m.InnerText }
        if ($text) { $messages += $text.Trim() }
    }
    $entry = '{0,-8} {1}' -f $result, $test.NAME
    if ($messages.Count -gt 0) { $entry += "`r`n           " + (($messages | Select-Object -First 10) -join "`r`n           ") }
    if ($test.OPTIONAL -eq 'TRUE') { [void]$optional.Add($entry) } else { [void]$required.Add($entry) }
}
if ($required.Count -gt 0) {
    [void]$lines.Add('required tests not passed:')
    foreach ($e in $required) { [void]$lines.Add("  $e") }
}
if ($optional.Count -gt 0) {
    [void]$lines.Add('optional tests not passed (warnings):')
    foreach ($e in $optional) { [void]$lines.Add("  $e") }
}
if ($required.Count -eq 0 -and $optional.Count -eq 0) { [void]$lines.Add('every test passed') }
[void]$lines.Add("the kit's report: $report")
[System.IO.File]::WriteAllLines($summaryPath, [string[]]$lines)

Write-Host ''
$lines | ForEach-Object { Write-Host $_ }
if ($required.Count -gt 0 -or $overall -eq 'FAIL') { exit 1 }
exit 0

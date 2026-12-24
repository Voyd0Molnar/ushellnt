# SPDX-License-Identifier: MPL-2.0
# Checks a folder staged by tools/package-windows.cmd as a machine without Qt
# would see it (run through tools/check-staged.cmd):
#  0. the sources pass tools/check-sources.py (when Python is installed);
#  1. every DLL an .exe or .dll of the folder imports is in the folder, beside
#     it, or part of Windows;
#  2. every QML module our QML imports is deployed in bin\qml;
#  3. ushellnt.exe starts and lists its plugins (no window is opened) -
#     when this Windows can run its architecture: an arm64 stage is only
#     read on an x64 Windows, and started on Windows on ARM;
#  and every program and DLL is built for one architecture, ushellnt.exe's.
#  The edition (bin\edition, written by the build) decides about the VC
#  runtime: the Store's stage must not carry it (the package takes the VCLibs
#  framework), the GitHub zip's must carry it beside the programs, its
#  README-first.txt, Restore-taskbar.cmd, Safe-mode.cmd and Uninstall.cmd beside bin\ and
#  bin\THIRD-PARTY-NOTICES.txt - nothing the GitHub edition needs may come
#  from System32 just because Visual Studio put it there.
# Prints MISSING lines and "STAGED OK" or "STAGED BROKEN".
param([Parameter(Mandatory)][string]$Stage, [string]$Source = "$PSScriptRoot\..")

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'pe.ps1')
$Stage = (Resolve-Path $Stage).Path.TrimEnd('\')
$bin = Join-Path $Stage 'bin'
if (-not (Test-Path (Join-Path $bin 'ushellnt.exe'))) { Write-Output "no bin\ushellnt.exe in $Stage"; exit 1 }
# For step 0; the WindowsApps python.exe is only the Store's installer stub.
$py = Get-Command python, py -CommandType Application -ErrorAction SilentlyContinue |
    Where-Object { $_.Source -notlike '*\WindowsApps\*' } | Select-Object -First 1
$sys = [Environment]::SystemDirectory
$env:PATH = "$sys;$env:SystemRoot;$sys\Wbem;$sys\WindowsPowerShell\v1.0"
$bad = 0
$arch = Get-PeMachine (Join-Path $bin 'ushellnt.exe')
$editionFile = Join-Path $bin 'edition'
$edition = if (Test-Path $editionFile) { (Get-Content $editionFile -TotalCount 1).Trim() } else { '' }
Write-Output "stage for $arch, edition $(if ($edition) { $edition } else { '(no bin\edition)' }), this Windows: $(Get-OsArch)"
# The VC runtime DLLs a program built by MSVC imports.
$vcRuntime = @('vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll',
    'msvcp140_atomic_wait.dll', 'msvcp140_codecvt_ids.dll', 'concrt140.dll', 'vccorlib140.dll')

# --- Edition: what belongs in each package.
if ($edition -eq 'github') {
    foreach ($dll in 'vcruntime140.dll', 'msvcp140.dll') {
        if (-not (Test-Path (Join-Path $bin $dll))) {
            Write-Output "MISSING      $dll in bin (the GitHub zip carries the VC runtime beside the programs)"
            $bad++
        }
    }
    if ($arch -eq 'x64' -and -not (Test-Path (Join-Path $bin 'vcruntime140_1.dll'))) {
        Write-Output 'MISSING      vcruntime140_1.dll in bin (x64 programs import it)'
        $bad++
    }
    foreach ($f in 'README-first.txt', 'Restore-taskbar.cmd', 'Safe-mode.cmd', 'Uninstall.cmd') {
        if (-not (Test-Path (Join-Path $Stage $f))) {
            Write-Output "MISSING      $f beside bin (packaging\github\$f)"
            $bad++
        }
    }
    if (-not (Test-Path (Join-Path $bin 'THIRD-PARTY-NOTICES.txt'))) {
        Write-Output 'MISSING      bin\THIRD-PARTY-NOTICES.txt (tools\third-party-notices.ps1)'
        $bad++
    }
}
elseif ($edition -eq 'store') {
    $carried = @(Get-ChildItem -File $bin | Where-Object { $vcRuntime -contains $_.Name.ToLower() } | ForEach-Object { $_.Name })
    if ($carried.Count) {
        Write-Output "EXTRA        $($carried -join ', ') in bin: the Store package takes the VC runtime from the VCLibs framework"
        $bad++
    }
}
else {
    Write-Output "MISSING      bin\edition (store or github): not a stage made by tools\package-windows.cmd"
    $bad++
}
foreach ($f in 'LICENSE', 'LICENSING.md') {
    if (-not (Test-Path (Join-Path $bin $f))) { Write-Output "MISSING      bin\$f"; $bad++ }
}
if (-not (Test-Path (Join-Path $bin 'LICENSES'))) { Write-Output 'MISSING      bin\LICENSES\'; $bad++ }

# --- 0. The sources the stage was built from, read by tools/check-sources.py
# (what moc and MSVC trip over: raw strings in moc'd files, a missing .moc
# include...). Skipped when the user's PATH has no Python ($py is looked up
# before $env:PATH is cut down).
$lint = Join-Path $Source 'tools\check-sources.py'
if ((Test-Path $lint) -and $py) {
    Push-Location $Source
    & $py.Source -I $lint | Where-Object { $_ -match ': ERROR: |files: ' } | ForEach-Object { "  $_" }
    if ($LASTEXITCODE -ne 0) { Write-Output 'SOURCES      check-sources.py found errors'; $bad++ }
    Pop-Location
}
else { Write-Output 'sources not checked: no tools\check-sources.py or no Python' }

# --- 1. Imported DLLs, read from each PE file's import table.
function Get-Imports([string]$file) {
    $b = [IO.File]::ReadAllBytes($file)
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    $sections = [BitConverter]::ToUInt16($b, $pe + 6)
    $optSize = [BitConverter]::ToUInt16($b, $pe + 20)
    $opt = $pe + 24
    $dirs = $opt + $(if ([BitConverter]::ToUInt16($b, $opt) -eq 0x20B) { 112 } else { 96 })
    $importRva = [BitConverter]::ToUInt32($b, $dirs + 8)
    if ($importRva -eq 0) { return @() }
    $sec = $opt + $optSize
    function Off([uint32]$rva) {
        for ($i = 0; $i -lt $sections; $i++) {
            $s = $sec + 40 * $i
            $va = [BitConverter]::ToUInt32($b, $s + 12); $size = [BitConverter]::ToUInt32($b, $s + 8)
            if ($rva -ge $va -and $rva -lt $va + [Math]::Max($size, [BitConverter]::ToUInt32($b, $s + 16))) {
                return $rva - $va + [BitConverter]::ToUInt32($b, $s + 20)
            }
        }
        return -1
    }
    $names = @()
    for ($d = Off $importRva; $d -ge 0; $d += 20) {
        $nameRva = [BitConverter]::ToUInt32($b, $d + 12)
        if ($nameRva -eq 0) { break }
        $o = Off $nameRva; $e = $o
        while ($b[$e] -ne 0) { $e++ }
        $names += [Text.Encoding]::ASCII.GetString($b, $o, $e - $o)
    }
    return $names
}

$have = @{}
Get-ChildItem -Recurse -File $Stage -Include *.dll, *.exe | ForEach-Object { $have[$_.Name.ToLower()] = $true }
$checked = 0
Get-ChildItem -Recurse -File $Stage -Include *.dll, *.exe | ForEach-Object {
    $file = $_
    $checked++
    $m = Get-PeMachine $file.FullName
    if ($m -ne $arch) {
        Write-Output "WRONG ARCH   $($file.FullName.Substring($Stage.Length + 1)) is $m, not $arch"
        $script:bad++
    }
    foreach ($dll in Get-Imports $file.FullName) {
        $n = $dll.ToLower()
        if ($n -like 'api-ms-win-*' -or $n -like 'ext-ms-*') { continue }   # API sets: Windows maps them
        if (Test-Path (Join-Path $file.DirectoryName $dll)) { continue }
        if (Test-Path (Join-Path $bin $dll)) { continue }
        if (Test-Path (Join-Path $sys $dll)) {
            # The VC runtime is in System32 here only because Visual Studio
            # put it there; the Store package gets it from the VCLibs
            # framework, but the GitHub zip must carry it (checked above:
            # here a missing one is named for the file that imports it).
            if ($edition -eq 'github' -and $vcRuntime -contains $n) {
                Write-Output "MISSING DLL  $dll  (imported by $($file.FullName.Substring($Stage.Length + 1)); the GitHub zip carries the VC runtime)"
                $script:bad++
            }
            continue
        }
        Write-Output "MISSING DLL  $dll  (imported by $($file.FullName.Substring($Stage.Length + 1)))"
        $script:bad++
    }
}
Write-Output "checked the imports of $checked files"

# --- 2. QML modules: what our QML imports, against bin\qml\<module path>\qmldir.
# UShellNT and UShellNT.Theme are compiled into ushellnt.exe.
$qmlRoots = @("$bin\plugins", "$bin\themes", "$Source\core\host\qml", "$Source\core\theme", "$Source\packaging\windows") |
    Where-Object { Test-Path $_ }
$modules = Get-ChildItem -Recurse -File $qmlRoots -Include *.qml, *.js |
    Select-String -Pattern '^\s*import\s+([A-Za-z][\w.]*)' |
    ForEach-Object { $_.Matches[0].Groups[1].Value } |
    Where-Object { $_ -notlike 'UShellNT*' } | Sort-Object -Unique
foreach ($m in $modules) {
    $dir = Join-Path "$bin\qml" ($m -replace '\.', '\')
    if (-not (Test-Path (Join-Path $dir 'qmldir'))) {
        Write-Output "MISSING QML  $m  (no $($dir.Substring($Stage.Length + 1))\qmldir)"
        $bad++
    }
}
Write-Output "checked $($modules.Count) QML modules: $($modules -join ', ')"

# --- 3. A real start without Qt on PATH: --list-plugins loads Qt, the
# Windows platform plugin and every manifest, then quits. A missing DLL ends
# it with an exit code instead of a dialog (the error mode is inherited).
if (-not (Test-CanRun $arch)) {
    Write-Output "not started: $arch programs do not run on this $(Get-OsArch) Windows (check them on Windows on ARM)"
    if ($bad) { Write-Output "STAGED BROKEN: $bad problems"; exit 1 }
    Write-Output 'STAGED OK (not started)'
    exit 0
}
Add-Type -Namespace Win32 -Name Err -MemberDefinition '[DllImport("kernel32.dll")] public static extern uint SetErrorMode(uint mode);'
[void][Win32.Err]::SetErrorMode(0x8003)   # no critical-error, GP-fault or open-file dialogs
$out = [IO.Path]::GetTempFileName(); $err = [IO.Path]::GetTempFileName()
$p = Start-Process -FilePath (Join-Path $bin 'ushellnt.exe') -ArgumentList '--list-plugins' -WorkingDirectory $bin `
        -RedirectStandardOutput $out -RedirectStandardError $err -PassThru
if (-not $p.WaitForExit(60000)) { $p.Kill(); Write-Output 'MISSING?     ushellnt --list-plugins did not finish in 60 s'; $bad++ }
elseif ($p.ExitCode -ne 0) {
    Write-Output ("FAILED       ushellnt --list-plugins exited with 0x{0:X8}" -f $p.ExitCode)
    Get-Content $err -Tail 20 | ForEach-Object { "  $_" }
    $bad++
}
else {
    $lines = Get-Content $out
    $ok = @($lines | Where-Object { $_ -like 'ok *' }).Count
    $rejected = @($lines | Where-Object { $_ -like 'rejected *' })
    Write-Output "ushellnt --list-plugins: $ok plugins ok, $($rejected.Count) rejected"
    $rejected | ForEach-Object { "  $_" }
    if ($ok -eq 0) { $bad++ }
}
Remove-Item $out, $err -ErrorAction SilentlyContinue

if ($bad) { Write-Output "STAGED BROKEN: $bad problems"; exit 1 }
Write-Output 'STAGED OK'

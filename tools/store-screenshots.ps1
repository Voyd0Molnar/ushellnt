# SPDX-License-Identifier: MPL-2.0
<#
Screenshots for the Store listings: the built shell, started for real, put
through each preset and its main surfaces, one folder per listing language.

  powershell -NoProfile -ExecutionPolicy Bypass -File tools\store-screenshots.ps1
      [-Languages en,pl,de,da,ru] [-Presets default,dock,taskbar,...]

Run it in the Windows VM after tools\build-windows.cmd, with the VM's screen
at 1920x1080 (the Store takes 1366x768 or larger; the script refuses less).
Like tools\smoke-windows.ps1 it starts the guard and the shell with a state
and settings folder, an instance key and a control pipe of its own under
%TEMP%, so the user's shell and layout are not touched. In that folder the
welcome counts as seen, the dock pins only Windows' own apps, and every look
hides Windows' taskbar; "ushellnt restore-taskbar" brings it back at the end.
A shell of the user's own must be closed first (ushellnt msg quit).

"default" is the look of a first start. A preset without bars of its own
(gloss, nord-night) is shown on the default look's bars.

For each language (msg language <code>) and each preset (msg preset <id>,
then msg preset keep) it saves the whole screen, then the Control Center,
the palette with -Search typed in, the settings and edit mode over it on the
first preset only. For the -DarkPresets Windows itself is put into its dark
mode, and back after the picture.
The pictures are PNG, named <nn>-<what>.png, in
%LOCALAPPDATA%\ushellnt-build\store-shots\<language>\; packaging/store/
README.md ("Screenshots") lists the shots the listings use.

Before running: a tidy desktop (wallpaper, a few app windows open, no
personal names in titles). Check every picture before it goes to the Store:
it shows the screen as it is.

Windows PowerShell 5.1 syntax only (tools/check-sources.py checks it).
#>
param(
    [string]$Build = (Join-Path $env:LOCALAPPDATA 'ushellnt-build'),
    [string]$Source = (Join-Path $env:LOCALAPPDATA 'ushellnt-build-src'),
    [string]$QtDir = 'C:\Qt\6.8.3\msvc2022_64',
    [string]$Out = (Join-Path $env:LOCALAPPDATA 'ushellnt-build\store-shots'),
    [string[]]$Languages = @('en', 'pl', 'de', 'da', 'ru'),
    [string[]]$Presets = @(),
    [string[]]$DarkPresets = @('nord-night'),
    [string]$Search = 'not',
    [int]$SettleMs = 2500
)

Set-StrictMode -Version 1
$ErrorActionPreference = 'Continue'

# "powershell -File" hands "en,pl" over as one text, not as a list.
$Languages = @($Languages | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$Presets = @($Presets | ForEach-Object { $_ -split ',' } | Where-Object { $_ })

$Bin = Join-Path $Build 'bin'
$MsgExe = Join-Path $Bin 'ushellnt.com'
$Run = Join-Path $env:TEMP ('ushellnt-shots-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class ShotsNative {
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint x, uint y, uint data, UIntPtr extra);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr SendMessageTimeoutW(IntPtr window, uint message, UIntPtr w, string l, uint flags, uint ms, out UIntPtr result);
    public static void Click(int x, int y) { SetCursorPos(x, y); System.Threading.Thread.Sleep(300); mouse_event(2, 0, 0, 0, UIntPtr.Zero); mouse_event(4, 0, 0, 0, UIntPtr.Zero); }
    // Windows and the apps read the light or dark mode again.
    public static void ColoursChanged() { UIntPtr r; SendMessageTimeoutW((IntPtr)0xffff, 0x1a, UIntPtr.Zero, "ImmersiveColorSet", 2, 2000, out r); }
    public static int ScreenWidth() { return GetSystemMetrics(0); }
    public static int ScreenHeight() { return GetSystemMetrics(1); }
}
'@
[void][ShotsNative]::SetProcessDPIAware()

$width = [ShotsNative]::ScreenWidth()
$height = [ShotsNative]::ScreenHeight()
if ($width -lt 1366 -or $height -lt 768) {
    Write-Host "the screen is ${width}x${height}: the Store takes 1366x768 or larger (1920x1080 is best)"
    exit 1
}
if (-not (Test-Path $MsgExe)) {
    Write-Host "no build in $Bin (tools\build-windows.cmd first)"
    exit 1
}

function Quote-Arg([string]$Text) {
    if ($Text -match '[\s"]') { return '"' + ($Text -replace '"', '\"') + '"' }
    return $Text
}

# ushellnt.com <args>: exit code and output, never hanging the run.
function Invoke-Msg([string[]]$MsgArgs, [int]$TimeoutMs = 20000) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $MsgExe
    $psi.Arguments = (($MsgArgs | ForEach-Object { Quote-Arg $_ }) -join ' ')
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    $p = [System.Diagnostics.Process]::Start($psi)
    $o = $p.StandardOutput.ReadToEndAsync()
    if (-not $p.WaitForExit($TimeoutMs)) {
        try { $p.Kill() } catch { }
        return [pscustomobject]@{ Code = -1; Out = '' }
    }
    return [pscustomobject]@{ Code = $p.ExitCode; Out = $o.Result.Trim() }
}

$script:Shot = 0
function Save-Screen([string]$Folder, [string]$What) {
    $script:Shot++
    $name = ('{0:D2}-{1}.png' -f $script:Shot, ($What -replace '[^A-Za-z0-9._-]', '_'))
    $bmp = New-Object System.Drawing.Bitmap -ArgumentList $width, $height
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen(0, 0, 0, 0, $bmp.Size)
    $bmp.Save((Join-Path $Folder $name), [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose()
    $bmp.Dispose()
    Write-Host "  $name"
}

# Windows' light or dark mode, for the user signed in: a dark look follows it.
$modeKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize'
$modeNames = 'AppsUseLightTheme', 'SystemUsesLightTheme'
$modeBefore = @{}
foreach ($n in $modeNames) { $modeBefore[$n] = (Get-ItemProperty $modeKey -ErrorAction SilentlyContinue).$n }
function Set-Dark([bool]$Dark) {
    foreach ($n in $modeNames) {
        if ($Dark) { Set-ItemProperty $modeKey $n 0 -Type DWord }
        elseif ($null -eq $modeBefore[$n]) { Remove-ItemProperty $modeKey $n -ErrorAction SilentlyContinue }
        else { Set-ItemProperty $modeKey $n $modeBefore[$n] -Type DWord }
    }
    [ShotsNative]::ColoursChanged()
    Start-Sleep -Milliseconds 1500
}

New-Item -ItemType Directory -Force -Path $Run, (Join-Path $Run 'state'), (Join-Path $Run 'config') | Out-Null
$env:PATH = (Join-Path $QtDir 'bin') + ';' + $env:PATH
$env:USHELLNT_STATE_DIR = Join-Path $Run 'state'
$env:USHELLNT_CONFIG_DIR = Join-Path $Run 'config'
$env:USHELLNT_INSTANCE = "shots-$PID"
$env:USHELLNT_CONTROL = "ushellnt-shots-$PID"
Remove-Item Env:USHELLNT_HERMETIC -ErrorAction SilentlyContinue # the real shell, real providers

# What the pictures start from (see above): the welcome seen, neutral pins,
# and each preset once more in the run's own folder with the taskbar hidden
# (a preset there goes before the built-in one of the same name).
function Write-Json([string]$Path, $Value) {
    $text = ConvertTo-Json -InputObject $Value -Depth 32
    [System.IO.File]::WriteAllText($Path, $text, (New-Object System.Text.UTF8Encoding -ArgumentList $false))
}
$ownPresets = Join-Path $Run 'config\presets'
New-Item -ItemType Directory -Force -Path $ownPresets | Out-Null
[System.IO.File]::WriteAllText((Join-Path $Run 'state\welcome.ini'), "[General]`r`nshown=true`r`notherScreensOffered=true`r`n")
Write-Json (Join-Path $Run 'state\pins.json') @(
    (Join-Path $env:WINDIR 'explorer.exe').ToLowerInvariant(), 'MSEdge',
    'Microsoft.WindowsStore_8wekyb3d8bbwe!App', 'Microsoft.WindowsNotepad_8wekyb3d8bbwe!App',
    'Microsoft.Paint_8wekyb3d8bbwe!App', 'Microsoft.WindowsCalculator_8wekyb3d8bbwe!App')
$first = Get-Content -Raw -Encoding UTF8 (Join-Path $Source 'core\host\default-layout.json') | ConvertFrom-Json
$first | Add-Member -Force -NotePropertyName replaceTaskbar -NotePropertyValue $true
Write-Json (Join-Path $Run 'config\layout.json') $first
Write-Json (Join-Path $ownPresets 'default.json') @{
    name = 'Default'
    parts = @{ bars = @{ surfaces = $first.surfaces; replaceTaskbar = $true }; look = @{ theme = $first.theme } }
}
$lookOnly = @()
foreach ($file in Get-ChildItem (Join-Path $Source 'core\host\presets') -Filter *.json) {
    $preset = Get-Content -Raw -Encoding UTF8 $file.FullName | ConvertFrom-Json
    if ($preset.parts.PSObject.Properties['bars']) {
        $preset.parts.bars | Add-Member -Force -NotePropertyName replaceTaskbar -NotePropertyValue $true
        Write-Json (Join-Path $ownPresets $file.Name) $preset
    } else {
        $lookOnly += $file.BaseName
    }
}

$shellArgs = '--plugins ' + (Quote-Arg (Join-Path $Source 'plugins')) + ' --plugins ' + (Quote-Arg (Join-Path $Source 'themes'))
$guard = Start-Process -FilePath (Join-Path $Bin 'ushellnt-guard.exe') -ArgumentList $shellArgs -PassThru
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$up = $false
while ($sw.ElapsedMilliseconds -lt 90000) {
    if ((Invoke-Msg @('ping') 5000).Code -eq 0) { $up = $true; break }
    Start-Sleep -Milliseconds 500
}
if (-not $up) {
    Write-Host 'the shell did not answer "msg ping" in 90 s'
    Stop-Process -Id $guard.Id -Force -ErrorAction SilentlyContinue
    exit 1
}
[void](Invoke-Msg @('panel', 'ushellnt.panel.welcome', 'close')) # a first start shows it

if ($Presets.Count -eq 0) {
    # "msg preset" lists them: "<id> (<parts>): <name>".
    $Presets = @((Invoke-Msg @('preset')).Out -split "`r?`n" | ForEach-Object { ($_ -split ' ')[0] } | Where-Object { $_ })
}
Write-Host "presets: $($Presets -join ', ')"

foreach ($lang in $Languages) {
    $folder = Join-Path $Out $lang
    if (Test-Path $folder) { Remove-Item -Recurse -Force $folder -ErrorAction SilentlyContinue }
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    $script:Shot = 0
    Write-Host "language $lang"
    [void](Invoke-Msg @('language', $lang))
    Start-Sleep -Milliseconds $SettleMs
    $first = $true
    foreach ($preset in $Presets) {
        if ($lookOnly -contains $preset) {
            [void](Invoke-Msg @('preset', 'default'))
            [void](Invoke-Msg @('preset', 'keep'))
        }
        $r = Invoke-Msg @('preset', $preset)
        if ($r.Code -ne 0) { Write-Host "  preset ${preset}: $($r.Out)"; continue }
        [void](Invoke-Msg @('preset', 'keep'))
        $dark = $DarkPresets -contains $preset
        if ($dark) { Set-Dark $true }
        Start-Sleep -Milliseconds $SettleMs
        Save-Screen $folder $preset
        if ($dark) { Set-Dark $false }
        if ($first) {
            $first = $false
            # The Control Center from its button, the last one on the menu bar.
            [ShotsNative]::Click($width - 27, 14)
            Start-Sleep -Milliseconds 1200
            Save-Screen $folder "$preset-Control-Center"
            [void](Invoke-Msg @('control', 'close'))
            [void][ShotsNative]::SetCursorPos($width - 1, [int]($height / 2))
            Start-Sleep -Milliseconds 600
            [void](Invoke-Msg @('palette', 'open'))
            Start-Sleep -Milliseconds 1200
            [System.Windows.Forms.SendKeys]::SendWait($Search)
            Start-Sleep -Milliseconds 1500
            Save-Screen $folder "$preset-palette"
            [void](Invoke-Msg @('palette', 'close'))
            Start-Sleep -Milliseconds 600
            [void](Invoke-Msg @('panel', 'ushellnt.panel.settings', 'open'))
            Start-Sleep -Milliseconds 1500
            Save-Screen $folder "$preset-settings"
            [void](Invoke-Msg @('panel', 'ushellnt.panel.settings', 'close'))
            [void](Invoke-Msg @('edit', 'on'))
            Start-Sleep -Milliseconds 1200
            Save-Screen $folder "$preset-edit-mode"
            [void](Invoke-Msg @('edit', 'off'))
            Start-Sleep -Milliseconds 600
        }
    }
}

Set-Dark $false
[void](Invoke-Msg @('language', 'en'))
[void](Invoke-Msg @('quit') 10000)
Start-Sleep -Seconds 3
if (-not $guard.HasExited) { Stop-Process -Id $guard.Id -Force -ErrorAction SilentlyContinue }
& $MsgExe restore-taskbar | Out-Null
Write-Host "screenshots: $Out"
exit 0

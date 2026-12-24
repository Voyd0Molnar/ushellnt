# SPDX-License-Identifier: MPL-2.0
<#
Touch tour: the built shell, started for real, gone through with a made-up
finger (tools/winvm/touch, docs/touch.md) - the development VM has no touch
screen, and neither do the people who test uShellNT.

  pwsh -NoProfile -File tools\winvm\touch-tour.ps1
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\winvm\touch-tour.ps1 [-KeepRunning]

Run it in the Windows VM after tools\build-windows.cmd (which builds
ushellnt-touch.exe: -DUSHELLNT_BUILD_DEVTOOLS=ON). Where things are comes
from the environment, each with a default:
  USHELLNT_BUILD     the build folder        (%LOCALAPPDATA%\ushellnt-build)
  USHELLNT_SOURCE    the sources it built    (%LOCALAPPDATA%\ushellnt-build-src)
  USHELLNT_QTDIR     Qt                      (C:\Qt\6.8.3\msvc2022_64)
  USHELLNT_TOUCH     ushellnt-touch.exe      (<build>\bin\ushellnt-touch.exe)
  USHELLNT_TOUR_OUT  the report and pictures (<build>\touch-tour)

It starts the shell from the build folder with a state and settings folder,
instance key and control pipe of its own and a layout that never replaces
Windows' taskbar (as tools/smoke-windows.ps1 does): the user's shell and
taskbar are not touched. Where every bar, tile and open popover is comes
from `ushellnt msg geometry` (physical pixels, what the finger takes), and
after each step the same command says what opened or went:
  - every tile tapped: what opened (a popover, a panel) and that it is one
    thing only and still there a second later (tooltips aside), and that a
    tap on an empty part of the desktop closes it; a tap inside the popover
    keeps it. The clock, the volume and the Control Center must open;
  - every tile held: its menu, or for a widget with only a tooltip, the
    tooltip; held again, the bar's menu; a tap outside closes them;
  - held on an empty part of each bar: the bar's menu;
  - an app's button held: the app's menu (never tapped: that would start
    programs), the tray's and the workspaces' tiles likewise only held;
  - a swipe across the dock and in a long popover: the popover's items move
    (it scrolled), the shell is still there;
  - with a card open, one tap on another tile closes it and opens that tile's;
  - a two-finger tap on an empty part of a bar and a pinch on the dock:
    nothing breaks (two fingers on two app buttons are two taps: they would
    start both).
It minimises the open windows first and closes the folder windows it opened.
The report goes to <out>\touch-tour.txt (every step) with a picture per step
that did not pass; exit code 1 when a step failed or the shell went away.

Windows PowerShell 5.1 syntax (tools/check-sources.py checks it), so it runs
in both. The finger is real input on the VM's desktop: do not use the VM
while it runs.
#>
param(
    [switch]$KeepRunning,
    # Tiles only held, never tapped: a tap would start programs or move the desktop.
    [string[]]$HoldOnly = @('ushellnt.widget.apps', 'ushellnt.widget.tray', 'ushellnt.widget.workspaces'),
    # Tiles whose tap opens a card or a panel on every computer.
    [string[]]$TapOpens = @('ushellnt.widget.clock', 'ushellnt.widget.volume', 'ushellnt.widget.control'),
    [int]$SettleMs = 900
)

Set-StrictMode -Version 1
$ErrorActionPreference = 'Continue'

function Get-Setting([string]$Name, [string]$Default) {
    $v = [Environment]::GetEnvironmentVariable($Name)
    if ([string]::IsNullOrEmpty($v)) { return $Default }
    return $v
}

$Build = Get-Setting 'USHELLNT_BUILD' (Join-Path $env:LOCALAPPDATA 'ushellnt-build')
$Source = Get-Setting 'USHELLNT_SOURCE' (Join-Path $env:LOCALAPPDATA 'ushellnt-build-src')
$QtDir = Get-Setting 'USHELLNT_QTDIR' 'C:\Qt\6.8.3\msvc2022_64'
$Touch = Get-Setting 'USHELLNT_TOUCH' (Join-Path $Build 'bin\ushellnt-touch.exe')
$Out = Get-Setting 'USHELLNT_TOUR_OUT' (Join-Path $Build 'touch-tour')
$Bin = Join-Path $Build 'bin'
$MsgExe = Join-Path $Bin 'ushellnt.com'
$Run = Join-Path $env:TEMP ('ushellnt-touch-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))

if (Test-Path $Out) { Remove-Item -Recurse -Force $Out -ErrorAction SilentlyContinue }
New-Item -ItemType Directory -Force -Path $Out, $Run, (Join-Path $Run 'state'), (Join-Path $Run 'config') | Out-Null

$script:Results = New-Object System.Collections.ArrayList
$script:HostPid = 0
$script:Shot = 0

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class TourNative {
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int index);
}
'@
[void][TourNative]::SetProcessDPIAware()

function Add-Result([string]$Step, [string]$Status, [string]$Detail) {
    [void]$script:Results.Add([pscustomobject]@{ Step = $Step; Status = $Status; Detail = $Detail })
    Write-Host ('{0,-5} {1}  {2}' -f $Status, $Step, $Detail)
    if ($Status -eq 'FAIL') { Save-Screen $Step }
}

function Save-Screen([string]$What) {
    $x = [TourNative]::GetSystemMetrics(76) # SM_XVIRTUALSCREEN: every monitor
    $y = [TourNative]::GetSystemMetrics(77)
    $w = [TourNative]::GetSystemMetrics(78)
    $h = [TourNative]::GetSystemMetrics(79)
    if ($w -le 0 -or $h -le 0) { return }
    $script:Shot++
    $name = ('{0:D3}-{1}.png' -f $script:Shot, ($What -replace '[^A-Za-z0-9._-]', '_'))
    try {
        $bmp = New-Object System.Drawing.Bitmap -ArgumentList $w, $h
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($x, $y, 0, 0, $bmp.Size)
        $bmp.Save((Join-Path $Out $name), [System.Drawing.Imaging.ImageFormat]::Png)
        $g.Dispose()
        $bmp.Dispose()
    } catch {
        Write-Host "screenshot failed: $_"
    }
}

function Quote-Arg([string]$Text) {
    if ($Text -match '[\s"]') { return '"' + ($Text -replace '"', '\"') + '"' }
    return $Text
}

# A program with arguments: exit code and output, never hanging the run.
function Invoke-Tool([string]$Exe, [string[]]$ToolArgs, [int]$TimeoutMs = 20000) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $psi.Arguments = (($ToolArgs | ForEach-Object { Quote-Arg $_ }) -join ' ')
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    try {
        $p = [System.Diagnostics.Process]::Start($psi)
    } catch {
        return [pscustomobject]@{ Code = -2; Out = ''; Err = "cannot start ${Exe}: $_" }
    }
    $o = $p.StandardOutput.ReadToEndAsync()
    $e = $p.StandardError.ReadToEndAsync()
    if (-not $p.WaitForExit($TimeoutMs)) {
        try { $p.Kill() } catch { }
        return [pscustomobject]@{ Code = -1; Out = ''; Err = 'no answer in time' }
    }
    return [pscustomobject]@{ Code = $p.ExitCode; Out = $o.Result.Trim(); Err = $e.Result.Trim() }
}

function Invoke-Msg([string[]]$MsgArgs, [int]$TimeoutMs = 20000) { return Invoke-Tool $MsgExe $MsgArgs $TimeoutMs }

# The finger: ushellnt-touch with physical desktop pixels.
function Invoke-Finger([string[]]$FingerArgs) {
    $r = Invoke-Tool $Touch $FingerArgs 15000
    if ($r.Code -ne 0) { Add-Result ('finger ' + ($FingerArgs -join ' ')) 'FAIL' ("exit $($r.Code) $($r.Err)") }
    return ($r.Code -eq 0)
}
function Centre($Rect) {
    return @([int]($Rect[0] + $Rect[2] / 2), [int]($Rect[1] + $Rect[3] / 2))
}
function Tap($Rect) { $c = Centre $Rect; [void](Invoke-Finger @('tap', [string]$c[0], [string]$c[1])) }
function Hold($Rect) { $c = Centre $Rect; [void](Invoke-Finger @('longpress', [string]$c[0], [string]$c[1], '1200')) }

function Test-Alive {
    if ($script:HostPid -le 0) { return $false }
    return [bool](Get-Process -Id $script:HostPid -ErrorAction SilentlyContinue)
}

# `msg geometry`, read; $null when the shell does not answer.
function Get-Geometry {
    $r = Invoke-Msg @('geometry')
    if ($r.Code -ne 0 -or $r.Out -eq '') { return $null }
    try { return ($r.Out | ConvertFrom-Json) } catch { return $null }
}
# The shell's other windows (popovers, menus, tooltips, panels) by "kind/name".
function Get-OpenWindows($Geo) {
    $names = @()
    if ($null -eq $Geo) { return $names }
    foreach ($w in @($Geo.windows)) {
        if ($null -ne $w) { $names += ('' + $w.kind + '/' + $w.name) }
    }
    return $names
}
function Get-NewWindows($Before, $Geo) {
    $now = Get-OpenWindows $Geo
    return @($now | Where-Object { $Before -notcontains $_ })
}
function Find-Window($Geo, [string]$Key) {
    foreach ($w in @($Geo.windows)) {
        if ($null -ne $w -and ('' + $w.kind + '/' + $w.name) -eq $Key) { return $w }
    }
    return $null
}
# Does any open window hold an item of this name (a menu entry)?
function Test-OpenItem($Geo, [string]$Name) {
    foreach ($w in @($Geo.windows)) {
        if ($null -eq $w) { continue }
        foreach ($i in @($w.items)) {
            if ($null -ne $i -and $i.name -eq $Name) { return $true }
        }
    }
    return $false
}

# A point on the desktop away from every bar and window: the primary
# screen's middle, moved off anything the shell shows there.
function Get-OutsidePoint($Geo) {
    $s = @($Geo.screens | Where-Object { $_.primary })[0]
    if ($null -eq $s) { $s = @($Geo.screens)[0] }
    $p = $s.physical
    $candidates = @(@([int]($p[0] + $p[2] / 2), [int]($p[1] + $p[3] / 2)),
                    @([int]($p[0] + $p[2] / 4), [int]($p[1] + $p[3] / 3)),
                    @([int]($p[0] + 3 * $p[2] / 4), [int]($p[1] + $p[3] / 3)))
    foreach ($c in $candidates) {
        $inside = $false
        foreach ($w in (@($Geo.windows) + @($Geo.bars))) {
            if ($null -eq $w) { continue }
            $r = $w.physical
            if ($c[0] -ge $r[0] -and $c[0] -lt $r[0] + $r[2] -and $c[1] -ge $r[1] -and $c[1] -lt $r[1] + $r[3]) { $inside = $true }
        }
        if (-not $inside) { return $c }
    }
    return $candidates[0]
}
function Tap-Outside {
    $geo = Get-Geometry
    if ($null -eq $geo) { return }
    $c = Get-OutsidePoint $geo
    [void](Invoke-Finger @('tap', [string]$c[0], [string]$c[1]))
    Start-Sleep -Milliseconds $SettleMs
}
# Folder windows this run opened (a tap on a drive) go again.
$script:Explorer = New-Object -ComObject Shell.Application
$script:OwnFolders = @($script:Explorer.Windows() | Where-Object { $null -ne $_ } | ForEach-Object { $_.HWND })
function Close-Folders {
    foreach ($w in @($script:Explorer.Windows())) {
        if ($null -ne $w -and $script:OwnFolders -notcontains $w.HWND) { $w.Quit() }
    }
}
# Whatever is still open goes: a tap outside, then Esc for a menu that keeps.
function Close-All {
    Close-Folders
    Tap-Outside
    $geo = Get-Geometry
    if ($null -ne $geo -and (Get-OpenWindows $geo).Count -gt 0) {
        $shell = New-Object -ComObject WScript.Shell
        $shell.SendKeys('{ESC}')
        Start-Sleep -Milliseconds 400
    }
}

# Each step: was something opened, did the tap outside close it again. A tap
# opens one thing, and tooltips do not count for it.
function Test-Opens([string]$Step, [scriptblock]$Do, [bool]$MustOpen, [string]$WantItem, [bool]$IsTap = $false) {
    $before = Get-OpenWindows (Get-Geometry)
    & $Do
    Start-Sleep -Milliseconds $SettleMs
    if (-not (Test-Alive)) { Add-Result $Step 'FAIL' 'the shell went away'; return $null }
    $geo = Get-Geometry
    $new = @(Get-NewWindows $before $geo)
    if ($IsTap) { $new = @($new | Where-Object { $_ -notmatch '^ToolTip' }) }
    $things = @($new | Where-Object { $_ -notmatch '^ToolTip' })
    if ($things.Count -gt 1) {
        Add-Result $Step 'FAIL' ("one finger opened " + ($things -join ', '))
        return @{ Geo = $geo; New = $new }
    }
    if ($new.Count -eq 0) {
        if ($MustOpen) { Add-Result $Step 'FAIL' 'nothing opened' } else { Add-Result $Step 'INFO' 'nothing opened' }
        return $null
    }
    if ($WantItem -and -not (Test-OpenItem $geo $WantItem)) {
        Add-Result $Step 'FAIL' ("opened " + ($new -join ', ') + " without " + $WantItem)
    } else {
        Add-Result $Step 'PASS' ("opened " + ($new -join ', '))
    }
    return @{ Geo = $geo; New = $new }
}
function Test-ClosesOutside([string]$Step, $Opened) {
    if ($null -eq $Opened) { return }
    Tap-Outside
    $left = @(Get-NewWindows @() (Get-Geometry) | Where-Object { $Opened.New -contains $_ })
    if ($left.Count -gt 0) { Add-Result "$Step, tap outside" 'FAIL' ("still open: " + ($left -join ', ')); Close-All }
    else { Add-Result "$Step, tap outside" 'PASS' 'closed' }
}

# --- the run ------------------------------------------------------------------------
Write-Host "uShellNT touch tour: $Run"
foreach ($need in @((Join-Path $Bin 'ushellnt.exe'), $MsgExe, $Touch)) {
    if (-not (Test-Path $need)) {
        Add-Result 'start' 'FAIL' "missing: $need (USHELLNT_BUILD, USHELLNT_TOUCH; build with -DUSHELLNT_BUILD_DEVTOOLS=ON)"
        exit 1
    }
}
$screens = Invoke-Tool $Touch @('screens')
Add-Result 'screens' 'INFO' ($screens.Out -replace "`r?`n", '; ')

$env:PATH = (Join-Path $QtDir 'bin') + ';' + $env:PATH
$env:USHELLNT_STATE_DIR = Join-Path $Run 'state'
$env:USHELLNT_CONFIG_DIR = Join-Path $Run 'config'
$env:USHELLNT_INSTANCE = "touch-$PID"
$env:USHELLNT_CONTROL = "ushellnt-touch-$PID"
$env:QT_FORCE_STDERR_LOGGING = '1'
Remove-Item Env:USHELLNT_HERMETIC -ErrorAction SilentlyContinue # the real shell, real providers

# A clear desktop: the taps "outside" land on it, not on somebody's window.
$script:Explorer.MinimizeAll()

# A menu bar and a dock; Windows' taskbar stays.
$layout = Join-Path $Run 'layout.json'
[System.IO.File]::WriteAllText($layout, @'
{
  "replaceTaskbar": false,
  "surfaces": [
    {
      "plugin": "ushellnt.menubar",
      "edge": "top",
      "screens": "primary",
      "mode": "reserve",
      "slots": {
        "start": [
          { "id": "weather", "plugin": "ushellnt.widget.weather" },
          { "id": "nowplaying", "plugin": "ushellnt.widget.nowplaying" }
        ],
        "center": [
          { "id": "clock", "plugin": "ushellnt.widget.clock" }
        ],
        "end": [
          { "id": "disks", "plugin": "ushellnt.widget.disks" },
          { "id": "security", "plugin": "ushellnt.widget.security" },
          { "id": "battery", "plugin": "ushellnt.widget.battery" },
          { "id": "volume", "plugin": "ushellnt.widget.volume" },
          { "id": "control", "plugin": "ushellnt.widget.control" }
        ]
      }
    },
    {
      "plugin": "ushellnt.dock",
      "edge": "bottom",
      "screens": "primary",
      "mode": "reserve",
      "slots": {
        "center": [
          { "id": "apps", "plugin": "ushellnt.widget.apps", "size": "6x1" }
        ],
        "end": [
          { "id": "workspaces", "plugin": "ushellnt.widget.workspaces" },
          { "id": "tray", "plugin": "ushellnt.widget.tray", "size": "2x1" }
        ]
      }
    }
  ]
}
'@)

$shellArgs = '--plugins ' + (Quote-Arg (Join-Path $Source 'plugins')) + ' --plugins ' + (Quote-Arg (Join-Path $Source 'themes')) +
    ' --layout ' + (Quote-Arg $layout)
$logPath = Join-Path $Run 'shell.log'
$p = Start-Process -FilePath (Join-Path $Bin 'ushellnt.exe') -ArgumentList $shellArgs -PassThru `
    -RedirectStandardError $logPath -RedirectStandardOutput (Join-Path $Run 'shell-out.log')
$script:HostPid = $p.Id
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$up = $false
while (-not $up -and $sw.ElapsedMilliseconds -lt 90000) {
    $up = ((Invoke-Msg @('ping') 5000).Code -eq 0)
    if (-not $up) { Start-Sleep -Milliseconds 500 }
}
if (-not $up) {
    Add-Result 'start' 'FAIL' 'the shell did not answer "msg ping" in 90 s'
    exit 1
}
Start-Sleep -Seconds 4 # the bars settle, the providers answer
$geo = Get-Geometry
if ($null -eq $geo) {
    Add-Result 'msg geometry' 'FAIL' 'no JSON'
    exit 1
}
Add-Result 'msg geometry' 'PASS' ("$(@($geo.screens).Count) screens, $(@($geo.bars).Count) bars")

# The tiles, with the plugin each holds (the layout's ids are the instances).
$plugins = @{ }
foreach ($line in ((Invoke-Msg @('widgets')).Out -split "`r?`n")) {
    $parts = $line -split ' '
    if ($parts.Count -ge 4) { $plugins['tile:' + $parts[2]] = $parts[3] }
}

# 1. Every tile: tapped, tapped inside what opened, tapped outside; held, held again.
foreach ($bar in @($geo.bars)) {
    foreach ($item in @($bar.items)) {
        if ($null -eq $item -or -not $item.visible -or -not ('' + $item.name).StartsWith('tile:')) { continue }
        if ($item.physical[2] -lt 4 -or $item.physical[3] -lt 4) { continue } # takes no room now: no battery, nothing playing
        $plugin = '' + $plugins[$item.name]
        $label = "$($item.name) ($plugin)"
        if ($HoldOnly -notcontains $plugin) {
            $opened = Test-Opens "tap $label" { Tap $item.physical } ($TapOpens -contains $plugin) '' $true
            if ($null -ne $opened) {
                $w = Find-Window $opened.Geo $opened.New[0]
                if ($null -ne $w -and $w.physical[2] -gt 20 -and $w.physical[3] -gt 20) {
                    Tap @($w.physical[0], $w.physical[1], $w.physical[2], 12) # its top edge: no control there as a rule
                    Start-Sleep -Milliseconds $SettleMs
                    $still = Get-OpenWindows (Get-Geometry)
                    if ($still -contains $opened.New[0]) { Add-Result "$label, tap inside" 'PASS' 'stays open' }
                    else { Add-Result "$label, tap inside" 'WARN' 'closed by a tap inside (a control there?)' }
                }
            }
            Test-ClosesOutside "tap $label" $opened
            Close-All
        }
        # A tray icon's menu is the app's own (not the shell's window): not counted.
        $mustOpen = ($plugin -ne 'ushellnt.widget.tray')
        $held = Test-Opens "hold $label" { Hold $item.physical } $mustOpen ''
        if ($null -ne $held -and ($held.New -join ' ') -match 'touchTip') {
            # A tooltip for the finger: held again, the bar's menu.
            [void](Test-Opens "hold $label again" { Hold $item.physical } $true 'lockItem')
        }
        Close-All
    }
}

# 2. An empty part of each bar, tapped: nothing; held: the bar's menu. Found
# by stepping along the bar's middle line for a point no item covers.
$empty = $null
foreach ($bar in @($geo.bars)) {
    $r = $bar.physical
    $spot = $null
    $vertical = ($r[3] -gt $r[2])
    $length = $r[2]
    if ($vertical) { $length = $r[3] }
    for ($t = 8; $t -lt $length - 8 -and $null -eq $spot; $t += 12) {
        if ($vertical) { $c = @([int]($r[0] + $r[2] / 2), [int]($r[1] + $t)) } else { $c = @([int]($r[0] + $t), [int]($r[1] + $r[3] / 2)) }
        $covered = $false
        foreach ($item in @($bar.items)) {
            if ($null -eq $item) { continue }
            $q = $item.physical
            if ($c[0] -ge $q[0] - 4 -and $c[0] -lt $q[0] + $q[2] + 4 -and $c[1] -ge $q[1] - 4 -and $c[1] -lt $q[1] + $q[3] + 4) { $covered = $true }
        }
        if (-not $covered) { $spot = $c }
    }
    if ($null -eq $spot) { Add-Result "hold bar $($bar.bar) ($($bar.plugin))" 'INFO' 'no empty part'; continue }
    if ($null -eq $empty) { $empty = $spot }
    $before = Get-OpenWindows (Get-Geometry)
    [void](Invoke-Finger @('tap', [string]$spot[0], [string]$spot[1]))
    Start-Sleep -Milliseconds $SettleMs
    $new = @(Get-NewWindows $before (Get-Geometry) | Where-Object { $_ -notmatch '^ToolTip' })
    if ($new.Count -gt 0) { Add-Result "tap bar $($bar.bar) ($($bar.plugin))" 'FAIL' ("opened " + ($new -join ', ')); Close-All }
    else { Add-Result "tap bar $($bar.bar) ($($bar.plugin))" 'PASS' 'nothing opened' }
    [void](Test-Opens "hold bar $($bar.bar) ($($bar.plugin))" {
        [void](Invoke-Finger @('longpress', [string]$spot[0], [string]$spot[1], '1200'))
    } $true 'lockItem')
    Close-All
}

# 3. App buttons held: the app's menu (never tapped). The first three.
$apps = @()
foreach ($bar in @($geo.bars)) {
    foreach ($item in @($bar.items)) {
        if ($null -ne $item -and $item.visible -and ('' + $item.name).StartsWith('app:')) { $apps += $item }
    }
}
foreach ($item in ($apps | Select-Object -First 3)) {
    [void](Test-Opens "hold $($item.name)" { Hold $item.physical } $true 'closeAll')
    Close-All
}

# 4. Swipes: across the dock (along it), and in a long popover - the volume's
# mixer, whose items move when it scrolls.
$dock = @($geo.bars | Where-Object { $_.plugin -eq 'ushellnt.dock' })[0]
if ($null -ne $dock) {
    $r = $dock.physical
    $y = [int]($r[1] + $r[3] / 2)
    # Well away from the screen's edges: a swipe from the left one opens
    # Windows' widgets, and the next tap an article in them.
    [void](Invoke-Finger @('swipe', [string][int]($r[0] + $r[2] * 0.3), [string]$y,
                           [string][int]($r[0] + $r[2] * 0.7), [string]$y, '400'))
    Start-Sleep -Milliseconds $SettleMs
    if (Test-Alive) { Add-Result 'swipe along the dock' 'PASS' 'the shell is there' } else { Add-Result 'swipe along the dock' 'FAIL' 'the shell went away' }
    Close-All
    $c = Centre $r
    if ($null -ne $empty) {
        [void](Invoke-Finger @('twofinger-tap', [string]$empty[0], [string]$empty[1], '6'))
        Start-Sleep -Milliseconds $SettleMs
    }
    [void](Invoke-Finger @('pinch', [string]$c[0], [string]$c[1], '200', '60', '400'))
    Start-Sleep -Milliseconds $SettleMs
    if (Test-Alive) { Add-Result 'two fingers' 'PASS' 'the shell is there' } else { Add-Result 'two fingers' 'FAIL' 'the shell went away' }
    Close-All
}
$volume = $null
foreach ($bar in @($geo.bars)) {
    foreach ($item in @($bar.items)) {
        if ($null -ne $item -and $plugins[$item.name] -eq 'ushellnt.widget.volume') { $volume = $item }
    }
}
if ($null -ne $volume) {
    $opened = Test-Opens 'tap volume (mixer)' { Tap $volume.physical } $true '' $true
    if ($null -ne $opened) {
        $w = Find-Window $opened.Geo $opened.New[0]
        $first = @($w.items | Where-Object { $null -ne $_ -and ('' + $_.name).StartsWith('app:') })
        if ($first.Count -eq 0) {
            Add-Result 'swipe in the mixer' 'INFO' 'no app rows to scroll'
        } else {
            $y0 = $first[$first.Count - 1].physical[1]
            $p = $w.physical
            [void](Invoke-Finger @('swipe', [string]($p[0] + 12), [string]($p[1] + [int]($p[3] * 0.85)),
                                   [string]($p[0] + 12), [string]($p[1] + [int]($p[3] * 0.15)), '350'))
            Start-Sleep -Milliseconds $SettleMs
            $after = Find-Window (Get-Geometry) $opened.New[0]
            $moved = $null
            if ($null -ne $after) {
                $same = @($after.items | Where-Object { $null -ne $_ -and $_.name -eq $first[$first.Count - 1].name })
                if ($same.Count -gt 0) { $moved = $y0 - $same[0].physical[1] }
            }
            if ($null -eq $after) { Add-Result 'swipe in the mixer' 'FAIL' 'the mixer closed' }
            elseif ($null -ne $moved -and $moved -gt 10) { Add-Result 'swipe in the mixer' 'PASS' "scrolled $moved px" }
            else { Add-Result 'swipe in the mixer' 'INFO' 'did not move (short enough not to scroll?)' }
        }
        Test-ClosesOutside 'tap volume (mixer)' $opened
    }
    Close-All
}

# 5. With the clock's card open, one tap on the volume: the card goes and the
# mixer comes, as with one click of the mouse.
$clock = $null
foreach ($bar in @($geo.bars)) {
    foreach ($item in @($bar.items)) {
        if ($null -ne $item -and $plugins[$item.name] -eq 'ushellnt.widget.clock') { $clock = $item }
    }
}
if ($null -ne $clock -and $null -ne $volume) {
    $card = Test-Opens 'tap clock (a card to tap past)' { Tap $clock.physical } $true '' $true
    if ($null -ne $card) {
        $other = Test-Opens 'tap volume past the open card' { Tap $volume.physical } $true '' $true
        if ($null -ne $other) {
            if ((Get-OpenWindows $other.Geo) -contains $card.New[0]) { Add-Result 'the card tapped past' 'FAIL' 'still open' }
            else { Add-Result 'the card tapped past' 'PASS' 'closed' }
            Tap $volume.physical # its own tile: only closes it
            Start-Sleep -Milliseconds $SettleMs
            if ((Get-OpenWindows (Get-Geometry)) -contains $other.New[0]) { Add-Result 'tap volume again' 'FAIL' 'still open' }
            else { Add-Result 'tap volume again' 'PASS' 'closed' }
        }
    }
    Close-All
}

# --- the end ------------------------------------------------------------------------
Close-Folders
$alive = Test-Alive
if (-not $alive) { Add-Result 'end' 'FAIL' 'the shell went away during the tour' }
if (-not $KeepRunning) {
    [void](Invoke-Msg @('quit') 10000)
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt 20000 -and (Test-Alive)) { Start-Sleep -Milliseconds 500 }
    # Only this run's process: the user's shell has another instance.
    if (Test-Alive) { Stop-Process -Id $script:HostPid -Force -ErrorAction SilentlyContinue }
}
if (Test-Path $logPath) { Copy-Item $logPath $Out -ErrorAction SilentlyContinue }

$fails = @($script:Results | Where-Object { $_.Status -eq 'FAIL' })
$lines = New-Object System.Collections.ArrayList
[void]$lines.Add("uShellNT touch tour $(Get-Date -Format 's'): $($fails.Count) failed of $($script:Results.Count) steps")
foreach ($res in $script:Results) { [void]$lines.Add(('{0,-5} {1}  {2}' -f $res.Status, $res.Step, $res.Detail)) }
[void]$lines.Add("pictures and the log: $Out")
[System.IO.File]::WriteAllLines((Join-Path $Out 'touch-tour.txt'), [string[]]$lines)
Write-Host ''
Write-Host $lines[0]
if ($fails.Count -gt 0) { exit 1 }
exit 0

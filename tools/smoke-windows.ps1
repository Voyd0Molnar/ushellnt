# SPDX-License-Identifier: MPL-2.0
<#
Smoke run: the built shell, started for real (not offscreen), clicked through.

  powershell -NoProfile -ExecutionPolicy Bypass -File tools\smoke-windows.ps1
  tools\smoke-windows.cmd [-Repeat 20] [-NoGuard] [-KeepRunning] [-Skip a,b]

Run it in the Windows VM after tools\build-windows.cmd (go.cmd runs it when
SMOKE=1 is set). It starts the guard and the shell from the build folder with
a state and settings folder of its own under %TEMP%, its own instance key and
control pipe, and a layout of its own that never replaces Windows' taskbar -
the user's shell, layout and taskbar are not touched. Then it:
  - finds every widget tile on the bars through UI Automation (Qt names the
    elements after their objectName, "tile:<id>") and clicks each, measures
    how long its popover takes to show, takes a screenshot, presses Esc and
    checks the popover went and the keyboard came back;
  - opens the bars' menus (right click), the overflow menus, the Control
    Center, the palette, the start menu, every panel and every welcome page;
  - stresses: each popover opened and closed -Repeat times, edit mode on and
    off, every theme, a few colour schemes, another language, resync and a
    QML reload, a provider killed (it must come back), the shell killed (the
    guard must start it again), then "ushellnt restore-taskbar" and Windows'
    taskbar must be shown;
  - collects crashes (the shell gone, crash files), QML errors from the log
    and the timings.
It prints a summary and writes %LOCALAPPDATA%\ushellnt-build\smoke-summary.txt
(the VM's share is read-only) with the screenshots and the log beside it in
%LOCALAPPDATA%\ushellnt-build\smoke. Exit code 1 on a crash or a QML error.

Windows PowerShell 5.1 syntax only (tools/check-sources.py checks it).
Clicks are real mouse input: do not use the VM while it runs.
#>
param(
    [string]$Build = (Join-Path $env:LOCALAPPDATA 'ushellnt-build'),
    [string]$Source = (Join-Path $env:LOCALAPPDATA 'ushellnt-build-src'),
    [string]$QtDir = 'C:\Qt\6.8.3\msvc2022_64',
    [int]$Repeat = 20,
    [int]$BudgetMs = 100,
    # Widgets not clicked: the apps would start programs, the tray its icons'
    # programs, the workspaces would move the desktop away from the run.
    [string[]]$Skip = @('ushellnt.widget.apps', 'ushellnt.widget.tray', 'ushellnt.widget.workspaces'),
    [switch]$NoGuard,
    [switch]$KeepRunning
)

Set-StrictMode -Version 1
$ErrorActionPreference = 'Continue'

# --- where things go ------------------------------------------------------------
$Bin = Join-Path $Build 'bin'
$MsgExe = Join-Path $Bin 'ushellnt.com'
$Out = Join-Path $Build 'smoke'
$SummaryPath = Join-Path $Build 'smoke-summary.txt'
$Run = Join-Path $env:TEMP ('ushellnt-smoke-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
$QmlProblem = 'TypeError|ReferenceError|Binding loop|QML.*Error|failed to load'

if (Test-Path $Out) { Remove-Item -Recurse -Force $Out -ErrorAction SilentlyContinue }
New-Item -ItemType Directory -Force -Path $Out, $Run, (Join-Path $Run 'state'), (Join-Path $Run 'config') | Out-Null

$script:Results = New-Object System.Collections.ArrayList
$script:QmlErrors = New-Object System.Collections.ArrayList
$script:Timings = New-Object System.Collections.ArrayList
$script:ExpectGone = $false
$script:HostPid = 0
$script:GuardPid = 0
$script:LogPath = ''
$script:LogOffset = 0
$script:Shot = 0

function Add-Result([string]$Step, [string]$Status, [string]$Detail) {
    [void]$script:Results.Add([pscustomobject]@{ Step = $Step; Status = $Status; Detail = $Detail })
    Write-Host ('{0,-5} {1}  {2}' -f $Status, $Step, $Detail)
}

# --- input, windows, screen -------------------------------------------------------
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class SmokeNative {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }
    delegate bool EnumProc(IntPtr h, IntPtr l);

    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc proc, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] static extern int GetSystemMetrics(int index);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h, int attr, out int value, int size);

    public static void Click(int x, int y, bool right) {
        SetCursorPos(x, y);
        System.Threading.Thread.Sleep(40);
        uint down = 0x0002, up = 0x0004;
        if (right) { down = 0x0008; up = 0x0010; }
        mouse_event(down, 0, 0, 0, UIntPtr.Zero);
        mouse_event(up, 0, 0, 0, UIntPtr.Zero);
    }
    public static void Park() { SetCursorPos(GetSystemMetrics(0) / 2, GetSystemMetrics(1) / 3); }
    public static void Key(byte vk) {
        keybd_event(vk, 0, 0, UIntPtr.Zero);
        keybd_event(vk, 0, 2, UIntPtr.Zero);
    }
    static bool Cloaked(IntPtr h) {
        int v = 0;
        if (DwmGetWindowAttribute(h, 14, out v, 4) != 0) return false; // DWMWA_CLOAKED
        return v != 0;
    }
    // The shown, uncloaked top-level windows of a process.
    public static long[] Windows(uint pid) {
        List<long> list = new List<long>();
        EnumWindows(delegate (IntPtr h, IntPtr l) {
            uint p;
            GetWindowThreadProcessId(h, out p);
            if (p == pid && IsWindowVisible(h) && !Cloaked(h)) {
                RECT r;
                GetWindowRect(h, out r);
                if (r.Right - r.Left > 1 && r.Bottom - r.Top > 1) list.Add(h.ToInt64());
            }
            return true;
        }, IntPtr.Zero);
        return list.ToArray();
    }
    public static int[] Rect(long h) {
        RECT r;
        GetWindowRect(new IntPtr(h), out r);
        return new int[] { r.Left, r.Top, r.Right, r.Bottom };
    }
    public static string Title(long h) {
        StringBuilder s = new StringBuilder(256);
        GetWindowText(new IntPtr(h), s, 256);
        return s.ToString();
    }
    public static bool TaskbarShown() {
        IntPtr h = FindWindow("Shell_TrayWnd", null);
        return h != IntPtr.Zero && IsWindowVisible(h);
    }
    public static int ScreenWidth() { return GetSystemMetrics(0); }
    public static int ScreenHeight() { return GetSystemMetrics(1); }
}
'@
[void][SmokeNative]::SetProcessDPIAware()
$AE = [System.Windows.Automation.AutomationElement]

function Save-Shot([int[]]$Rect, [string]$What) {
    $w = $Rect[2] - $Rect[0]
    $h = $Rect[3] - $Rect[1]
    if ($w -le 0 -or $h -le 0) { return }
    $script:Shot++
    $name = ('{0:D3}-{1}.png' -f $script:Shot, ($What -replace '[^A-Za-z0-9._-]', '_'))
    try {
        $bmp = New-Object System.Drawing.Bitmap -ArgumentList $w, $h
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($Rect[0], $Rect[1], 0, 0, $bmp.Size)
        $bmp.Save((Join-Path $Out $name), [System.Drawing.Imaging.ImageFormat]::Png)
        $g.Dispose()
        $bmp.Dispose()
    } catch {
        Write-Host "screenshot failed: $_"
    }
}

function Save-Screen([string]$What) {
    Save-Shot @(0, 0, [SmokeNative]::ScreenWidth(), [SmokeNative]::ScreenHeight()) $What
}

# --- the shell's processes and its console client --------------------------------
function Get-Child([int]$ParentPid, [string]$Name) {
    @(Get-CimInstance Win32_Process -Filter "Name='$Name' AND ParentProcessId=$ParentPid" -ErrorAction SilentlyContinue)
}

function Test-Alive([int]$ProcessId) {
    if ($ProcessId -le 0) { return $false }
    return [bool](Get-Process -Id $ProcessId -ErrorAction SilentlyContinue)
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
    try {
        $p = [System.Diagnostics.Process]::Start($psi)
    } catch {
        return [pscustomobject]@{ Code = -2; Out = ''; Err = "cannot start ${MsgExe}: $_" }
    }
    $o = $p.StandardOutput.ReadToEndAsync()
    $e = $p.StandardError.ReadToEndAsync()
    if (-not $p.WaitForExit($TimeoutMs)) {
        try { $p.Kill() } catch { }
        return [pscustomobject]@{ Code = -1; Out = ''; Err = 'no answer in time' }
    }
    return [pscustomobject]@{ Code = $p.ExitCode; Out = $o.Result.Trim(); Err = $e.Result.Trim() }
}

function Wait-Ping([int]$TimeoutMs = 90000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        $r = Invoke-Msg @('ping') 5000
        if ($r.Code -eq 0) { return $true }
        Start-Sleep -Milliseconds 500
    }
    return $false
}

# The shell's process: the guard's child, or the one started directly.
function Find-Host([int]$TimeoutMs = 60000) {
    if ($NoGuard) { return $script:HostPid }
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        $c = Get-Child $script:GuardPid 'ushellnt.exe'
        if ($c.Count -gt 0) { return [int]$c[0].ProcessId }
        Start-Sleep -Milliseconds 300
    }
    return 0
}

# The log lines written since the last look, matched against QML problems.
function Read-NewLog {
    if (-not $script:LogPath -or -not (Test-Path $script:LogPath)) { return @() }
    $share = [System.IO.FileShare]::ReadWrite -bor [System.IO.FileShare]::Delete
    $text = ''
    try {
        $fs = [System.IO.File]::Open($script:LogPath, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, $share)
        try {
            if ($fs.Length -lt $script:LogOffset) { $script:LogOffset = 0 } # rotated
            [void]$fs.Seek($script:LogOffset, [System.IO.SeekOrigin]::Begin)
            $reader = New-Object System.IO.StreamReader -ArgumentList $fs
            $text = $reader.ReadToEnd()
            $script:LogOffset = $fs.Length
        } finally {
            $fs.Dispose()
        }
    } catch {
        return @()
    }
    return @($text -split "`r?`n" | Where-Object { $_ })
}

# After each step: did the shell survive, and did QML complain?
function Check-Step([string]$Step) {
    $bad = @(Read-NewLog | Where-Object { $_ -match $QmlProblem })
    foreach ($line in $bad) { [void]$script:QmlErrors.Add("[$Step] $line") }
    if ($bad.Count -gt 0) {
        Add-Result $Step 'FAIL' ("QML: " + $bad[0] + $(if ($bad.Count -gt 1) { " (+$($bad.Count - 1) more)" } else { '' }))
    }
    if (-not $script:ExpectGone -and -not (Test-Alive $script:HostPid)) {
        Add-Result $Step 'FAIL' "the shell (pid $($script:HostPid)) is gone - a crash"
        if ($NoGuard) { return $false }
        $script:HostPid = Find-Host
        if ($script:HostPid -eq 0 -or -not (Wait-Ping)) {
            Add-Result $Step 'FAIL' 'the guard did not bring the shell back'
            return $false
        }
        Add-Result $Step 'INFO' "the guard started it again (pid $($script:HostPid))"
    }
    return $true
}

function Get-ShellWindows { return @([SmokeNative]::Windows([uint32]$script:HostPid)) }

# Waits for a shown window of the shell that was not there before.
function Wait-NewWindow([long[]]$Before, [int]$TimeoutMs = 3000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        $new = @(Get-ShellWindows | Where-Object { $Before -notcontains $_ })
        if ($new.Count -gt 0) { return [pscustomobject]@{ Window = $new[0]; Ms = $sw.ElapsedMilliseconds } }
        Start-Sleep -Milliseconds 10
    }
    return $null
}

function Wait-Gone([long]$Window, [int]$TimeoutMs = 3000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        if (@(Get-ShellWindows) -notcontains $Window) { return $true }
        Start-Sleep -Milliseconds 20
    }
    return $false
}

# A msg command that should show a window: shown, photographed, closed.
function Test-MsgWindow([string]$Step, [string[]]$Open, [string[]]$Close) {
    $before = Get-ShellWindows
    $r = Invoke-Msg $Open
    if ($r.Code -ne 0) {
        Add-Result $Step 'FAIL' ("msg " + ($Open -join ' ') + " -> " + $r.Code + " " + $r.Err)
        [void](Check-Step $Step)
        return
    }
    $w = Wait-NewWindow $before 5000
    if ($w) {
        Start-Sleep -Milliseconds 400 # its first frames
        Save-Shot ([SmokeNative]::Rect($w.Window)) $Step
        Add-Result $Step 'PASS' ("shown in $($w.Ms) ms")
    } else {
        Add-Result $Step 'WARN' 'no new window shown'
    }
    if ($Close) {
        [void](Invoke-Msg $Close)
        if ($w -and -not (Wait-Gone $w.Window)) { Add-Result $Step 'FAIL' 'still shown after closing it' }
    }
    [void](Check-Step $Step)
}

# --- the widgets on the bars --------------------------------------------------------
# Every tile Qt's UI Automation shows: its AutomationId carries the QML
# objectName ("tile:<id>"; "more:<slot>" for a slot's overflow button).
function Get-Tiles {
    $found = New-Object System.Collections.ArrayList
    $cond = New-Object System.Windows.Automation.PropertyCondition -ArgumentList $AE::ProcessIdProperty, ([int]$script:HostPid)
    $tops = $AE::RootElement.FindAll([System.Windows.Automation.TreeScope]::Children, $cond)
    foreach ($top in $tops) {
        $all = $top.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
        foreach ($e in $all) {
            $id = ''
            $name = ''
            try {
                $id = [string]$e.Current.AutomationId
                $name = [string]$e.Current.Name
                $rect = $e.Current.BoundingRectangle
                $hidden = $e.Current.IsOffscreen
            } catch {
                continue
            }
            $m = [regex]::Match($id, '(?:^|\.)(tile|more):([^.]+)')
            if (-not $m.Success) { continue }
            [void]$found.Add([pscustomobject]@{
                    Kind = $m.Groups[1].Value; Id = $m.Groups[2].Value; Name = $name
                    Rect = $rect; Hidden = ($hidden -or $rect.IsEmpty -or $rect.Width -lt 2)
                })
        }
    }
    return $found
}

# Clicks a tile: the popover's window, how long it took, Esc, focus back.
function Test-Tile($Tile, [string]$Step, [bool]$Quiet) {
    $x = [int]($Tile.Rect.X + $Tile.Rect.Width / 2)
    $y = [int]($Tile.Rect.Y + $Tile.Rect.Height / 2)
    $before = Get-ShellWindows
    $focus = [SmokeNative]::GetForegroundWindow()
    [SmokeNative]::Click($x, $y, $false)
    $w = Wait-NewWindow $before 3000
    if (-not $w) {
        if (-not $Quiet) { Add-Result $Step 'WARN' 'no popover window (a toggle, or a menu inside the bar)' }
        [SmokeNative]::Key(0x1B)
        [SmokeNative]::Park()
        return $null
    }
    [void]$script:Timings.Add([pscustomobject]@{ Step = $Step; Ms = $w.Ms })
    if (-not $Quiet) {
        Start-Sleep -Milliseconds 300
        Save-Shot ([SmokeNative]::Rect($w.Window)) $Step
    }
    [SmokeNative]::Key(0x1B) # Esc
    $gone = Wait-Gone $w.Window 2000
    if (-not $gone) {
        [SmokeNative]::Click($x, $y, $false) # a second click closes it
        $gone = Wait-Gone $w.Window 2000
        if (-not $Quiet) { Add-Result $Step 'WARN' 'Esc did not close the popover' }
    }
    [SmokeNative]::Park()
    if (-not $Quiet) {
        $status = 'PASS'
        $detail = "popover in $($w.Ms) ms"
        if ($w.Ms -gt $BudgetMs) { $status = 'WARN'; $detail += " (over the $BudgetMs ms budget)" }
        if (-not $gone) { $status = 'FAIL'; $detail += '; it stays open' }
        Start-Sleep -Milliseconds 150
        if ($gone -and [SmokeNative]::GetForegroundWindow() -ne $focus) { $detail += '; the keyboard did not come back' }
        Add-Result $Step $status $detail
    }
    return $w.Ms
}

# --- the run ------------------------------------------------------------------------
Write-Host "uShellNT smoke run: $Run"
if (-not (Test-Path (Join-Path $Bin 'ushellnt.exe'))) {
    Add-Result 'start' 'FAIL' "no build in $Bin"
    exit 1
}

$env:PATH = (Join-Path $QtDir 'bin') + ';' + $env:PATH
$env:USHELLNT_STATE_DIR = Join-Path $Run 'state'
$env:USHELLNT_CONFIG_DIR = Join-Path $Run 'config'
$env:USHELLNT_INSTANCE = "smoke-$PID"
$env:USHELLNT_CONTROL = "ushellnt-smoke-$PID"
$env:QT_FORCE_STDERR_LOGGING = '1'
Remove-Item Env:USHELLNT_HERMETIC -ErrorAction SilentlyContinue # the real shell, real providers

# Every widget on two bars; Windows' taskbar stays.
$layout = Join-Path $Run 'layout.json'
[System.IO.File]::WriteAllText($layout, @'
{
  "theme": "ushellnt.theme.liquid",
  "replaceTaskbar": false,
  "surfaces": [
    {
      "plugin": "ushellnt.menubar",
      "edge": "top",
      "screens": "primary",
      "mode": "reserve",
      "slots": {
        "start": [
          { "id": "aiusage", "plugin": "ushellnt.widget.aiusage" },
          { "id": "weather", "plugin": "ushellnt.widget.weather" },
          { "id": "meeting", "plugin": "ushellnt.widget.meeting" },
          { "id": "nowplaying", "plugin": "ushellnt.widget.nowplaying" },
          { "id": "timeuse", "plugin": "ushellnt.widget.timeuse" }
        ],
        "center": [
          { "id": "clock", "plugin": "ushellnt.widget.clock" }
        ],
        "end": [
          { "id": "sysmon", "plugin": "ushellnt.widget.sysmon" },
          { "id": "disks", "plugin": "ushellnt.widget.disks" },
          { "id": "keyboard", "plugin": "ushellnt.widget.keyboard" },
          { "id": "machine", "plugin": "ushellnt.widget.machine" },
          { "id": "netdrives", "plugin": "ushellnt.widget.netdrives" },
          { "id": "printer", "plugin": "ushellnt.widget.printer" },
          { "id": "privacy", "plugin": "ushellnt.widget.privacy" },
          { "id": "security", "plugin": "ushellnt.widget.security" },
          { "id": "vpn", "plugin": "ushellnt.widget.vpn" },
          { "id": "brightness", "plugin": "ushellnt.widget.brightness" },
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
          { "id": "script", "plugin": "ushellnt.widget.script" },
          { "id": "tray", "plugin": "ushellnt.widget.tray", "size": "2x1" }
        ]
      }
    }
  ]
}
'@)

# Crash files written before the run do not count.
$crashFiles = @('ushellnt-crash.txt', 'ushellnt-provider-crash.txt', 'ushellnt-guard-crash.txt') |
    ForEach-Object { Join-Path $env:TEMP $_ }
$crashBefore = @{}
foreach ($f in $crashFiles) {
    if (Test-Path $f) { $crashBefore[$f] = (Get-Item $f).LastWriteTimeUtc } else { $crashBefore[$f] = [datetime]::MinValue }
}

$shellArgs = '--plugins ' + (Quote-Arg (Join-Path $Source 'plugins')) + ' --plugins ' + (Quote-Arg (Join-Path $Source 'themes')) +
    ' --layout ' + (Quote-Arg $layout)
$started = [System.Diagnostics.Stopwatch]::StartNew()
if ($NoGuard) {
    $script:LogPath = Join-Path $Run 'shell.log'
    $p = Start-Process -FilePath (Join-Path $Bin 'ushellnt.exe') -ArgumentList $shellArgs -PassThru `
        -RedirectStandardError $script:LogPath -RedirectStandardOutput (Join-Path $Run 'shell-out.log')
    $script:HostPid = $p.Id
} else {
    $script:LogPath = Join-Path $env:USHELLNT_STATE_DIR 'guard.log'
    $g = Start-Process -FilePath (Join-Path $Bin 'ushellnt-guard.exe') -ArgumentList $shellArgs -PassThru
    $script:GuardPid = $g.Id
    $script:HostPid = Find-Host
}
if ($script:HostPid -eq 0 -or -not (Wait-Ping)) {
    Add-Result 'start' 'FAIL' 'the shell did not answer "msg ping" in 90 s'
} else {
    Add-Result 'start' 'PASS' ("answers after $($started.ElapsedMilliseconds) ms (pid $($script:HostPid))")
    $v = Invoke-Msg @('version')
    Add-Result 'version' 'INFO' $v.Out
}
$ok = $script:HostPid -ne 0 -and (Test-Alive $script:HostPid)

if ($ok) {
    Start-Sleep -Seconds 3 # the bars' first frames, the providers
    [void](Invoke-Msg @('panel', 'ushellnt.panel.welcome', 'close')) # a first start shows it
    Start-Sleep -Milliseconds 500
    Save-Screen 'start'
    $ok = Check-Step 'start'
}

# The widget instances: id -> plugin.
$plugins = @{}
if ($ok) {
    foreach ($line in ((Invoke-Msg @('widgets')).Out -split "`r?`n")) {
        $f = $line -split ' '
        if ($f.Count -ge 4) { $plugins[$f[2]] = $f[3] }
    }
}

# 1. Every visible tile, once.
$popoverTiles = New-Object System.Collections.ArrayList
if ($ok) {
    $tiles = @(Get-Tiles)
    if ($tiles.Count -eq 0) {
        Add-Result 'tiles' 'FAIL' 'UI Automation shows no "tile:" element of the shell - no bars, or no objectName ids'
    } else {
        Add-Result 'tiles' 'INFO' ("$(@($tiles | Where-Object { $_.Kind -eq 'tile' }).Count) tiles, " +
            "$(@($tiles | Where-Object { $_.Hidden }).Count) hidden in an overflow")
    }
    foreach ($t in $tiles) {
        if ($t.Kind -ne 'tile') { continue }
        $plugin = [string]$plugins[$t.Id]
        $step = "widget $($t.Id)"
        if ($Skip -contains $plugin) { Add-Result $step 'SKIP' "$plugin is not clicked (-Skip)"; continue }
        if ($t.Hidden) { Add-Result $step 'SKIP' 'not on screen (overflow)'; continue }
        $ms = Test-Tile $t $step $false
        if ($ms -ne $null) { [void]$popoverTiles.Add($t) }
        if (-not (Check-Step $step)) { $ok = $false; break }
    }
    # The overflow buttons: their menu, then Esc.
    foreach ($t in @(Get-Tiles | Where-Object { $_.Kind -eq 'more' -and -not $_.Hidden })) {
        [void](Test-Tile $t "overflow $($t.Id)" $false)
        if (-not (Check-Step "overflow $($t.Id)")) { $ok = $false; break }
    }
}

# 2. The bars' own menus: a right click at each bar's inner edge.
if ($ok) {
    $i = 0
    foreach ($bar in (Get-ShellWindows)) {
        $i++
        $r = [SmokeNative]::Rect($bar)
        $before = Get-ShellWindows
        [SmokeNative]::Click($r[0] + 4, [int](($r[1] + $r[3]) / 2), $true)
        $w = Wait-NewWindow $before 2000
        if ($w) {
            Start-Sleep -Milliseconds 300
            Save-Shot ([SmokeNative]::Rect($w.Window)) "bar-menu-$i"
            Add-Result "bar menu $i" 'PASS' "shown in $($w.Ms) ms"
        } else {
            Add-Result "bar menu $i" 'INFO' 'no menu window (a menu inside the bar, or not a bar)'
        }
        [SmokeNative]::Key(0x1B)
        [SmokeNative]::Park()
        Start-Sleep -Milliseconds 300
        if (-not (Check-Step "bar menu $i")) { $ok = $false; break }
    }
}

# 3. What msg opens: Control Center, palette, start, the panels, welcome.
if ($ok) {
    Test-MsgWindow 'control center' @('control', 'open') @('control', 'close')
    Test-MsgWindow 'palette' @('palette', 'open') @('palette', 'close')
    Test-MsgWindow 'start menu' @('start') $null
    [SmokeNative]::Key(0x1B)
    foreach ($line in ((Invoke-Msg @('panels')).Out -split "`r?`n")) {
        $id = ($line -split "`t")[0]
        if (-not $id) { continue }
        Test-MsgWindow "panel $id" @('panel', $id, 'open') @('panel', $id, 'close')
    }
    foreach ($page in @('look', 'start', 'missing', 'keys', 'about')) {
        Test-MsgWindow "welcome $page" @('welcome', $page) @('panel', 'ushellnt.panel.welcome', 'close')
    }
    $ok = Test-Alive $script:HostPid
}

# 4. Stress.
if ($ok) {
    $tries = 0
    $failed = 0
    foreach ($t in $popoverTiles) {
        for ($n = 0; $n -lt $Repeat; $n++) {
            $tries++
            $fresh = @(Get-Tiles | Where-Object { $_.Kind -eq 'tile' -and $_.Id -eq $t.Id })
            if ($fresh.Count -eq 0) { $failed++; continue }
            $ms = Test-Tile $fresh[0] "repeat $($t.Id)" $true
            if ($ms -eq $null) { $failed++ }
        }
        if (-not (Check-Step "repeat $($t.Id)")) { $ok = $false; break }
    }
    $status = 'PASS'
    if ($failed -gt 0) { $status = 'WARN' }
    Add-Result 'popovers again and again' $status "$tries opened and closed, $failed without a popover"
}

function Test-Msg([string]$Step, [string[]]$MsgArgs, [int]$SettleMs = 1500) {
    $r = Invoke-Msg $MsgArgs
    Start-Sleep -Milliseconds $SettleMs
    $alive = Wait-Ping 30000
    if ($r.Code -ne 0) { Add-Result $Step 'FAIL' ("msg " + ($MsgArgs -join ' ') + " -> " + $r.Code + " " + $r.Err) }
    elseif (-not $alive) { Add-Result $Step 'FAIL' 'no answer afterwards' }
    else { Add-Result $Step 'PASS' $r.Out }
    return (Check-Step $Step)
}

if ($ok) {
    $ok = Test-Msg 'edit mode on' @('edit', 'on')
    Save-Screen 'edit-mode'
    if ($ok) { $ok = Test-Msg 'edit mode off' @('edit', 'off') }
}
if ($ok) {
    foreach ($line in ((Invoke-Msg @('themes')).Out -split "`r?`n")) {
        $id = ($line -split "`t")[0]
        if (-not $id) { continue }
        $ok = Test-Msg "theme $id" @('theme', $id) 2500
        Save-Screen "theme-$id"
        if (-not $ok) { break }
    }
    if ($ok) { $ok = Test-Msg 'theme back' @('theme', 'ushellnt.theme.liquid') }
}
if ($ok) {
    $schemes = @((Invoke-Msg @('schemes')).Out -split "`r?`n" | Where-Object { $_ } | Select-Object -First 3)
    foreach ($s in $schemes) {
        $ok = Test-Msg "colors $s" @('colors', ($s -split "`t")[0])
        if (-not $ok) { break }
    }
    if ($ok) { $ok = Test-Msg 'colors back' @('colors', 'theme') }
}
if ($ok) {
    $ok = Test-Msg 'language pl' @('language', 'pl') 2500
    Save-Screen 'language-pl'
    if ($ok) { $ok = Test-Msg 'language en' @('language', 'en') 2500 }
}
if ($ok) { $ok = Test-Msg 'resync' @('resync') 3000 }
if ($ok) {
    $ok = Test-Msg 'reload' @('reload') 5000
    if ($ok) {
        $count = @(Get-Tiles | Where-Object { $_.Kind -eq 'tile' }).Count
        if ($count -eq 0) { Add-Result 'reload' 'FAIL' 'no tiles after the QML reload' }
    }
}
Add-Result 'text scale' 'SKIP' 'no msg command sets it (the offscreen tests cover it)'

# 5. A provider killed: it must come back.
if ($ok) {
    $providers = @(Get-Child $script:HostPid 'ushellnt-provider.exe')
    if ($providers.Count -eq 0) {
        Add-Result 'provider killed' 'WARN' 'no provider process to kill'
    } else {
        $victim = $providers[0]
        Stop-Process -Id $victim.ProcessId -Force -ErrorAction SilentlyContinue
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        $back = $false
        while ($sw.ElapsedMilliseconds -lt 60000) {
            Start-Sleep -Milliseconds 500
            $now = @(Get-Child $script:HostPid 'ushellnt-provider.exe')
            if ($now.Count -ge $providers.Count -and @($now | Where-Object { $_.ProcessId -eq $victim.ProcessId }).Count -eq 0) {
                $back = $true
                break
            }
        }
        if ($back) { Add-Result 'provider killed' 'PASS' "back after $($sw.ElapsedMilliseconds) ms ($($providers.Count) providers)" }
        else { Add-Result 'provider killed' 'FAIL' "pid $($victim.ProcessId) not replaced in 60 s" }
        $ok = Check-Step 'provider killed'
    }
}

# 6. The shell killed: the guard must start it again.
if ($ok -and -not $NoGuard) {
    $old = $script:HostPid
    $script:ExpectGone = $true
    Stop-Process -Id $old -Force -ErrorAction SilentlyContinue
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $new = 0
    while ($sw.ElapsedMilliseconds -lt 60000 -and $new -eq 0) {
        Start-Sleep -Milliseconds 300
        $c = @(Get-Child $script:GuardPid 'ushellnt.exe' | Where-Object { $_.ProcessId -ne $old })
        if ($c.Count -gt 0) { $new = [int]$c[0].ProcessId }
    }
    $script:ExpectGone = $false
    if ($new -ne 0 -and (Wait-Ping)) {
        $script:HostPid = $new
        Add-Result 'shell killed' 'PASS' "the guard started it again in $($sw.ElapsedMilliseconds) ms"
    } else {
        Add-Result 'shell killed' 'FAIL' 'the guard did not start the shell again in 60 s'
        $ok = $false
    }
    if ($ok) { $ok = Check-Step 'shell killed' }
}

# 7. The way back.
$r = Invoke-Msg @('restore-taskbar') 30000
if ($r.Code -eq 0 -and [SmokeNative]::TaskbarShown()) { Add-Result 'restore-taskbar' 'PASS' $r.Out }
else { Add-Result 'restore-taskbar' 'FAIL' ("exit $($r.Code), taskbar shown: $([SmokeNative]::TaskbarShown()) $($r.Out) $($r.Err)") }

# --- the end ------------------------------------------------------------------------
Save-Screen 'end'
[void](Check-Step 'end')
if (-not $KeepRunning) {
    $script:ExpectGone = $true
    [void](Invoke-Msg @('quit') 10000)
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt 30000 -and ((Test-Alive $script:HostPid) -or (Test-Alive $script:GuardPid))) {
        Start-Sleep -Milliseconds 500
    }
    # Only this run's processes: the user's shell has another instance.
    foreach ($id in @($script:GuardPid, $script:HostPid)) {
        if (Test-Alive $id) { Stop-Process -Id $id -Force -ErrorAction SilentlyContinue }
    }
}
foreach ($line in (Read-NewLog | Where-Object { $_ -match $QmlProblem })) { [void]$script:QmlErrors.Add("[end] $line") }
foreach ($f in $crashFiles) {
    if ((Test-Path $f) -and (Get-Item $f).LastWriteTimeUtc -gt $crashBefore[$f]) {
        Add-Result 'crash file' 'FAIL' $f
        Copy-Item $f $Out -ErrorAction SilentlyContinue
    }
}
if ($script:LogPath -and (Test-Path $script:LogPath)) { Copy-Item $script:LogPath $Out -ErrorAction SilentlyContinue }

$fails = @($script:Results | Where-Object { $_.Status -eq 'FAIL' })
$warns = @($script:Results | Where-Object { $_.Status -eq 'WARN' })
$lines = New-Object System.Collections.ArrayList
[void]$lines.Add("uShellNT smoke run $(Get-Date -Format 's'): $($fails.Count) failed, $($warns.Count) warnings, " +
    "$($script:QmlErrors.Count) QML problems in the log")
if ($script:Timings.Count -gt 0) {
    $sorted = @($script:Timings | Sort-Object Ms)
    $median = $sorted[[int][Math]::Floor($sorted.Count / 2)].Ms
    $slowest = $sorted[$sorted.Count - 1]
    $over = @($sorted | Where-Object { $_.Ms -gt $BudgetMs }).Count
    [void]$lines.Add("popovers: $($sorted.Count) opened, median $median ms, slowest $($slowest.Ms) ms ($($slowest.Step)), " +
        "$over over $BudgetMs ms")
}
foreach ($res in $script:Results) {
    if ($res.Status -ne 'PASS' -and $res.Status -ne 'INFO') { [void]$lines.Add(('{0,-5} {1}  {2}' -f $res.Status, $res.Step, $res.Detail)) }
}
foreach ($q in ($script:QmlErrors | Select-Object -First 30)) { [void]$lines.Add("QML   $q") }
[void]$lines.Add("screenshots and the log: $Out")
[System.IO.File]::WriteAllLines($SummaryPath, [string[]]$lines)
$all = New-Object System.Collections.ArrayList
foreach ($res in $script:Results) { [void]$all.Add(('{0,-5} {1}  {2}' -f $res.Status, $res.Step, $res.Detail)) }
[System.IO.File]::WriteAllLines((Join-Path $Out 'steps.txt'), [string[]]$all)

Write-Host ''
$lines | ForEach-Object { Write-Host $_ }
if ($fails.Count -gt 0 -or $script:QmlErrors.Count -gt 0) { exit 1 }
exit 0

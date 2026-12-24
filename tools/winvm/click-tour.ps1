# SPDX-License-Identifier: MPL-2.0
<#
Click tour: every button, switch, field and menu entry of the built shell,
clicked once with the real mouse, a picture after each. TEST VM ONLY.

  powershell -NoProfile -ExecutionPolicy Bypass -File tools\winvm\click-tour.ps1 [-Inventory] [-Only <regex>] [-Out <folder>]

After tools\build-windows.cmd. As tools/smoke-windows.ps1 and touch-tour.ps1:
the shell runs from the build folder through its guard, with a state and
settings folder, an instance key and a control pipe of its own, and a layout
that never replaces Windows' taskbar, so the user's shell is not touched.

A scene is a window, a page, a popover or a menu, with the way to open it.
What can be clicked in it comes from UI Automation (what a screen reader
gets too). -Inventory lists it, with a picture of each scene, and clicks
nothing. Without it each thing is brought into view, checked to be on top
(a click lands on it and not on what covers it), clicked, and the change
said: pixels, its own state, windows opened and gone, what the log says.
"nothing" is a suspect: a dead button, or one that has nothing to do here.
A switch is clicked again and has to come back. Menus are followed one step
further: each of their entries is a click of its own.

What would reach past the shell is not clicked and is listed as skipped:
see $Skip. The layout is put back after every click that changed it.

Writes <out>\inventory.tsv, clicks.tsv, log.txt and the pictures.
Windows PowerShell 5.1 syntax (tools/check-sources.py checks it).
#>
param(
    [switch]$Inventory,
    [string]$Only = '.',
    [string]$Out = (Join-Path $env:LOCALAPPDATA 'ushellnt-build\click-tour'),
    [int]$PerList = 2,
    [int]$SettleMs = 450
)
$ErrorActionPreference = 'Continue'
$Build = Join-Path $env:LOCALAPPDATA 'ushellnt-build'
$Source = Join-Path $env:LOCALAPPDATA 'ushellnt-build-src'
$QtDir = 'C:\Qt\6.8.3\msvc2022_64'
$Bin = Join-Path $Build 'bin'
$Run = Join-Path $env:TEMP ('ushellnt-click-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
$QmlProblem = 'TypeError|ReferenceError|Binding loop|QML.*Error|failed to load|is not a function|Cannot '

# Not clicked, by its id or its name: what ends or leaves the session,
# installs, removes or buys, asks Windows for a permission, reports, or acts
# on programs and files that are not the tour's.
$Skip = @(
    '(^|[ :.])(shut ?down|sign ?out|log ?off|hibernate|sleep|lock)\b(?! the)',
    'installButton', 'installFonts', 'storeBuy', 'storeRate', 'askAccess', 'askWindows',
    'runAsAdmin', 'turnOn$', 'emptyBin', 'Empty (the )?(Recycle )?Bin', '^End$', '^Kill', 'End task',
    'WindowsTerminal', # the tour runs in it
    'closeAll', 'restartShell', 'quitShell', 'clearNotifications', 'clearNotices', 'autostartOn', 'giveKey', 'Report a problem', '\.report$'
)

New-Item -ItemType Directory -Force -Path $Out, $Run, (Join-Path $Run 'state'), (Join-Path $Run 'config') | Out-Null
Get-ChildItem $Out -File -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue

Add-Type -AssemblyName System.Drawing, UIAutomationClient, UIAutomationTypes, WindowsBase
Add-Type -ReferencedAssemblies System.Drawing, UIAutomationClient, UIAutomationTypes, WindowsBase -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Automation;

public class El {
    public long Wnd; public string Id, Name, Type, State, Pats;
    public int X, Y, W, H; public bool Off, Enabled;
}
public class Win { public long H; public uint Pid; public string Title, Class; public int X, Y, W, Ht; }
public static class Tour {
    [StructLayout(LayoutKind.Sequential)] struct RECT { public int L, T, R, B; }
    delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint f, uint dx, uint dy, uint d, UIntPtr e);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte sc, uint f, UIntPtr e);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc p, IntPtr l);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern int GetSystemMetrics(int i);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h, int a, out int v, int s);

    public static int SW() { return GetSystemMetrics(0); }
    public static int SH() { return GetSystemMetrics(1); }
    public static void Move(int x, int y) { SetCursorPos(x, y); mouse_event(1, 1, 0, 0, UIntPtr.Zero); mouse_event(1, unchecked((uint)-1), 0, 0, UIntPtr.Zero); }
    public static void Click(int x, int y, bool right) {
        Move(x, y); System.Threading.Thread.Sleep(30);
        mouse_event(right ? 8u : 2u, 0, 0, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(30);
        mouse_event(right ? 16u : 4u, 0, 0, 0, UIntPtr.Zero);
    }
    public static void Wheel(int x, int y, int clicks) {
        Move(x, y); System.Threading.Thread.Sleep(20);
        for (int i = 0; i < Math.Abs(clicks); i++) {
            mouse_event(0x800, 0, 0, unchecked((uint)(clicks < 0 ? -120 : 120)), UIntPtr.Zero);
            System.Threading.Thread.Sleep(15);
        }
    }
    public static void Key(byte vk) { keybd_event(vk, 0, 0, UIntPtr.Zero); keybd_event(vk, 0, 2, UIntPtr.Zero); }
    public static void Close(long h) { PostMessage(new IntPtr(h), 0x10, IntPtr.Zero, IntPtr.Zero); }

    // Shown top-level windows, front to back, without cloaked ones.
    public static Win[] Windows() {
        List<Win> l = new List<Win>();
        EnumWindows(delegate (IntPtr h, IntPtr x) {
            int c = 0;
            if (!IsWindowVisible(h) || (DwmGetWindowAttribute(h, 14, out c, 4) == 0 && c != 0)) return true;
            RECT r; GetWindowRect(h, out r);
            if (r.R - r.L < 2 || r.B - r.T < 2) return true;
            Win w = new Win(); w.H = h.ToInt64(); GetWindowThreadProcessId(h, out w.Pid);
            StringBuilder s = new StringBuilder(200); GetWindowText(h, s, 200); w.Title = s.ToString();
            s = new StringBuilder(100); GetClassName(h, s, 100); w.Class = s.ToString();
            w.X = r.L; w.Y = r.T; w.W = r.R - r.L; w.Ht = r.B - r.T; l.Add(w); return true;
        }, IntPtr.Zero);
        return l.ToArray();
    }

    static object Get(AutomationElement e, AutomationProperty p) {
        object v = e.GetCachedPropertyValue(p, true);
        return v == AutomationElement.NotSupported ? null : v;
    }
    static CacheRequest Request() {
        CacheRequest q = new CacheRequest();
        q.AutomationElementMode = AutomationElementMode.None;
        foreach (AutomationProperty p in new AutomationProperty[] {
            AutomationElement.AutomationIdProperty, AutomationElement.NameProperty, AutomationElement.ControlTypeProperty,
            AutomationElement.BoundingRectangleProperty, AutomationElement.IsOffscreenProperty, AutomationElement.IsEnabledProperty,
            AutomationElement.IsInvokePatternAvailableProperty, AutomationElement.IsTogglePatternAvailableProperty,
            AutomationElement.IsSelectionItemPatternAvailableProperty, AutomationElement.IsExpandCollapsePatternAvailableProperty,
            AutomationElement.IsRangeValuePatternAvailableProperty, AutomationElement.IsValuePatternAvailableProperty,
            TogglePattern.ToggleStateProperty, SelectionItemPattern.IsSelectedProperty, RangeValuePattern.ValueProperty,
            ValuePattern.ValueProperty, ExpandCollapsePattern.ExpandCollapseStateProperty }) q.Add(p);
        return q;
    }
    static El Make(AutomationElement e, long wnd) {
        El x = new El(); x.Wnd = wnd;
        x.Id = (Get(e, AutomationElement.AutomationIdProperty) as string) ?? "";
        x.Name = (Get(e, AutomationElement.NameProperty) as string) ?? "";
        ControlType t = Get(e, AutomationElement.ControlTypeProperty) as ControlType;
        x.Type = t == null ? "" : t.ProgrammaticName.Replace("ControlType.", "");
        object r = Get(e, AutomationElement.BoundingRectangleProperty);
        if (r is System.Windows.Rect && !((System.Windows.Rect)r).IsEmpty) {
            System.Windows.Rect b = (System.Windows.Rect)r;
            x.X = (int)b.X; x.Y = (int)b.Y; x.W = (int)b.Width; x.H = (int)b.Height;
        }
        x.Off = Equals(Get(e, AutomationElement.IsOffscreenProperty), true);
        x.Enabled = Equals(Get(e, AutomationElement.IsEnabledProperty), true);
        string p = "", s = "";
        if (Equals(Get(e, AutomationElement.IsInvokePatternAvailableProperty), true)) p += "I";
        if (Equals(Get(e, AutomationElement.IsTogglePatternAvailableProperty), true)) { p += "T"; s += "t:" + Get(e, TogglePattern.ToggleStateProperty) + " "; }
        if (Equals(Get(e, AutomationElement.IsSelectionItemPatternAvailableProperty), true)) { p += "S"; s += "s:" + Get(e, SelectionItemPattern.IsSelectedProperty) + " "; }
        if (Equals(Get(e, AutomationElement.IsExpandCollapsePatternAvailableProperty), true)) { p += "E"; s += "e:" + Get(e, ExpandCollapsePattern.ExpandCollapseStateProperty) + " "; }
        if (Equals(Get(e, AutomationElement.IsRangeValuePatternAvailableProperty), true)) { p += "R"; s += "r:" + Get(e, RangeValuePattern.ValueProperty) + " "; }
        else if (Equals(Get(e, AutomationElement.IsValuePatternAvailableProperty), true)) { p += "V"; s += "v:" + Get(e, ValuePattern.ValueProperty) + " "; }
        x.Pats = p; x.State = s.Trim();
        return x;
    }
    // Everything UI Automation has in these windows.
    public static El[] Elements(long[] wnds) {
        List<El> l = new List<El>();
        CacheRequest q = Request();
        foreach (long h in wnds) {
            try {
                AutomationElement top = AutomationElement.FromHandle(new IntPtr(h));
                AutomationElementCollection c;
                using (q.Activate()) c = top.FindAll(TreeScope.Descendants, Condition.TrueCondition);
                foreach (AutomationElement e in c) l.Add(Make(e, h));
            } catch (Exception) { }
        }
        return l.ToArray();
    }
    // What is on top at a point, and what it lies in: "id|name" outwards.
    public static string[] At(int x, int y) {
        List<string> l = new List<string>();
        try {
            AutomationElement e = AutomationElement.FromPoint(new System.Windows.Point(x, y));
            for (int i = 0; e != null && i < 14; i++) {
                l.Add(e.Current.AutomationId + "|" + e.Current.Name);
                e = TreeWalker.RawViewWalker.GetParent(e);
            }
        } catch (Exception) { }
        return l.ToArray();
    }

    public static Bitmap Grab() {
        Bitmap b = new Bitmap(SW(), SH(), PixelFormat.Format32bppRgb);
        using (Graphics g = Graphics.FromImage(b)) g.CopyFromScreen(0, 0, 0, 0, b.Size);
        return b;
    }
    // count, left, top, right, bottom of what differs
    public static int[] Diff(Bitmap a, Bitmap b) {
        Rectangle all = new Rectangle(0, 0, a.Width, a.Height);
        BitmapData p = a.LockBits(all, ImageLockMode.ReadOnly, PixelFormat.Format32bppRgb);
        BitmapData q = b.LockBits(all, ImageLockMode.ReadOnly, PixelFormat.Format32bppRgb);
        int n = p.Stride * a.Height; byte[] x = new byte[n], y = new byte[n];
        Marshal.Copy(p.Scan0, x, 0, n); Marshal.Copy(q.Scan0, y, 0, n);
        a.UnlockBits(p); b.UnlockBits(q);
        int c = 0, l = a.Width, t = a.Height, r = 0, d = 0;
        for (int i = 0; i < n; i += 4) {
            if (Math.Abs(x[i] - y[i]) > 12 || Math.Abs(x[i + 1] - y[i + 1]) > 12 || Math.Abs(x[i + 2] - y[i + 2]) > 12) {
                int px = (i % p.Stride) / 4, py = i / p.Stride; c++;
                if (px < l) l = px; if (px > r) r = px; if (py < t) t = py; if (py > d) d = py;
            }
        }
        return new int[] { c, l, t, r, d };
    }
    // A slider back to where it was.
    public static bool SetRange(long wnd, string id, double v) {
        try {
            AutomationElement e = AutomationElement.FromHandle(new IntPtr(wnd)).FindFirst(TreeScope.Descendants,
                new PropertyCondition(AutomationElement.AutomationIdProperty, id));
            ((RangeValuePattern)e.GetCurrentPattern(RangeValuePattern.Pattern)).SetValue(v); return true;
        } catch (Exception) { return false; }
    }
    public static void Save(Bitmap b, string path, int x, int y, int w, int h) {
        if (w > 0) using (Graphics g = Graphics.FromImage(b)) using (Pen n = new Pen(Color.Red, 2)) g.DrawRectangle(n, x - 2, y - 2, w + 4, h + 4);
        b.Save(path, ImageFormat.Jpeg);
    }
}
'@
[void][Tour]::SetProcessDPIAware()

$script:HostPid = 0; $script:GuardPid = 0; $script:LogOffset = 0; $script:Shot = 0
$Tab = [string][char]9
$InvFile = Join-Path $Out 'inventory.tsv'; $ClickFile = Join-Path $Out 'clicks.tsv'; $LogFile = Join-Path $Out 'log.txt'
function Say([string]$Text) { Add-Content -Path $LogFile -Value ((Get-Date -Format 'HH:mm:ss') + ' ' + $Text) -Encoding UTF8 }
function Row([string]$File, [object[]]$Cells) {
    Add-Content -Path $File -Value (($Cells | ForEach-Object { ([string]$_) -replace '[\r\n\t]+', ' ' }) -join $Tab) -Encoding UTF8
}
function Quote-Arg([string]$Text) { if ($Text -match '[\s"]') { return '"' + ($Text -replace '"', '\"') + '"' } return $Text }
# The shell's own control pipe (core/host/control.cpp), not ushellnt.com: a
# hidden script that starts one small unsigned program again and again is
# what Defender's guessing takes for malware, and the build loses the file.
function Json([string]$Text) { return '"' + ($Text -replace '\\', '\\' -replace '"', '\"') + '"' }
function Send-Pipe([string]$Pipe, [string[]]$Words, [int]$ConnectMs = 1500) {
    $c = New-Object System.IO.Pipes.NamedPipeClientStream -ArgumentList '.', $Pipe, ([System.IO.Pipes.PipeDirection]::InOut)
    try {
        $c.Connect($ConnectMs)
        $b = [System.Text.Encoding]::UTF8.GetBytes('{"args":[' + (($Words | ForEach-Object { Json $_ }) -join ',') + "]}`n")
        $c.Write($b, 0, $b.Length); $c.Flush()
        $a = (New-Object System.IO.StreamReader -ArgumentList $c).ReadLine() | ConvertFrom-Json
        return [pscustomobject]@{ Code = $(if ($a.ok) { 0 } else { 1 }); Out = [string]$a.output }
    } catch { return [pscustomobject]@{ Code = 2; Out = "$_" } } finally { $c.Dispose() }
}
function Msg { return Send-Pipe $env:USHELLNT_CONTROL ([string[]]$args) }
function Read-NewLog {
    $path = Join-Path $env:USHELLNT_STATE_DIR 'guard.log'
    try {
        $fs = [System.IO.File]::Open($path, 'Open', 'Read', 'ReadWrite, Delete')
        try {
            if ($fs.Length -lt $script:LogOffset) { $script:LogOffset = 0 }
            [void]$fs.Seek($script:LogOffset, 'Begin')
            $text = (New-Object System.IO.StreamReader -ArgumentList $fs).ReadToEnd(); $script:LogOffset = $fs.Length
        } finally { $fs.Dispose() }
    } catch { return @() }
    return @($text -split "`r?`n" | Where-Object { $_ })
}

# --- the shell ------------------------------------------------------------------
$env:PATH = (Join-Path $QtDir 'bin') + ';' + $env:PATH
$env:USHELLNT_STATE_DIR = Join-Path $Run 'state'
$env:USHELLNT_CONFIG_DIR = Join-Path $Run 'config'
$env:USHELLNT_INSTANCE = "click-$PID"
$env:USHELLNT_CONTROL = "ushellnt-click-$PID"
$env:QT_FORCE_STDERR_LOGGING = '1'
Remove-Item Env:USHELLNT_HERMETIC -ErrorAction SilentlyContinue
$Layout = Join-Path $Run 'layout.json'
$LayoutDefault = Get-Content (Join-Path $Source 'core\host\default-layout.json') -Raw
$LayoutDefault = $LayoutDefault -replace '"offerOtherScreens": true,', '"replaceTaskbar": false,'
$w = { param($n) '{ "id": "' + $n + '", "plugin": "ushellnt.widget.' + $n + '" }' }
$LayoutMore = '{ "theme": "ushellnt.theme.liquid", "replaceTaskbar": false, "surfaces": [ { "plugin": "ushellnt.menubar", "edge": "top", "screens": "primary", "mode": "reserve", "slots": { "start": [' +
    ((@('weather', 'aiusage', 'meeting', 'timeuse', 'workspaces') | ForEach-Object { & $w $_ }) -join ',') + '], "center": [' + (& $w 'clock') + '], "end": [' +
    ((@('sysmon', 'disks', 'machine', 'keyboard', 'security') | ForEach-Object { & $w $_ }) -join ',') +
    '] } }, { "plugin": "ushellnt.dock", "edge": "bottom", "screens": "primary", "mode": "reserve", "slots": { "center": [' +
    ((@('nowplaying', 'netdrives', 'printer', 'vpn', 'brightness', 'script') | ForEach-Object { & $w $_ }) -join ',') + '] } } ] }'
$script:Wanted = $LayoutDefault
function Put-Layout([string]$Text) { [System.IO.File]::WriteAllText($Layout, $Text) }
function Layout-Digest { try { return (Get-FileHash $Layout -Algorithm MD5).Hash } catch { return '' } }
function Wait-Ping {
    for ($i = 0; $i -lt 120; $i++) { if ((Msg 'ping').Code -eq 0) { return $true }; Start-Sleep -Milliseconds 400 }
    return $false
}
function Find-Host {
    for ($i = 0; $i -lt 100; $i++) {
        $c = @(Get-CimInstance Win32_Process -Filter "Name='ushellnt.exe' AND ParentProcessId=$($script:GuardPid)" -ErrorAction SilentlyContinue)
        if ($c.Count -gt 0) { return [int]$c[0].ProcessId }
        Start-Sleep -Milliseconds 300
    }
    return 0
}
function Start-Shell([string]$Text) {
    $script:Wanted = $Text; Put-Layout $Text
    $a = '--plugins ' + (Quote-Arg (Join-Path $Source 'plugins')) + ' --plugins ' + (Quote-Arg (Join-Path $Source 'themes')) + ' --layout ' + (Quote-Arg $Layout)
    $script:GuardPid = (Start-Process -FilePath (Join-Path $Bin 'ushellnt-guard.exe') -ArgumentList $a -PassThru).Id
    $script:HostPid = Find-Host
    if ($script:HostPid -eq 0 -or -not (Wait-Ping)) { Say 'FAIL the shell does not answer'; return $false }
    Start-Sleep -Seconds 3
    [void](Msg 'language' 'en'); [void](Msg 'panel' 'ushellnt.panel.welcome' 'close'); Start-Sleep -Milliseconds 700
    $script:Digest = Layout-Digest; $script:Wanted = Get-Content $Layout -Raw
    Say "shell pid $($script:HostPid), $(@(Shell-Windows | Where-Object { Test-Bar $_ }).Count) bars"
    return $true
}
function Stop-Shell {
    [void](Msg 'quit')
    for ($i = 0; $i -lt 40; $i++) {
        if (-not (Get-Process -Id $script:HostPid, $script:GuardPid -ErrorAction SilentlyContinue)) { return }
        Start-Sleep -Milliseconds 400
    }
    foreach ($p in @($script:GuardPid, $script:HostPid)) { Stop-Process -Id $p -Force -ErrorAction SilentlyContinue }
}

# --- scenes ----------------------------------------------------------------------
$script:Base = @([Tour]::Windows() | ForEach-Object { $_.H })
function Shell-Windows { return @([Tour]::Windows() | Where-Object { $_.Pid -eq $script:HostPid }) }
# A bar by its title: a look tried on makes the bars anew, with other handles.
function Test-Bar($w) { return $w.Title -match 'ushellnt\.\S+ on ' }
function Park { [Tour]::Move([int]([Tour]::SW() / 2), [int]([Tour]::SH() * 0.42)) }
# Back to the bars alone: foreign windows the click opened are closed, then
# the shell's own popovers and panels, then the layout as it was.
function Reset-All {
    foreach ($n in @([Tour]::Windows() | Where-Object { $_.Pid -ne $script:HostPid -and $script:Base -notcontains $_.H })) { [Tour]::Close($n.H) }
    for ($i = 0; $i -lt 4; $i++) {
        if (@(Shell-Windows | Where-Object { -not (Test-Bar $_) }).Count -eq 0) { break }
        [Tour]::Key(0x1B); Start-Sleep -Milliseconds 220
    }
    if ((Layout-Digest) -ne $script:Digest) {
        [void](Msg 'edit' 'off'); Put-Layout $script:Wanted; Start-Sleep -Milliseconds 1300; $script:Digest = Layout-Digest
    }
    [void](Msg 'edit' 'off')
    Park
}
$Panels = @('presets', 'plugins', 'fonts', 'keys', 'tasks', 'getapps', 'kiosk')
function Close-Panels {
    foreach ($p in $script:OpenPanels) { [void](Msg 'panel' "ushellnt.panel.$p" 'close') }
    $script:OpenPanels = @()
}
$script:OpenPanels = @()
function Find-Tile([string]$Id) {
    return @([Tour]::Elements([long[]]@(Shell-Windows | ForEach-Object { $_.H })) | Where-Object { ($_.Id -split '\.')[-1] -eq $Id -and $_.W -gt 1 -and -not $_.Off })[0]
}
function Click-Id([string]$Id, [bool]$Right) {
    $t = Find-Tile $Id
    if ($null -eq $t) { Say "no $Id"; return $false }
    [Tour]::Click([int]($t.X + $t.W / 2), [int]($t.Y + $t.H / 2), $Right); return $true
}
$Scenes = New-Object System.Collections.ArrayList
function Scene([string]$Set, [string]$Name, [scriptblock]$Open, [string]$Where = 'new') { [void]$Scenes.Add(@{ Set = $Set; Name = $Name; Open = $Open; Where = $Where; Path = @() }) }

Scene 'default' 'bars' { } 'bars'
foreach ($p in @('home', 'look', 'bars', 'dock', 'start', 'widgets', 'keys', 'windows', 'plugins', 'about')) {
    Scene 'default' "settings-$p" ([scriptblock]::Create("[void](Msg 'settings' '$p'); `$script:OpenPanels += 'settings'"))
}
foreach ($p in $Panels) { Scene 'default' "panel-$p" ([scriptblock]::Create("[void](Msg 'panel' 'ushellnt.panel.$p' 'open'); `$script:OpenPanels += '$p'")) }
foreach ($p in @('look', 'start', 'missing', 'keys', 'about')) { Scene 'default' "welcome-$p" ([scriptblock]::Create("[void](Msg 'welcome' '$p'); `$script:OpenPanels += 'welcome'")) }
Scene 'default' 'palette' { [void](Msg 'palette' 'open') }
Scene 'default' 'control' { [void](Msg 'control' 'open') }
foreach ($t in @('activeapp', 'clock', 'tray', 'network', 'volume')) { Scene 'default' "popover-$t" ([scriptblock]::Create("[void](Click-Id 'tile:$t' `$false)")) }
foreach ($t in @('activeapp', 'clock', 'tray', 'network', 'volume', 'control', 'stacks')) { Scene 'default' "menu-$t" ([scriptblock]::Create("[void](Click-Id 'tile:$t' `$true)")) }
Scene 'default' 'menu-bar' { [Tour]::Click([int]([Tour]::SW() * 0.3), 14, $true) }
Scene 'default' 'edit' { [void](Msg 'edit' 'on') } 'all'
foreach ($t in @('weather', 'aiusage', 'meeting', 'timeuse', 'workspaces', 'sysmon', 'disks', 'machine', 'keyboard', 'security', 'nowplaying', 'netdrives', 'printer', 'vpn', 'brightness', 'script')) {
    Scene 'more' "popover-$t" ([scriptblock]::Create("[void](Click-Id 'tile:$t' `$false)"))
    Scene 'more' "menu-$t" ([scriptblock]::Create("[void](Click-Id 'tile:$t' `$true)"))
}

$Kinds = @('Button', 'CheckBox', 'RadioButton', 'Slider', 'ComboBox', 'Edit', 'MenuItem', 'TabItem', 'ListItem', 'Hyperlink', 'Spinner', 'SplitButton')
# Qt gives every item with a press action the Invoke pattern, and focus
# scopes a Value: containers, texts and scroll bars are not things to click,
# a widget's tile is.
function Test-Clickable($e) {
    if ($e.W -lt 2 -or $e.H -lt 2) { return $false }
    if ($Kinds -contains $e.Type) { return $true }
    if ($e.Type -eq 'Group') { return ($e.Id -split '\.')[-1] -like 'tile:*' }
    return @('Header', 'HeaderItem', 'DataItem', 'Image') -contains $e.Type -and $e.Pats -match '[ITSE]'
}
# Not Windows' own dialogs and title bar menus: "New folder" and "Delete" are
# in there, and they are not the shell's.
function Scene-Windows($s) {
    $all = @(Shell-Windows | Where-Object { $_.Class -notmatch '^#' })
    if ($s.Where -eq 'bars') { $all = @($all | Where-Object { Test-Bar $_ }) }
    elseif ($s.Where -ne 'all') { $all = @($all | Where-Object { -not (Test-Bar $_) }) }
    return @($all | ForEach-Object { $_.H })
}
# Tail of the id: Qt puts the whole path of objectNames and classes in it.
function Short([string]$Id) { $p = $Id -split '\.'; return (@($p | Select-Object -Last 2) -join '.') }
function Scene-Elements($s) {
    $w = @(Scene-Windows $s); if ($w.Count -eq 0) { return @() }
    $n = @{}
    foreach ($e in [Tour]::Elements([long[]]$w)) {
        if (-not (Test-Clickable $e)) { continue }
        $k = "$($e.Type)|$($e.Id)"; $n[$k] = 1 + [int]$n[$k]
        Add-Member -InputObject $e -NotePropertyName Key -NotePropertyValue "$k#$($n[$k])" -Force
        Add-Member -InputObject $e -NotePropertyName Nth -NotePropertyValue $n[$k] -Force
        $e
    }
}
function Open-Scene($s) {
    if ($s.Parent) {
        Open-Scene $s.Parent
        $f = Reach $s.Parent $s.By
        if ($null -ne $f) { [Tour]::Click([int]($f.X + $f.W / 2), [int]($f.Y + $f.H / 2), $false) }
        Start-Sleep -Milliseconds 600; return
    }
    & $s.Open
    for ($i = 0; $i -lt 30; $i++) { if (@(Scene-Windows $s).Count -gt 0) { break }; Start-Sleep -Milliseconds 100 }
    Start-Sleep -Milliseconds 600
}
function Close-Scene { Close-Panels; [void](Msg 'palette' 'close'); Reset-All }
function Picture([string]$What, $Bitmap, [int[]]$Box = @(0, 0, 0, 0)) {
    $script:Shot++; $f = ('{0:D4}-{1}.jpg' -f $script:Shot, ($What -replace '[^A-Za-z0-9-]+', '_'))
    if ($f.Length -gt 90) { $f = $f.Substring(0, 86) + '.jpg' }
    [Tour]::Save($Bitmap, (Join-Path $Out $f), $Box[0], $Box[1], $Box[2], $Box[3]); return $f
}

function Invoke-Inventory($s) {
    Open-Scene $s
    $b = [Tour]::Grab(); $f = Picture $s.Name $b; $b.Dispose()
    $els = @(Scene-Elements $s)
    foreach ($e in $els) { Row $InvFile @($s.Name, $e.Type, (Short $e.Id), $e.Name, "$($e.X),$($e.Y) $($e.W)x$($e.H)", $e.State, $e.Pats, $(if ($e.Enabled) { '' } else { 'disabled' }), $(if ($e.Off) { 'off' } else { '' }), $f) }
    $log = @(Read-NewLog | Where-Object { $_ -match $QmlProblem })
    Say "$($s.Name): $($els.Count) to click, $(@(Scene-Windows $s).Count) windows$(if ($log.Count) { '; LOG ' + $log[0] })"
    Close-Scene
}

# --- clicking --------------------------------------------------------------------
$script:Done = @{}
function Row-Click($s, $e, [string]$Verdict, [string]$After, [string]$Change, [string]$Windows, [string]$Log, [string]$Pic) {
    Row $ClickFile @($s.Name, (@($s.Path) -join ' > '), $e.Type, (Short $e.Id), $e.Name, "$($e.X),$($e.Y) $($e.W)x$($e.H)", $Verdict, $e.State, $After, $Change, $Windows, $Log, $Pic)
}
function Find-Again($s, $e) {
    $all = @(Scene-Elements $s)
    $m = @($all | Where-Object { $_.Key -eq $e.Key -and $_.Name -eq $e.Name })
    if ($m.Count -eq 0) { $m = @($all | Where-Object { $_.Id -eq $e.Id -and $_.Type -eq $e.Type -and $_.Name -eq $e.Name }) }
    if ($m.Count -eq 0) { $m = @($all | Where-Object { $_.Key -eq $e.Key }) }
    if ($m.Count -eq 0) { return $null }
    return $m[0]
}
# Is the thing itself (or something in it) what a click at its middle hits?
function Test-OnTop($e, [int]$X, [int]$Y) {
    $at = @([Tour]::At($X, $Y))
    foreach ($a in $at) { if ($a -eq "$($e.Id)|$($e.Name)") { return '' } }
    foreach ($a in $at) { if ($a.StartsWith($e.Id + '.')) { return '' } }
    if ($at.Count -eq 0 -or ($at[0] -like 'TitleBar|*' -and $e.Name -match '^(Minimize|Maximize|Close)$')) { return '' }
    # A tile with nothing to show is told as big as its whole slot (Qt's
    # fallback for an item without a size): the click goes through it.
    if ($at[0] -match '\.tile:[a-z]+\|' -and $e.Id -match 'tile:') { return '' }
    return $at[0]
}
# Brought into view by the wheel over it: the shown element, or $null with why.
function Reach($s, $e) {
    $script:Why = ''; $last = $null
    for ($i = 0; $i -lt 26; $i++) {
        $f = Find-Again $s $e
        if ($null -eq $f) { $script:Why = 'gone'; return $null }
        $w = @([Tour]::Windows() | Where-Object { $_.H -eq $f.Wnd })[0]
        if ($null -eq $w) { $script:Why = 'its window went'; return $null }
        $x = [int]($f.X + $f.W / 2); $y = [int]($f.Y + $f.H / 2)
        $in = $x -gt $w.X -and $x -lt $w.X + $w.W -and $y -gt $w.Y -and $y -lt $w.Y + $w.Ht -and $y -lt [Tour]::SH()
        $cover = 'outside its window'
        if ($in) { $cover = Test-OnTop $f $x $y; if ($cover -eq '') { return $f } }
        # The wheel on a bar turns the volume or the desktops: nothing to scroll there.
        if ($s.Where -ne 'new' -or $f.Id -match 'Surface') { $script:Why = "under $cover"; return $null }
        if ($null -ne $last -and $last -eq $f.Y -and $i -gt 2) { $script:Why = "under $cover"; return $null }
        $last = $f.Y
        $wx = [Math]::Min([Math]::Max($x, $w.X + 30), $w.X + $w.W - 30); $mid = [int]($w.Y + $w.Ht * 0.55)
        $dir = -1; if ($y -lt $mid) { $dir = 1 }
        [Tour]::Wheel($wx, $mid, $dir); Start-Sleep -Milliseconds 260
    }
    $script:Why = "under $cover"; return $null
}
function Test-Host {
    if (Get-Process -Id $script:HostPid -ErrorAction SilentlyContinue) { return $true }
    Say 'THE SHELL IS GONE'
    $script:HostPid = Find-Host; [void](Wait-Ping); Start-Sleep -Seconds 2
    return $false
}
function Put-Back($e) {
    $k = "$($e.Id) $($e.Name)"
    if ($k -match 'mode|dnd|disturb|cinema|game|film|present') { [void](Msg 'mode' 'off') }
    if ($k -match 'try:|use:|preset') { [void](Msg 'preset' 'back') }
    if ($k -match 'useUi|useMono') { [void](Msg 'font' 'ui' 'theme'); [void](Msg 'font' 'mono' 'theme') }
    if ($k -match 'anguage') { [void](Msg 'language' 'en') }
}
function Click-One($s, $e) {
    $f = Reach $s $e
    if ($null -eq $f) {
        Close-Scene; Open-Scene $s; $f = Reach $s $e # something late lay over it
        if ($null -eq $f) { $b = [Tour]::Grab(); Row-Click $s $e "UNREACHABLE $($script:Why)" '' '' '' '' (Picture "$($s.Name)-$($e.Name)" $b); $b.Dispose(); return @() }
    }
    $x = [int]($f.X + $f.W / 2); $y = [int]($f.Y + $f.H / 2)
    if ($f.Type -eq 'Slider') { $x = [int]($f.X + $f.W * 0.6) }
    if ($f.Type -eq 'Spinner') { $x = $f.X + $f.W - 16 } # its "up"
    [Tour]::Move($x, $y); Start-Sleep -Milliseconds 350
    [void](Read-NewLog)
    $els = @(Scene-Elements $s); $wins = @([Tour]::Windows()); $a = [Tour]::Grab()
    [Tour]::Click($x, $y, $false)
    if ($f.Type -eq 'Edit') { Start-Sleep -Milliseconds 120; [Tour]::Key(0x41) }
    Start-Sleep -Milliseconds $SettleMs
    if (($f.Id -split '\.')[-1] -match '^(app|task|stack|tray):' -or $f.Name -match '(\.\.\.|\u2026|\u203A)$') { Start-Sleep -Milliseconds 1500 }
    $b = [Tour]::Grab(); $d = [Tour]::Diff($a, $b); $a.Dispose()
    $alive = Test-Host
    $now = @([Tour]::Windows())
    $new = @($now | Where-Object { $h = $_.H; @($wins | Where-Object { $_.H -eq $h }).Count -eq 0 })
    $gone = @($wins | Where-Object { $h = $_.H; @($now | Where-Object { $_.H -eq $h }).Count -eq 0 })
    $g = Find-Again $s $f; $after = '(gone)'; if ($null -ne $g) { $after = $g.State }
    $els2 = @(Scene-Elements $s)
    $log = @(Read-NewLog | Where-Object { $_ -match $QmlProblem -or $_ -match 'warning|critical' } | Select-Object -First 2) -join ' // '
    $known = @{}; foreach ($o in $els) { $known["$($o.Key)|$($o.Name)"] = 1 }
    $fresh = @($els2 | Where-Object { -not $known.ContainsKey("$($_.Key)|$($_.Name)") })
    $verdict = 'ok'
    if (-not $alive) { $verdict = 'CRASH' }
    elseif ($d[0] -lt 40 -and $new.Count -eq 0 -and $gone.Count -eq 0 -and $after -eq $f.State) { $verdict = 'NOTHING' }
    $pic = Picture "$($s.Name)-$(@($s.Path) -join '-')-$($f.Name)" $b @($f.X, $f.Y, $f.W, $f.H); $b.Dispose()
    $win = (@($new | ForEach-Object { '+' + $_.Title + '/' + $_.Class }) + @($gone | ForEach-Object { '-' + $_.Title })) -join ' '
    # Back: a switch by a second click, a field by Backspace, a slider by its
    # value; anything that changed the scene by opening it again.
    $same = $new.Count -eq 0 -and $gone.Count -eq 0 -and $fresh.Count -eq 0 -and $els.Count -eq $els2.Count
    if ($f.Type -eq 'Edit') { [Tour]::Key(0x08); Start-Sleep -Milliseconds 150; if ($d[0] -ge 40 -and $after -eq $f.State -and $f.Pats -match 'V' -and $f.Enabled) { $verdict = 'ok (value not told)' } }
    elseif ($f.Type -eq 'Slider' -and $f.State -match 'r:([-0-9.]+)') { [void][Tour]::SetRange($f.Wnd, $f.Id, [double]$Matches[1]) }
    elseif ($null -ne ($r = @($els2 | Where-Object { $_.Name -eq "Back to the default: $($f.Name)" -and $_.Enabled })[0])) {
        # A setting's own way back.
        $r = Reach $s $r
        if ($null -eq $r) { $verdict = 'its "back to the default" is out of reach' }
        else {
            [Tour]::Click([int]($r.X + $r.W / 2), [int]($r.Y + $r.H / 2), $false)
            # A bar made anew for it takes a moment longer.
            for ($i = 0; $i -lt 5; $i++) {
                Start-Sleep -Milliseconds 400
                $g = Find-Again $s $f; if ($null -ne $g -and $g.State -eq $f.State) { break }
            }
            if ($null -eq $g -or $g.State -ne $f.State) { $verdict = 'STUCK (back to the default does not)' } else { $verdict = 'ok, and back to the default' }
        }
    }
    elseif ($f.Pats -match 'T' -and $f.Type -ne 'TabItem' -and $new.Count -eq 0 -and $null -ne $g -and $after -ne $f.State) {
        [Tour]::Click($x, $y, $false); Start-Sleep -Milliseconds 350
        $g = Find-Again $s $f; if ($null -eq $g -or $g.State -ne $f.State) { $verdict = 'STUCK (a second click does not put it back)' }
    }
    Row-Click $s $f $verdict $after "$($d[0]) px $($d[1]),$($d[2])-$($d[3]),$($d[4])" $win $log $pic
    $subs = @()
    if (@($s.Path).Count -lt 2 -and $s.Name -ne 'bars' -and (@($fresh | Where-Object { $_.Type -eq 'MenuItem' -and $_.Id -match 'Q' }).Count -gt 0 -or $f.Type -eq 'ComboBox') -and $f.Name -ne 'System') {
        $subs = @(@{ Set = $s.Set; Name = $s.Name; Where = $s.Where; Path = @($s.Path) + $f.Name; Parent = $s; By = $f; Known = $known; Open = $null })
    }
    Put-Back $f
    if (-not $same -or (Layout-Digest) -ne $script:Digest) { Close-Scene; Open-Scene $s }
    return $subs
}
function Invoke-Clicks($s) {
    Open-Scene $s
    $els = @(Scene-Elements $s); $family = ($s.Name -split '-')[0]; $lists = @{}; $subs = @(); $n = 0
    if ($s.Known) { $els = @($els | Where-Object { -not $s.Known.ContainsKey("$($_.Key)|$($_.Name)") }) }
    foreach ($e in $els) {
        if (Test-Path (Join-Path $Out 'stop')) { throw 'stopped' } # a file of this name ends the tour
        $what = ($e.Id -split '\.')[-1]
        $k = "$family|$(@($s.Path) -join '>')|$($e.Type)|$what|$($e.Name)|$($e.Nth)"
        if ($e.Name -match '^(System|Minimize|Maximize|Close)$' -and $e.Id -notmatch 'QQuickView|QMLTYPE') { $k = "titlebar|$($e.Name)" }
        if ($script:Done.ContainsKey($k)) { continue }
        $script:Done[$k] = 1
        $g = "$($e.Type)|$($what -replace '[0-9]+', '#')"; $lists[$g] = 1 + [int]$lists[$g]
        if (@('ListItem', 'HeaderItem', 'DataItem', 'Image') -contains $e.Type -and -not $s.Parent -and $lists[$g] -gt $PerList -and $what -notmatch '^page:') { continue }
        if ($e.Name -like 'Back to the default: *') { continue } # clicked with its setting
        if (-not $e.Enabled) { Row-Click $s $e 'disabled' '' '' '' '' ''; continue }
        if (@($Skip | Where-Object { $what -match $_ -or $e.Name -match $_ }).Count -gt 0) { Row-Click $s $e 'SKIPPED' '' '' '' '' ''; continue }
        $n++; $subs += @(Click-One $s $e)
    }
    Say "$($s.Name) $(@($s.Path) -join ' > '): $n clicked of $($els.Count)"
    Close-Scene
    foreach ($t in $subs) { if ($null -ne $t) { Invoke-Clicks $t } }
}

$sw = [System.Diagnostics.Stopwatch]::StartNew()
try {
    # An earlier tour still going (its command line has this parameter), then
    # the installed shell and what a stopped tour left: they would lie over
    # this one.
    Get-CimInstance Win32_Process -Filter "Name='powershell.exe'" | Where-Object { $_.ProcessId -ne $PID -and $_.CommandLine -match '\.ps1 -Out \S*ct-n' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force }
    foreach ($n in @([System.IO.Directory]::GetFiles('\\.\pipe\') | ForEach-Object { ($_ -split '\\')[-1] } | Where-Object { $_ -match '^ushellnt-(click|control)-' })) { [void](Send-Pipe $n @('quit')) }
    Start-Sleep -Milliseconds 2500
    # Two windows of the tour's own for the dock and the task lists.
    $own = @(1, 2 | ForEach-Object { Start-Process charmap -PassThru }); Start-Sleep -Milliseconds 900
    $script:Base = @([Tour]::Windows() | ForEach-Object { $_.H })
    foreach ($set in @('default', 'more')) {
        $todo = @($Scenes | Where-Object { $_.Set -eq $set -and $_.Name -match $Only })
        if ($todo.Count -eq 0) { continue }
        $text = $LayoutDefault; if ($set -eq 'more') { $text = $LayoutMore }
        if (-not (Start-Shell $text)) { continue }
        foreach ($s in $todo) {
            if (Test-Path (Join-Path $Out 'stop')) { break }
            try { if ($Inventory) { Invoke-Inventory $s } else { Invoke-Clicks $s } }
            catch { Say "ERROR $($s.Name): $_ $($_.InvocationInfo.ScriptLineNumber)"; Close-Scene }
        }
        Stop-Shell
    }
} finally {
    foreach ($p in $own) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
    Say ('end after ' + [int]$sw.Elapsed.TotalSeconds + ' s')
}

# SPDX-License-Identifier: MPL-2.0
<#
Screens tour: the built shell, started for real, taken through monitors
added, scaled, unplugged, plugged back, made the main one and resized - on
a virtual second monitor (the Virtual Display Driver, tools/winvm/
vdd-install.ps1): the development VM has one display, and the people who
test uShellNT have no second monitor either. TEST VM ONLY: it changes the
machine's displays (and restores them at the end).

  powershell -NoProfile -ExecutionPolicy Bypass -File tools\winvm\screens-tour.ps1 [-ScaleMode Manual|Api|Skip] [-KeepRunning]

Run it in an elevated prompt (the virtual monitor is plugged and unplugged
by turning its device off and on) after tools\build-windows.cmd and once
`vdd-install.ps1 -Driver <folder with MttVDD.inf> -Count 1`. Where things
are comes from the environment, each with a default:
  USHELLNT_BUILD     the build folder        (%LOCALAPPDATA%\ushellnt-build)
  USHELLNT_SOURCE    the sources it built    (%LOCALAPPDATA%\ushellnt-build-src)
  USHELLNT_QTDIR     Qt                      (C:\Qt\6.8.3\msvc2022_64)
  USHELLNT_VDD       vdd-install.ps1         (next to this script)
  USHELLNT_TOUR_OUT  the report and pictures (<build>\screens-tour)

As tools/touch-tour.ps1 and tools/smoke-windows.ps1: the shell runs from the
build folder through its guard, with a state and settings folder, instance
key and control pipe of its own and a layout that never replaces Windows'
taskbar, so the user's shell is not touched. The layout:
  bar 0  menu bar, top, "screens": "all"           - one on every monitor
  bar 1  dock, bottom, "screens": "primary"        - follows the main screen
  bar 2  dock, left,  "screens": 1                 - the second monitor only
  bar 3  dock, right, "screens": 1, "otherwise": "primary"
                                                   - the second monitor, the
                                                     main one while it is away
After every step the shell is left to settle (`ushellnt msg geometry` the
same for 2 s, at most 15 s) and the same command says where every bar is:
  1. one monitor (the virtual one unplugged)
  2. the virtual monitor plugged in: a menu bar and bars 2 and 3 on it
  3. it at 150 %: its bars at 1.5 device pixels per pixel, the clock's card
     opened by a click inside that monitor (ScaleMode: Api sets the scale
     with DisplayConfigSetDeviceInfo - undocumented, used by Windows' own
     Settings; Manual waits for Enter after you set it in Settings; Skip)
  4. unplugged: bar 2 gone, bar 3 on the main monitor, no bar off every
     screen, the shell not restarted by its guard
  5. plugged back: bars 2 and 3 home again
  6. the virtual monitor made the main one: the dock (bar 1) goes with it;
     the old main monitor made the main one again
  7. its resolution 2560x1440, then 1920x1080: the bars at its edges
Every step checks that no shown bar is outside every screen. The report
goes to <out>\screens-tour.txt with a picture of the desktop per step;
exit code 1 when a step failed. Whatever happens, the end puts the
displays back: the main monitor, the virtual one's scale and resolution,
and the virtual one unplugged or plugged as it was.

Windows PowerShell 5.1 syntax (tools/check-sources.py checks it).
#>
param(
    [ValidateSet('Manual', 'Api', 'Skip')]
    [string]$ScaleMode = 'Manual',
    [int]$ScalePercent = 150,
    [switch]$KeepRunning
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
$Vdd = Get-Setting 'USHELLNT_VDD' (Join-Path $PSScriptRoot 'vdd-install.ps1')
$Out = Get-Setting 'USHELLNT_TOUR_OUT' (Join-Path $Build 'screens-tour')
$Bin = Join-Path $Build 'bin'
$MsgExe = Join-Path $Bin 'ushellnt.com'
$Run = Join-Path $env:TEMP ('ushellnt-screens-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
$VddSettings = 'C:\VirtualDisplayDriver\vdd_settings.xml'

if (Test-Path $Out) { Remove-Item -Recurse -Force $Out -ErrorAction SilentlyContinue }
New-Item -ItemType Directory -Force -Path $Out, $Run, (Join-Path $Run 'state'), (Join-Path $Run 'config') | Out-Null

$script:Results = New-Object System.Collections.ArrayList
$script:GuardPid = 0
$script:HostPid = 0
$script:Shot = 0

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;

public static class ScreensNative {
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, uint data, UIntPtr extra);

    // Physical pixels on every monitor, whatever its scale.
    public static void PerMonitorAware() {
        try {
            if (SetProcessDpiAwarenessContext(new IntPtr(-4))) return; // PER_MONITOR_AWARE_V2
        } catch (EntryPointNotFoundException) { }
        SetProcessDPIAware();
    }
    public static void Click(int x, int y) {
        SetCursorPos(x, y);
        mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero); // LEFTDOWN
        mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero); // LEFTUP
    }

    // --- monitors: EnumDisplayDevices / EnumDisplaySettings / ChangeDisplaySettingsEx ---
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct DISPLAY_DEVICE {
        public int cb;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceString;
        public int StateFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceID;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceKey;
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct DEVMODE {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
        public short dmSpecVersion; public short dmDriverVersion; public short dmSize; public short dmDriverExtra;
        public int dmFields;
        public int dmPositionX; public int dmPositionY; public int dmDisplayOrientation; public int dmDisplayFixedOutput;
        public short dmColor; public short dmDuplex; public short dmYResolution; public short dmTTOption; public short dmCollate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
        public short dmLogPixels; public int dmBitsPerPel; public int dmPelsWidth; public int dmPelsHeight;
        public int dmDisplayFlags; public int dmDisplayFrequency;
        public int dmICMMethod; public int dmICMIntent; public int dmMediaType; public int dmDitherType;
        public int dmReserved1; public int dmReserved2; public int dmPanningWidth; public int dmPanningHeight;
    }
    [DllImport("user32.dll", CharSet = CharSet.Ansi)]
    public static extern bool EnumDisplayDevices(string device, uint index, ref DISPLAY_DEVICE dd, uint flags);
    [DllImport("user32.dll", CharSet = CharSet.Ansi)]
    public static extern bool EnumDisplaySettings(string device, int mode, ref DEVMODE dm);
    [DllImport("user32.dll", CharSet = CharSet.Ansi)]
    public static extern int ChangeDisplaySettingsEx(string device, ref DEVMODE dm, IntPtr hwnd, uint flags, IntPtr param);
    [DllImport("user32.dll", CharSet = CharSet.Ansi)]
    public static extern int ChangeDisplaySettingsEx(string device, IntPtr dm, IntPtr hwnd, uint flags, IntPtr param);

    public const int ENUM_CURRENT_SETTINGS = -1;
    public const int DM_POSITION = 0x20, DM_BITSPERPEL = 0x40000, DM_PELSWIDTH = 0x80000, DM_PELSHEIGHT = 0x100000,
        DM_DISPLAYFREQUENCY = 0x400000;
    public const uint CDS_UPDATEREGISTRY = 0x1, CDS_NORESET = 0x10000000, CDS_SET_PRIMARY = 0x10;

    // PowerShell hands a [string] parameter $null as "": back to null.
    static string N(string s) { return string.IsNullOrEmpty(s) ? null : s; }

    // ChangeDisplaySettingsEx's answers, named.
    public static string DispChange(int r) {
        switch (r) {
            case 0: return "DISP_CHANGE_SUCCESSFUL";
            case 1: return "DISP_CHANGE_RESTART";
            case -1: return "DISP_CHANGE_FAILED";
            case -2: return "DISP_CHANGE_BADMODE";
            case -3: return "DISP_CHANGE_NOTUPDATED";
            case -4: return "DISP_CHANGE_BADFLAGS";
            case -5: return "DISP_CHANGE_BADPARAM";
            case -6: return "DISP_CHANGE_BADDUALVIEW";
            case -100: return "no current mode (EnumDisplaySettings failed)";
            case -101: return "no listed mode of that size";
            default: return "code " + r;
        }
    }
    // The display configuration API's answers (Win32 error codes), named.
    public static string Win32(int r) {
        switch (r) {
            case 0: return "ERROR_SUCCESS";
            case 5: return "ERROR_ACCESS_DENIED";
            case 31: return "ERROR_GEN_FAILURE";
            case 50: return "ERROR_NOT_SUPPORTED";
            case 87: return "ERROR_INVALID_PARAMETER";
            case 122: return "ERROR_INSUFFICIENT_BUFFER";
            case 1610: return "ERROR_BAD_CONFIGURATION";
            default: return "error " + r;
        }
    }

    public static DISPLAY_DEVICE Device(string parent, uint index) {
        DISPLAY_DEVICE d = new DISPLAY_DEVICE();
        d.cb = Marshal.SizeOf(typeof(DISPLAY_DEVICE));
        // PowerShell hands a [string] parameter $null as "", and
        // EnumDisplayDevices("") finds nothing: no name means the adapters.
        if (string.IsNullOrEmpty(parent)) parent = null;
        if (!EnumDisplayDevices(parent, index, ref d, 0)) d.cb = 0;
        return d;
    }
    public static DEVMODE Mode(string device, int mode) {
        DEVMODE m = new DEVMODE();
        m.dmSize = (short)Marshal.SizeOf(typeof(DEVMODE)); // 156: DEVMODEA's display part
        m.dmDriverExtra = 0;
        if (!EnumDisplaySettings(N(device), mode, ref m)) m.dmSize = 0;
        return m;
    }
    // One display's position and size, stored and not yet applied (Apply()).
    public static int Stage(string device, int x, int y, int width, int height, bool primary) {
        DEVMODE m = Mode(device, ENUM_CURRENT_SETTINGS);
        if (m.dmSize == 0) return -100;
        m.dmFields = DM_POSITION;
        m.dmPositionX = x;
        m.dmPositionY = y;
        if (width > 0 && height > 0) {
            m.dmFields |= DM_PELSWIDTH | DM_PELSHEIGHT;
            m.dmPelsWidth = width;
            m.dmPelsHeight = height;
        }
        uint flags = CDS_UPDATEREGISTRY | CDS_NORESET;
        if (primary) flags |= CDS_SET_PRIMARY;
        return ChangeDisplaySettingsEx(N(device), ref m, IntPtr.Zero, flags, IntPtr.Zero);
    }
    public static int Apply() {
        return ChangeDisplaySettingsEx(null, IntPtr.Zero, IntPtr.Zero, 0, IntPtr.Zero);
    }
    // A size set at once (not staged), as one of the modes the display lists:
    // with its colour depth and the refresh rate nearest the current one. An
    // indirect display (the virtual monitor) takes only a mode it lists.
    public static int SetListedMode(string device, int width, int height) {
        DEVMODE cur = Mode(device, ENUM_CURRENT_SETTINGS);
        if (cur.dmSize == 0) return -100;
        DEVMODE best = new DEVMODE();
        bool found = false;
        for (int i = 0; i < 4000; i++) {
            DEVMODE m = Mode(device, i);
            if (m.dmSize == 0) break;
            if (m.dmPelsWidth != width || m.dmPelsHeight != height) continue;
            if (!found) { best = m; found = true; continue; }
            int wantBits = cur.dmBitsPerPel;
            bool betterBits = (m.dmBitsPerPel == wantBits) && (best.dmBitsPerPel != wantBits);
            bool sameBits = (m.dmBitsPerPel == best.dmBitsPerPel);
            bool nearer = Math.Abs(m.dmDisplayFrequency - cur.dmDisplayFrequency) < Math.Abs(best.dmDisplayFrequency - cur.dmDisplayFrequency);
            if (betterBits || (sameBits && nearer)) best = m;
        }
        if (!found) return -101;
        best.dmSize = (short)Marshal.SizeOf(typeof(DEVMODE));
        best.dmDriverExtra = 0;
        best.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;
        return ChangeDisplaySettingsEx(N(device), ref best, IntPtr.Zero, CDS_UPDATEREGISTRY, IntPtr.Zero);
    }

    // --- per-monitor scale: DisplayConfig (undocumented device info types -3 / -4) ---
    [StructLayout(LayoutKind.Sequential)] public struct LUID { public uint Low; public int High; }
    [StructLayout(LayoutKind.Sequential)] public struct RATIONAL { public uint Num; public uint Den; }
    [StructLayout(LayoutKind.Sequential)] public struct PATH_SOURCE { public LUID adapterId; public uint id; public uint modeInfoIdx; public uint statusFlags; }
    [StructLayout(LayoutKind.Sequential)] public struct PATH_TARGET {
        public LUID adapterId; public uint id; public uint modeInfoIdx; public uint outputTechnology; public uint rotation;
        public uint scaling; public RATIONAL refreshRate; public uint scanLineOrdering; public int targetAvailable; public uint statusFlags;
    }
    [StructLayout(LayoutKind.Sequential)] public struct PATH_INFO { public PATH_SOURCE source; public PATH_TARGET target; public uint flags; }
    [StructLayout(LayoutKind.Sequential)] public struct MODE_INFO {
        public uint infoType; public uint id; public LUID adapterId;
        public uint u0, u1, u2, u3, u4, u5, u6, u7, u8, u9, u10, u11; // the 48-byte union
    }
    [StructLayout(LayoutKind.Sequential)] public struct HEADER { public int type; public uint size; public LUID adapterId; public uint id; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] public struct SOURCE_NAME {
        public HEADER header;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string viewGdiDeviceName;
    }
    [StructLayout(LayoutKind.Sequential)] public struct DPI_GET { public HEADER header; public int minRel; public int curRel; public int maxRel; }
    [StructLayout(LayoutKind.Sequential)] public struct DPI_SET { public HEADER header; public int rel; }

    [DllImport("user32.dll")] static extern int GetDisplayConfigBufferSizes(uint flags, out uint paths, out uint modes);
    [DllImport("user32.dll")] static extern int QueryDisplayConfig(uint flags, ref uint paths, [Out] PATH_INFO[] p, ref uint modes, [Out] MODE_INFO[] m, IntPtr topology);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref SOURCE_NAME info);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref DPI_GET info);
    [DllImport("user32.dll")] static extern int DisplayConfigSetDeviceInfo(ref DPI_SET info);
    [DllImport("user32.dll")] static extern int SetDisplayConfig(uint paths, [In] PATH_INFO[] p, uint modes, [In] MODE_INFO[] m, uint flags);

    const uint QDC_ONLY_ACTIVE_PATHS = 0x2;
    const uint SDC_USE_SUPPLIED_DISPLAY_CONFIG = 0x20, SDC_APPLY = 0x80, SDC_SAVE_TO_DATABASE = 0x200, SDC_ALLOW_CHANGES = 0x400;
    const uint MODE_IDX_INVALID = 0xffffffff;
    const uint MODE_SOURCE = 1, MODE_TARGET = 2;

    // The active paths and their modes; the Win32 error code.
    static int Query(out PATH_INFO[] paths, out MODE_INFO[] modes) {
        paths = null; modes = null;
        for (int attempt = 0; attempt < 3; attempt++) {
            uint np, nm;
            int r = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, out np, out nm);
            if (r != 0) return r;
            paths = new PATH_INFO[np];
            modes = new MODE_INFO[nm];
            r = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, ref np, paths, ref nm, modes, IntPtr.Zero);
            if (r == 122) continue; // the displays changed in between: again
            if (r != 0) return r;
            Array.Resize(ref paths, (int)np);
            Array.Resize(ref modes, (int)nm);
            return 0;
        }
        return 122;
    }
    // The path whose source is the GDI display `gdiName` (\\.\DISPLAYn), -1 if none.
    static int PathOf(string gdiName, PATH_INFO[] paths) {
        if (string.IsNullOrEmpty(gdiName)) return -1;
        for (int i = 0; i < paths.Length; i++) {
            SOURCE_NAME n = new SOURCE_NAME();
            n.header.type = 1; // DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME
            n.header.size = (uint)Marshal.SizeOf(typeof(SOURCE_NAME));
            n.header.adapterId = paths[i].source.adapterId;
            n.header.id = paths[i].source.id;
            if (DisplayConfigGetDeviceInfo(ref n) == 0 && string.Equals(n.viewGdiDeviceName, gdiName, StringComparison.OrdinalIgnoreCase))
                return i;
        }
        return -1;
    }
    static int Commit(PATH_INFO[] paths, MODE_INFO[] modes) {
        return SetDisplayConfig((uint)paths.Length, paths, (uint)modes.Length, modes,
            SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_SAVE_TO_DATABASE | SDC_ALLOW_CHANGES);
    }
    // Makes `gdiName` the main display the way Settings does (the display
    // configuration API): every source moves so that it is at 0,0. "" when done.
    public static string CcdSetPrimary(string gdiName) {
        PATH_INFO[] paths; MODE_INFO[] modes;
        int r = Query(out paths, out modes);
        if (r != 0) return "QueryDisplayConfig: " + Win32(r);
        int p = PathOf(gdiName, paths);
        if (p < 0) return "no active path for " + gdiName;
        uint si = paths[p].source.modeInfoIdx;
        if (si == MODE_IDX_INVALID || si >= modes.Length || modes[si].infoType != MODE_SOURCE) return "no source mode for " + gdiName;
        int dx = -(int)modes[si].u3, dy = -(int)modes[si].u4; // the source mode's position: u3, u4
        if (dx == 0 && dy == 0) return "";
        for (int i = 0; i < modes.Length; i++) {
            if (modes[i].infoType != MODE_SOURCE) continue;
            modes[i].u3 = (uint)((int)modes[i].u3 + dx);
            modes[i].u4 = (uint)((int)modes[i].u4 + dy);
        }
        r = Commit(paths, modes);
        return r == 0 ? "" : "SetDisplayConfig: " + Win32(r);
    }
    // A new size for `gdiName`'s desktop the same way; the target (signal) mode
    // is left to Windows to pick for it. "" when done.
    public static string CcdSetResolution(string gdiName, int width, int height) {
        PATH_INFO[] paths; MODE_INFO[] modes;
        int r = Query(out paths, out modes);
        if (r != 0) return "QueryDisplayConfig: " + Win32(r);
        int p = PathOf(gdiName, paths);
        if (p < 0) return "no active path for " + gdiName;
        uint si = paths[p].source.modeInfoIdx;
        if (si == MODE_IDX_INVALID || si >= modes.Length || modes[si].infoType != MODE_SOURCE) return "no source mode for " + gdiName;
        modes[si].u0 = (uint)width;  // the source mode's width and height: u0, u1
        modes[si].u1 = (uint)height;
        paths[p].target.modeInfoIdx = MODE_IDX_INVALID;
        r = Commit(paths, modes);
        return r == 0 ? "" : "SetDisplayConfig: " + Win32(r);
    }

    static readonly int[] Steps = { 100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500 };

    static bool FindSource(string gdiName, out LUID adapter, out uint id) {
        adapter = new LUID(); id = 0;
        PATH_INFO[] paths; MODE_INFO[] modes;
        if (Query(out paths, out modes) != 0) return false;
        int i = PathOf(gdiName, paths);
        if (i < 0) return false;
        adapter = paths[i].source.adapterId; id = paths[i].source.id;
        return true;
    }
    // The display's scale in percent; 0 when it cannot be read.
    public static int GetScale(string gdiName) {
        LUID a; uint id;
        if (!FindSource(gdiName, out a, out id)) return 0;
        DPI_GET g = new DPI_GET();
        g.header.type = -3; g.header.size = (uint)Marshal.SizeOf(typeof(DPI_GET)); g.header.adapterId = a; g.header.id = id;
        if (DisplayConfigGetDeviceInfo(ref g) != 0) return 0;
        int at = Math.Abs(g.minRel) + g.curRel; // the recommended step is |min| steps from 100 %
        return at >= 0 && at < Steps.Length ? Steps[at] : 0;
    }
    // Sets it; the error code, -1 when the display is not found, -2 when the step is out of its range.
    public static int SetScale(string gdiName, int percent) {
        LUID a; uint id;
        if (!FindSource(gdiName, out a, out id)) return -1;
        DPI_GET g = new DPI_GET();
        g.header.type = -3; g.header.size = (uint)Marshal.SizeOf(typeof(DPI_GET)); g.header.adapterId = a; g.header.id = id;
        int r = DisplayConfigGetDeviceInfo(ref g);
        if (r != 0) return r;
        int step = Array.IndexOf(Steps, percent);
        int rel = step - Math.Abs(g.minRel);
        if (step < 0 || rel < g.minRel || rel > g.maxRel) return -2;
        DPI_SET s = new DPI_SET();
        s.header.type = -4; s.header.size = (uint)Marshal.SizeOf(typeof(DPI_SET)); s.header.adapterId = a; s.header.id = id;
        s.rel = rel;
        return DisplayConfigSetDeviceInfo(ref s);
    }
}
'@
[ScreensNative]::PerMonitorAware()

function Add-Result([string]$Step, [string]$Status, [string]$Detail) {
    [void]$script:Results.Add([pscustomobject]@{ Step = $Step; Status = $Status; Detail = $Detail })
    Write-Host ('{0,-5} {1}  {2}' -f $Status, $Step, $Detail)
}

function Save-Screen([string]$What) {
    $x = [ScreensNative]::GetSystemMetrics(76) # SM_XVIRTUALSCREEN: every monitor
    $y = [ScreensNative]::GetSystemMetrics(77)
    $w = [ScreensNative]::GetSystemMetrics(78)
    $h = [ScreensNative]::GetSystemMetrics(79)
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

# vdd-install.ps1 in this session (it ends with exit; errors are caught here).
function Invoke-Vdd([hashtable]$VddArgs) {
    try {
        & $Vdd @VddArgs | ForEach-Object { Write-Host "  vdd: $_" }
        return $true
    } catch {
        Add-Result ('vdd-install ' + (($VddArgs.Keys | ForEach-Object { '-' + $_ }) -join ' ')) 'FAIL' "$_"
        return $false
    }
}

function Get-VddDevice {
    Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'Root\MttVDD' }
}

# The displays attached to the desktop: GDI name, adapter, position and size.
function Get-Displays {
    $list = @()
    for ($i = 0; $i -lt 16; $i++) {
        $d = [ScreensNative]::Device($null, [uint32]$i)
        if ($d.cb -eq 0) { break }
        if (($d.StateFlags -band 1) -eq 0) { continue } # DISPLAY_DEVICE_ATTACHED_TO_DESKTOP
        $m = [ScreensNative]::Mode($d.DeviceName, [ScreensNative]::ENUM_CURRENT_SETTINGS)
        $mon = [ScreensNative]::Device($d.DeviceName, 0)
        $virtual = (($d.DeviceString + ' ' + $d.DeviceID + ' ' + $mon.DeviceID) -match 'Virtual Display|MttVDD|MTT1337')
        $list += [pscustomobject]@{
            Name = $d.DeviceName; Adapter = $d.DeviceString; Primary = (($d.StateFlags -band 4) -ne 0)
            Virtual = $virtual; X = $m.dmPositionX; Y = $m.dmPositionY; W = $m.dmPelsWidth; H = $m.dmPelsHeight
        }
    }
    return $list
}
function Get-VirtualDisplay { return @(Get-Displays | Where-Object { $_.Virtual })[0] }
function Get-PrimaryDisplay { return @(Get-Displays | Where-Object { $_.Primary })[0] }

# Makes $Target the main display: it goes to 0,0, the others move by as much.
# First the way Settings does it (SetDisplayConfig, which indirect displays
# such as the virtual monitor take); then the old way (ChangeDisplaySettingsEx,
# staged for every display and applied at once). '' when done, else what was
# tried and what each answered.
function Set-PrimaryDisplay([string]$Target) {
    if ([string]::IsNullOrEmpty($Target)) { return 'no display named' }
    $all = @(Get-Displays)
    $t = @($all | Where-Object { $_.Name -eq $Target })[0]
    if ($null -eq $t) { return "no such display: $Target" }
    $ccd = [ScreensNative]::CcdSetPrimary($Target)
    if ($ccd -eq '') { return '' }
    $dx = - $t.X
    $dy = - $t.Y
    # The new main one first, so the others are placed around it.
    foreach ($d in @($t) + @($all | Where-Object { $_.Name -ne $Target })) {
        $r = [ScreensNative]::Stage($d.Name, $d.X + $dx, $d.Y + $dy, 0, 0, ($d.Name -eq $Target))
        if ($r -ne 0) {
            [void][ScreensNative]::Apply() # nothing staged is left half-done
            return "display configuration API: $ccd; ChangeDisplaySettingsEx staging $($d.Name) at $($d.X + $dx),$($d.Y + $dy): $([ScreensNative]::DispChange($r))"
        }
    }
    $r = [ScreensNative]::Apply()
    if ($r -ne 0) { return "display configuration API: $ccd; ChangeDisplaySettingsEx applying: $([ScreensNative]::DispChange($r))" }
    return ''
}
# A new size for $Device: first a mode it lists, set at once (with its colour
# depth and refresh rate); then the display configuration API.
function Set-Resolution([string]$Device, [int]$Width, [int]$Height) {
    if ([string]::IsNullOrEmpty($Device)) { return 'no display named' }
    $d = @(Get-Displays | Where-Object { $_.Name -eq $Device })[0]
    if ($null -eq $d) { return "no such display: $Device" }
    $r = [ScreensNative]::SetListedMode($Device, $Width, $Height)
    if ($r -eq 0) { return '' }
    $ccd = [ScreensNative]::CcdSetResolution($Device, $Width, $Height)
    if ($ccd -eq '') { return '' }
    return "ChangeDisplaySettingsEx with a listed ${Width}x${Height} mode: $([ScreensNative]::DispChange($r)); display configuration API: $ccd"
}
# Every display in one line: name, size, place, main, virtual.
function Format-Displays {
    $all = @(Get-Displays)
    if ($all.Count -eq 0) { return 'no display found' }
    return (($all | ForEach-Object {
        "$($_.Name) $($_.W)x$($_.H) at $($_.X),$($_.Y)" + $(if ($_.Primary) { ' main' }) + $(if ($_.Virtual) { ' virtual' })
    }) -join '; ')
}
function Test-Mode([string]$Device, [int]$Width, [int]$Height) {
    for ($i = 0; $i -lt 2000; $i++) {
        $m = [ScreensNative]::Mode($Device, $i)
        if ($m.dmSize -eq 0) { return $false }
        if ($m.dmPelsWidth -eq $Width -and $m.dmPelsHeight -eq $Height) { return $true }
    }
    return $false
}

function Get-Child([int]$Parent, [string]$Image) {
    return @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$Parent" -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -eq $Image })
}
function Test-Alive {
    if ($script:HostPid -le 0) { return $false }
    return [bool](Get-Process -Id $script:HostPid -ErrorAction SilentlyContinue)
}

function Get-Geometry {
    $r = Invoke-Msg @('geometry')
    if ($r.Code -ne 0 -or $r.Out -eq '') { return $null }
    try { return ($r.Out | ConvertFrom-Json) } catch { return $null }
}
# What the screens and bars are, as one text: equal texts, nothing moved.
function Get-GeometryKey($Geo) {
    if ($null -eq $Geo) { return '' }
    $parts = @()
    foreach ($s in @($Geo.screens)) { if ($null -ne $s) { $parts += ('S' + ($s.physical -join ',') + '@' + $s.dpr) } }
    foreach ($b in @($Geo.bars)) { if ($null -ne $b) { $parts += ('B' + $b.bar + ':' + $b.visible + ':' + ($b.physical -join ',')) } }
    return ($parts -join ';')
}
# The shell left to settle: the same geometry for 2 s, at most 15 s.
function Wait-Settled([int]$StableMs = 2000, [int]$MaxMs = 15000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $last = ''
    $since = 0
    $geo = $null
    while ($sw.ElapsedMilliseconds -lt $MaxMs) {
        $geo = Get-Geometry
        $key = Get-GeometryKey $geo
        if ($key -ne '' -and $key -eq $last) {
            if ($sw.ElapsedMilliseconds - $since -ge $StableMs) { return $geo }
        } else {
            $last = $key
            $since = $sw.ElapsedMilliseconds
        }
        Start-Sleep -Milliseconds 400
    }
    Add-Result 'settle' 'WARN' "still moving after $MaxMs ms"
    return $geo
}

function Test-Inside($Inner, $Outer, [int]$Slack = 2) {
    return ($Inner[0] -ge $Outer[0] - $Slack -and $Inner[1] -ge $Outer[1] - $Slack -and
            $Inner[0] + $Inner[2] -le $Outer[0] + $Outer[2] + $Slack -and $Inner[1] + $Inner[3] -le $Outer[1] + $Outer[3] + $Slack)
}
# The screen (of msg geometry) a rectangle's middle is on; $null when none.
function Get-ScreenOf($Geo, $Rect) {
    $cx = $Rect[0] + $Rect[2] / 2
    $cy = $Rect[1] + $Rect[3] / 2
    foreach ($s in @($Geo.screens)) {
        $p = $s.physical
        if ($cx -ge $p[0] -and $cx -lt $p[0] + $p[2] -and $cy -ge $p[1] -and $cy -lt $p[1] + $p[3]) { return $s }
    }
    return $null
}
# The screen of msg geometry that is this display (same place and size).
function Get-ScreenFor($Geo, $Display) {
    if ($null -eq $Display) { return $null }
    foreach ($s in @($Geo.screens)) {
        $p = $s.physical
        if ([math]::Abs($p[0] - $Display.X) -le 2 -and [math]::Abs($p[1] - $Display.Y) -le 2 -and
            [math]::Abs($p[2] - $Display.W) -le 2 -and [math]::Abs($p[3] - $Display.H) -le 2) { return $s }
    }
    return $null
}
function Get-Bars($Geo, [int]$Index) {
    return @(@($Geo.bars) | Where-Object { $null -ne $_ -and $_.bar -eq $Index -and $_.visible })
}

# What holds after every step: the shell is there (and was not restarted by
# its guard), Windows and the shell count the same screens, no shown bar is
# outside every screen, one menu bar per screen, the dock on the main one.
function Test-Common([string]$Step, $Geo, [int]$WantScreens) {
    if (-not (Test-Alive)) {
        $now = @(Get-Child $script:GuardPid 'ushellnt.exe')
        if ($now.Count -gt 0) {
            Add-Result $Step 'FAIL' "the shell crashed; its guard started it again (pid $($now[0].ProcessId))"
            $script:HostPid = [int]$now[0].ProcessId
        } else {
            Add-Result $Step 'FAIL' 'the shell went away'
        }
        Save-Screen $Step
        return $false
    }
    if ($null -eq $Geo) { Add-Result $Step 'FAIL' 'msg geometry: no answer'; Save-Screen $Step; return $false }
    $ok = $true
    $screens = @($Geo.screens)
    if ($screens.Count -ne $WantScreens) { Add-Result $Step 'FAIL' "the shell sees $($screens.Count) screens, $WantScreens expected"; $ok = $false }
    foreach ($b in @($Geo.bars)) {
        if ($null -eq $b -or -not $b.visible) { continue }
        $inside = $false
        foreach ($s in $screens) { if (Test-Inside $b.physical $s.physical) { $inside = $true } }
        if (-not $inside) { Add-Result $Step 'FAIL' "bar $($b.bar) ($($b.plugin)) at $($b.physical -join ',') is on no screen"; $ok = $false }
    }
    $menubars = @(Get-Bars $Geo 0)
    if ($menubars.Count -ne $screens.Count) { Add-Result $Step 'FAIL' "$($menubars.Count) menu bars for $($screens.Count) screens"; $ok = $false }
    $main = @($screens | Where-Object { $_.primary })[0]
    $dock = @(Get-Bars $Geo 1)
    if ($dock.Count -ne 1) {
        Add-Result $Step 'FAIL' "$($dock.Count) main-screen docks"; $ok = $false
    } elseif ($null -ne $main -and -not (Test-Inside $dock[0].physical $main.physical)) {
        Add-Result $Step 'FAIL' "the dock is not on the main screen ($($dock[0].physical -join ','))"; $ok = $false
    }
    Save-Screen $Step
    if ($ok) { Add-Result $Step 'PASS' "$($screens.Count) screens, $(@($Geo.bars).Count) bars, all on a screen" }
    return $ok
}
# Is bar $Index shown on this screen (and only there)?
function Test-BarOn([string]$Step, $Geo, [int]$Index, $Screen, [string]$Where) {
    $bars = @(Get-Bars $Geo $Index)
    if ($null -eq $Screen) { Add-Result $Step 'FAIL' "bar ${Index}: the $Where screen is not in msg geometry"; return }
    $on = @($bars | Where-Object { Test-Inside $_.physical $Screen.physical })
    if ($bars.Count -eq 1 -and $on.Count -eq 1) { Add-Result $Step 'PASS' "bar $Index on the $Where screen" }
    else { Add-Result $Step 'FAIL' "bar ${Index}: $($bars.Count) shown, $($on.Count) on the $Where screen" }
}
function Test-BarGone([string]$Step, $Geo, [int]$Index) {
    $bars = @(Get-Bars $Geo $Index)
    if ($bars.Count -eq 0) { Add-Result $Step 'PASS' "bar $Index not shown" }
    else { Add-Result $Step 'FAIL' "bar $Index still shown at $($bars[0].physical -join ',')" }
}
function Close-Popups {
    $shell = New-Object -ComObject WScript.Shell
    $shell.SendKeys('{ESC}')
    Start-Sleep -Milliseconds 500
}

# --- before the run -------------------------------------------------------------------
Write-Host "uShellNT screens tour: $Run"
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { Add-Result 'start' 'FAIL' 'run it elevated: the virtual monitor is plugged by turning its device on and off'; exit 1 }
foreach ($need in @((Join-Path $Bin 'ushellnt.exe'), (Join-Path $Bin 'ushellnt-guard.exe'), $MsgExe, $Vdd)) {
    if (-not (Test-Path $need)) { Add-Result 'start' 'FAIL' "missing: $need"; exit 1 }
}
$device = Get-VddDevice | Select-Object -First 1
if ($null -eq $device) {
    Add-Result 'start' 'FAIL' "the virtual display device is not installed: $Vdd -Driver <folder with MttVDD.inf> -Count 1"
    exit 1
}

# What to put back at the end.
$was = @{
    Enabled = ($device.Status -eq 'OK')
    Count = 0
    Primary = (Get-PrimaryDisplay).Name
    Scale = 0
    Width = 0
    Height = 0
}
if (Test-Path $VddSettings) {
    try { $was.Count = [int]([xml](Get-Content -Raw $VddSettings)).vdd_settings.monitors.count } catch { $was.Count = 0 }
}
$v = Get-VirtualDisplay
if ($null -ne $v) {
    $was.Scale = [ScreensNative]::GetScale($v.Name)
    $was.Width = $v.W
    $was.Height = $v.H
}
Add-Result 'before' 'INFO' ("virtual monitor " + $(if ($was.Enabled) { 'plugged' } else { 'unplugged' }) +
    ", main display " + $(if ($was.Primary) { $was.Primary } else { '(not found)' }) +
    $(if ($null -ne $v) { ", the virtual one at $($was.Scale) %, $($was.Width)x$($was.Height)" } else { ', the virtual one not on the desktop' }) +
    ' - ' + (Format-Displays))

$env:PATH = (Join-Path $QtDir 'bin') + ';' + $env:PATH
$env:USHELLNT_STATE_DIR = Join-Path $Run 'state'
$env:USHELLNT_CONFIG_DIR = Join-Path $Run 'config'
$env:USHELLNT_INSTANCE = "screens-$PID"
$env:USHELLNT_CONTROL = "ushellnt-screens-$PID"
$env:QT_FORCE_STDERR_LOGGING = '1'
Remove-Item Env:USHELLNT_HERMETIC -ErrorAction SilentlyContinue # the real shell, real providers

$layout = Join-Path $Run 'layout.json'
[System.IO.File]::WriteAllText($layout, @'
{
  "replaceTaskbar": false,
  "surfaces": [
    {
      "plugin": "ushellnt.menubar",
      "edge": "top",
      "screens": "all",
      "mode": "reserve",
      "slots": {
        "center": [ { "id": "clock", "plugin": "ushellnt.widget.clock" } ],
        "end": [ { "id": "volume", "plugin": "ushellnt.widget.volume" } ]
      }
    },
    {
      "plugin": "ushellnt.dock",
      "edge": "bottom",
      "screens": "primary",
      "mode": "reserve",
      "slots": { "center": [ { "id": "apps", "plugin": "ushellnt.widget.apps", "size": "4x1" } ] }
    },
    {
      "plugin": "ushellnt.dock",
      "edge": "left",
      "screens": 1,
      "mode": "reserve",
      "slots": { "center": [ { "id": "clock2", "plugin": "ushellnt.widget.clock" } ] }
    },
    {
      "plugin": "ushellnt.dock",
      "edge": "right",
      "screens": 1,
      "otherwise": "primary",
      "mode": "reserve",
      "slots": { "center": [ { "id": "disks", "plugin": "ushellnt.widget.disks" } ] }
    }
  ]
}
'@)

try {
    # 1. One monitor.
    if ((Get-VddDevice | Select-Object -First 1).Status -eq 'OK') { [void](Invoke-Vdd @{ Unplug = $true }); Start-Sleep -Seconds 3 }

    $shellArgs = '--plugins ' + (Quote-Arg (Join-Path $Source 'plugins')) + ' --plugins ' + (Quote-Arg (Join-Path $Source 'themes')) +
        ' --layout ' + (Quote-Arg $layout)
    $g = Start-Process -FilePath (Join-Path $Bin 'ushellnt-guard.exe') -ArgumentList $shellArgs -PassThru
    $script:GuardPid = $g.Id
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($script:HostPid -eq 0 -and $sw.ElapsedMilliseconds -lt 60000) {
        $c = @(Get-Child $script:GuardPid 'ushellnt.exe')
        if ($c.Count -gt 0) { $script:HostPid = [int]$c[0].ProcessId } else { Start-Sleep -Milliseconds 300 }
    }
    $up = $false
    while (-not $up -and $sw.ElapsedMilliseconds -lt 90000) {
        $up = ((Invoke-Msg @('ping') 5000).Code -eq 0)
        if (-not $up) { Start-Sleep -Milliseconds 500 }
    }
    if ($script:HostPid -eq 0 -or -not $up) { Add-Result 'start' 'FAIL' 'the shell did not answer "msg ping" in 90 s'; throw 'no shell' }
    Start-Sleep -Seconds 4

    $geo = Wait-Settled
    if (Test-Common '1 one monitor' $geo 1) {
        $main = @($geo.screens | Where-Object { $_.primary })[0]
        Test-BarGone '1 one monitor: second-monitor bar' $geo 2
        Test-BarOn '1 one monitor: "otherwise primary" bar' $geo 3 $main 'main'
    }

    # 2. The virtual monitor plugged in.
    [void](Invoke-Vdd @{ Count = 1 })
    [void](Invoke-Vdd @{ Plug = $true })
    Start-Sleep -Seconds 3
    $geo = Wait-Settled
    $virtual = Get-VirtualDisplay
    if ($null -eq $virtual) { Add-Result '2 plugged' 'FAIL' 'Windows has no virtual display after -Plug'; throw 'no virtual display' }
    if (Test-Common '2 plugged' $geo 2) {
        $vs = Get-ScreenFor $geo $virtual
        Test-BarOn '2 plugged: second-monitor bar' $geo 2 $vs 'virtual'
        Test-BarOn '2 plugged: "otherwise primary" bar home' $geo 3 $vs 'virtual'
    }

    # 3. The virtual monitor at 150 %.
    $scaled = $false
    if ($ScaleMode -eq 'Api') {
        $r = [ScreensNative]::SetScale($virtual.Name, $ScalePercent)
        if ($r -eq 0) { $scaled = $true } else { Add-Result '3 scale' 'FAIL' "DisplayConfigSetDeviceInfo: $r" }
    } elseif ($ScaleMode -eq 'Manual') {
        Write-Host ''
        Write-Host "Set the scale of display $($virtual.Name) ($($virtual.W)x$($virtual.H) at $($virtual.X),$($virtual.Y)) to $ScalePercent %"
        Write-Host 'in Settings > System > Display, then press Enter here (or type s and Enter to skip).'
        $answer = Read-Host
        $scaled = ($answer -ne 's')
    }
    if ($scaled) {
        Start-Sleep -Seconds 2
        $virtual = Get-VirtualDisplay
        $geo = Wait-Settled
        if (Test-Common '3 scaled' $geo 2) {
            $vs = Get-ScreenFor $geo $virtual
            $want = $ScalePercent / 100.0
            if ($null -ne $vs -and [math]::Abs($vs.dpr - $want) -lt 0.01) { Add-Result '3 scaled: device pixel ratio' 'PASS' "$($vs.dpr)" }
            else { Add-Result '3 scaled: device pixel ratio' 'FAIL' ("" + $(if ($null -ne $vs) { $vs.dpr } else { 'no screen' }) + ", $want expected") }
            foreach ($b in @(@($geo.bars) | Where-Object { $_.visible -and $null -ne $vs -and (Test-Inside $_.physical $vs.physical) })) {
                # A bar's thickness in pixels is its thickness in DIP times the scale.
                $thin = 3 # [x, y, width, height]: a horizontal bar's thickness is its height
                if ($b.rect[2] -lt $b.rect[3]) { $thin = 2 }
                $ratio = $b.physical[$thin] / [math]::Max(1, $b.rect[$thin])
                if ([math]::Abs($ratio - $want) -lt 0.06) { Add-Result "3 scaled: bar $($b.bar) thickness" 'PASS' ("{0:N2} px per DIP" -f $ratio) }
                else { Add-Result "3 scaled: bar $($b.bar) thickness" 'FAIL' ("{0:N2} px per DIP, {1} expected" -f $ratio, $want) }
            }
            # The clock's card, opened by a click on the virtual monitor's menu bar.
            $mb = @(Get-Bars $geo 0 | Where-Object { $null -ne $vs -and (Test-Inside $_.physical $vs.physical) })[0]
            $clock = $null
            if ($null -ne $mb) { $clock = @(@($mb.items) | Where-Object { $_.name -eq 'tile:clock' -and $_.visible })[0] }
            if ($null -eq $clock) {
                Add-Result '3 scaled: the clock card' 'FAIL' 'no clock tile on the virtual monitor'
            } else {
                $before = @(@($geo.windows) | ForEach-Object { '' + $_.kind + '/' + $_.name })
                $p = $clock.physical
                [ScreensNative]::Click([int]($p[0] + $p[2] / 2), [int]($p[1] + $p[3] / 2))
                Start-Sleep -Milliseconds 1200
                $after = Get-Geometry
                $new = @(@($after.windows) | Where-Object { $before -notcontains ('' + $_.kind + '/' + $_.name) })
                if ($new.Count -eq 0) {
                    Add-Result '3 scaled: the clock card' 'FAIL' 'nothing opened'
                } elseif (Test-Inside $new[0].physical $vs.physical) {
                    Add-Result '3 scaled: the clock card' 'PASS' ("$($new[0].kind)/$($new[0].name) inside the virtual monitor")
                } else {
                    Add-Result '3 scaled: the clock card' 'FAIL' ("$($new[0].kind)/$($new[0].name) at $($new[0].physical -join ',') leaves the monitor at $($vs.physical -join ',')")
                }
                Save-Screen '3 the clock card'
                Close-Popups
            }
        }
    } else {
        Add-Result '3 scale' 'INFO' 'skipped'
    }

    # 4. Unplugged.
    [void](Invoke-Vdd @{ Unplug = $true })
    Start-Sleep -Seconds 3
    $geo = Wait-Settled
    if (Test-Common '4 unplugged' $geo 1) {
        $main = @($geo.screens | Where-Object { $_.primary })[0]
        Test-BarGone '4 unplugged: second-monitor bar' $geo 2
        Test-BarOn '4 unplugged: "otherwise primary" bar on the main screen' $geo 3 $main 'main'
    }

    # 5. Plugged back.
    [void](Invoke-Vdd @{ Plug = $true })
    Start-Sleep -Seconds 3
    $geo = Wait-Settled
    $virtual = Get-VirtualDisplay
    if (Test-Common '5 plugged back' $geo 2) {
        $vs = Get-ScreenFor $geo $virtual
        Test-BarOn '5 plugged back: second-monitor bar' $geo 2 $vs 'virtual'
        Test-BarOn '5 plugged back: "otherwise primary" bar home' $geo 3 $vs 'virtual'
    }

    # 6. The virtual monitor made the main one, then the old one again.
    $err = Set-PrimaryDisplay $virtual.Name
    if ($err -ne '') {
        Add-Result '6 main display' 'FAIL' $err
    } else {
        Start-Sleep -Seconds 3
        $geo = Wait-Settled
        $virtual = Get-VirtualDisplay
        if (Test-Common '6 virtual monitor is the main one' $geo 2) {
            Test-BarOn '6 the dock follows the main screen' $geo 1 (Get-ScreenFor $geo $virtual) 'virtual (main)'
        }
        $err = Set-PrimaryDisplay $was.Primary
        if ($err -ne '') { Add-Result '6 main display back' 'FAIL' $err }
        Start-Sleep -Seconds 3
        $geo = Wait-Settled
        if (Test-Common '6 main display back' $geo 2) {
            Test-BarOn '6 the dock back' $geo 1 (Get-ScreenFor $geo (Get-PrimaryDisplay)) 'old main'
        }
    }

    # 7. Resolutions of the virtual monitor (both are in vdd_settings.xml).
    $virtual = Get-VirtualDisplay
    foreach ($size in @(@(2560, 1440), @(1920, 1080))) {
        $label = "7 $($size[0])x$($size[1])"
        if (-not (Test-Mode $virtual.Name $size[0] $size[1])) { Add-Result $label 'INFO' 'not a mode of the virtual monitor'; continue }
        $err = Set-Resolution $virtual.Name $size[0] $size[1]
        if ($err -ne '') { Add-Result $label 'FAIL' $err; continue }
        Start-Sleep -Seconds 3
        $geo = Wait-Settled
        $virtual = Get-VirtualDisplay
        if (Test-Common $label $geo 2) {
            $vs = Get-ScreenFor $geo $virtual
            if ($null -ne $vs -and $vs.physical[2] -eq $size[0] -and $vs.physical[3] -eq $size[1]) {
                Test-BarOn "${label}: second-monitor bar" $geo 2 $vs 'virtual'
            } else {
                Add-Result $label 'FAIL' 'the shell does not see the new size'
            }
        }
    }
} catch {
    Add-Result 'run' 'FAIL' "stopped: $_"
} finally {
    # --- the displays put back, whatever happened -------------------------------------
    $v = Get-VirtualDisplay
    if ($null -ne $v -and $was.Width -gt 0 -and ($v.W -ne $was.Width -or $v.H -ne $was.Height)) {
        $e = Set-Resolution $v.Name $was.Width $was.Height
        if ($e -ne '') { Add-Result 'restore: resolution' 'FAIL' $e }
    }
    if ($null -ne $v -and $was.Scale -gt 0 -and [ScreensNative]::GetScale($v.Name) -ne $was.Scale) {
        $r = [ScreensNative]::SetScale($v.Name, $was.Scale)
        if ($r -ne 0) { Add-Result 'restore: scale' 'FAIL' "set it back to $($was.Scale) % in Settings ($r)" }
    }
    if ($was.Primary -and (Get-PrimaryDisplay).Name -ne $was.Primary) {
        $e = Set-PrimaryDisplay $was.Primary
        if ($e -ne '') { Add-Result 'restore: main display' 'FAIL' $e }
    }
    if ($was.Count -gt 0) { [void](Invoke-Vdd @{ Count = $was.Count }) }
    $nowOn = ((Get-VddDevice | Select-Object -First 1).Status -eq 'OK')
    if ($was.Enabled -and -not $nowOn) { [void](Invoke-Vdd @{ Plug = $true }) }
    if (-not $was.Enabled -and $nowOn) { [void](Invoke-Vdd @{ Unplug = $true }) }
    Start-Sleep -Seconds 2
    Add-Result 'after' 'INFO' (Format-Displays)

    if (-not $KeepRunning -and $script:GuardPid -gt 0) {
        [void](Invoke-Msg @('quit') 10000)
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        while ($sw.ElapsedMilliseconds -lt 20000 -and (Get-Process -Id $script:GuardPid -ErrorAction SilentlyContinue)) {
            Start-Sleep -Milliseconds 500
        }
        # Only this run's processes, each with its tree (the providers, a
        # guard the shell started again): the user's shell has another instance.
        foreach ($id in @($script:GuardPid, $script:HostPid)) {
            if ($id -gt 0 -and (Get-Process -Id $id -ErrorAction SilentlyContinue)) {
                & taskkill.exe /T /F /PID $id 2>&1 | Out-Null
            }
        }
    }
    $guardLog = Join-Path $env:USHELLNT_STATE_DIR 'guard.log'
    if (Test-Path $guardLog) { Copy-Item $guardLog $Out -ErrorAction SilentlyContinue }
}

$fails = @($script:Results | Where-Object { $_.Status -eq 'FAIL' })
$lines = New-Object System.Collections.ArrayList
[void]$lines.Add("uShellNT screens tour $(Get-Date -Format 's'): $($fails.Count) failed of $($script:Results.Count) steps")
foreach ($res in $script:Results) { [void]$lines.Add(('{0,-5} {1}  {2}' -f $res.Status, $res.Step, $res.Detail)) }
[void]$lines.Add("pictures and the guard's log: $Out")
[System.IO.File]::WriteAllLines((Join-Path $Out 'screens-tour.txt'), [string[]]$lines)
Write-Host ''
Write-Host $lines[0]
if ($fails.Count -gt 0) { exit 1 }
exit 0

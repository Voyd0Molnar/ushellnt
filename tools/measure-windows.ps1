# SPDX-License-Identifier: MPL-2.0
# Measures a shell at rest on this Windows machine: the memory and CPU of all
# its processes, sampled for some minutes after it has settled. The method is
# docs/lightness.md ("How we measure"); only numbers this script wrote are
# claimed there.
#
#   uShellNT, started fresh from a staged or built folder (the guard, the
#   host and every provider: every process whose program is in that folder,
#   and the ushellnt* processes they started):
#     tools\measure-windows.ps1 -Stage <folder with bin\ushellnt-guard.exe>
#     tools\measure-windows.ps1 -Stage <folder> -Preset <id>   (a fixed layout preset)
#   uShellNT already running (the Store package, the user's own layout; it
#   is measured as it is and never quit):
#     tools\measure-windows.ps1 -Attach -Layout "<which layout or preset>"
#   Another shell that is already running, by its process names (nothing is
#   started or installed; all processes of those names, and with -Children
#   every process they started too - not for explorer, whose children are
#   the apps the user opened):
#     tools\measure-windows.ps1 -Process explorer -Label "Windows taskbar"
#   One table from every result in a folder:
#     tools\measure-windows.ps1 -Table <folder>
#   The script checked against a made-up process list (no process is read,
#   started or stopped; tests\measure\dry-run.cmake):
#     tools\measure-windows.ps1 -DryRun -Fake <file>   (or USHELLNT_MEASURE_FAKE)
#
# uShellNT is measured once its services answer (`ushellnt msg startup`
# lists "services answer"), then left to settle (-Settle, 5 min), then
# sampled every second (-Minutes, 10). Each run writes <Out>\<label>-<n>.json
# (the summary - machine, method, numbers, each process - and every sample;
# the shape of the tests' menus.json: what, qt, system, cpu, then the
# numbers), <Out>\<label>-<n>.csv (every sample, one row each), and
# <Out>\lightness.md (the table of every result in <Out>). Runs from several
# folders and shells are compared, and checked against perf\budget.json, by
# tools/compare-measurements.py.
#
# Paths may come from the environment, so a caller never builds them into a
# command line: USHELLNT_MEASURE_OUT (-Out), USHELLNT_MEASURE_FAKE (-Fake),
# USHELLNT_MSG (the program that sends `ushellnt msg` commands, when it is
# neither next to the shell nor `ushellnt` on the PATH).
#
# Windows PowerShell 5.1 or later; no administrator rights needed (an
# elevated run is written down in the result: it may see processes a
# normal one cannot). It stops only the uShellNT it started itself.
[CmdletBinding(DefaultParameterSetName = 'Stage')]
param(
    [Parameter(ParameterSetName = 'Stage', Mandatory)][string]$Stage,
    # Passed on to the guard (and by it to the host), e.g. --plugins <dir>
    # for a build folder whose plugins are not next to the program.
    [Parameter(ParameterSetName = 'Stage')][string[]]$HostArgs = @(),
    # The state folder uShellNT starts with: empty means a fresh one with the
    # default layout (comparable between machines); "user" means the user's own.
    [Parameter(ParameterSetName = 'Stage')][string]$StateDir = '',
    # A layout preset put on once the services answer (`ushellnt msg preset
    # <id>`, then `preset keep`), before the settle: the same bars on every
    # machine. Empty: the default layout.
    [Parameter(ParameterSetName = 'Stage')][string]$Preset = '',
    [Parameter(ParameterSetName = 'Attach', Mandatory)][switch]$Attach,
    [Parameter(ParameterSetName = 'Process', Mandatory)][string[]]$Process,
    [Parameter(ParameterSetName = 'Process')][switch]$Children,
    [Parameter(ParameterSetName = 'DryRun', Mandatory)][switch]$DryRun,
    [Parameter(ParameterSetName = 'DryRun')][string]$Fake = '',
    [Parameter(ParameterSetName = 'Table', Mandatory)][string]$Table,
    # The rest belong to every way of measuring.
    [string]$Label = '',
    # What the layout was, in words, written into the result: required to be
    # said for -Attach and another shell (the script cannot tell).
    [string]$Layout = '',
    [ValidateRange(0, 3600)][int]$Settle = 300,
    [ValidateRange(0.1, 1440)][double]$Minutes = 10,
    [ValidateRange(0.2, 60)][double]$Interval = 1,
    # How often the subject's processes are looked for again (a provider
    # started or restarted): the full process list is the costly part of a
    # sample, so it is not read every second. Also at once when one ended.
    [ValidateRange(1, 600)][double]$TreeEvery = 10,
    # Dedicated GPU memory per process from the performance counters
    # ("GPU Process Memory"), where Windows has them; left out otherwise.
    [switch]$Gpu,
    # Context switches per second of the subject's threads, a stand-in for
    # its wake-ups, from the "Thread" performance counters (a read takes
    # about a second and costs CPU of its own, so every -WakeupsEvery
    # seconds, not every sample); left out, and said so, where the counters
    # are not there (a Windows whose counter names are translated).
    [switch]$Wakeups,
    [ValidateRange(2, 600)][double]$WakeupsEvery = 10,
    # How long to wait for the shell's services to answer before giving up.
    [ValidateRange(5, 1800)][int]$ReadyTimeout = 180,
    [ValidateRange(1, 20)][int]$Runs = 3,
    [string]$Out = ''
)

$ErrorActionPreference = 'Stop'
$MB = 1024 * 1024
$mode = $PSCmdlet.ParameterSetName # Stage, Attach, Process, DryRun or Table
$dry = $mode -eq 'DryRun'
$WHAT = 'memory and CPU at rest, all processes of the subject together; CPU as a share of the whole machine'
# A dry run's results are never read as a measurement (tools/compare-measurements.py
# and -Table take only results whose "what" starts with "memory and CPU at rest").
$WHAT_DRY = 'dry run of the at-rest measurement on made-up processes - not a measurement'
# powershell -File passes "a,b" as one string: split lists given that way.
if ($HostArgs.Count -eq 1) { $HostArgs = @($HostArgs[0] -split ',') }
if ($Process.Count -eq 1) { $Process = @($Process[0] -split ',') }
if (-not $Out) { $Out = $env:USHELLNT_MEASURE_OUT }

# --- The parameters together (each on its own is checked by its attribute).
$problems = @()
if ($Interval -gt $TreeEvery) { $problems += "-Interval ($Interval s) is longer than -TreeEvery ($TreeEvery s)" }
if ($Wakeups -and $WakeupsEvery -lt $Interval) { $problems += "-WakeupsEvery ($WakeupsEvery s) is shorter than -Interval ($Interval s)" }
if ($Minutes * 60 / $Interval -lt 10) { $problems += "-Minutes $Minutes at -Interval $Interval s gives fewer than 10 samples" }
if ($mode -eq 'Stage' -and $Preset -and $StateDir -eq 'user') { $problems += "-Preset would change the user's own layout (-StateDir user): use a fresh state folder" }
if ($Preset -and $Preset -notmatch '^[\w.-]+$') { $problems += "-Preset '$Preset' is not a preset id" }
if ($problems.Count) {
    $problems | ForEach-Object { Write-Output "measure-windows: $_" }
    exit 2
}

function Percentile([double[]]$values, [double]$p) {
    if ($values.Count -eq 0) { return $null }
    $s = @($values | Sort-Object)
    $i = [Math]::Max(0, [Math]::Ceiling($p * $s.Count) - 1)
    return [double]$s[$i]
}

function Stats([double[]]$values, [int]$digits) {
    if ($values.Count -eq 0) { return $null }
    $s = @($values | Sort-Object)
    $n = $s.Count
    $median = if ($n % 2) { [double]$s[[int](($n - 1) / 2)] } else { ([double]$s[[int]($n / 2) - 1] + [double]$s[[int]($n / 2)]) / 2 }
    return [ordered]@{
        mean   = [Math]::Round(($s | Measure-Object -Average).Average, $digits)
        median = [Math]::Round($median, $digits)
        p95    = [Math]::Round((Percentile $values 0.95), $digits)
        peak   = [Math]::Round([double]$s[$n - 1], $digits)
    }
}

# The values of one field over the samples, nulls left out.
function Column($samples, [string]$field) {
    return [double[]]@($samples | Where-Object { $null -ne $_[$field] } | ForEach-Object { [double]$_[$field] })
}

# --- The table: results one row per run, then the machine and the method.
function Med($stat) { if ($null -ne $stat) { return $stat.median } return '-' }
function Write-Table([object[]]$results) {
    $lines = @(
        '| Subject | Run | Processes | Working set MB (median / p95 / peak) | Private working set MB (median) | Private bytes (commit) MB (median / p95 / peak) | CPU % of the machine (mean / median / p95 / peak) | CPU s per minute | Handles / GDI / USER (median) | Wake-ups per s (median) |',
        '|---|---|---|---|---|---|---|---|---|---|')
    foreach ($r in $results) {
        $n = $r.numbers
        $lines += ('| {0} | {1} | {2} | {3} / {4} / {5} | {6} | {7} / {8} / {9} | {10} / {11} / {12} / {13} | {14} | {15} / {16} / {17} | {18} |' -f
            $r.subject.label, $r.run, $r.subject.processesSeen,
            $n.workingSetMB.median, $n.workingSetMB.p95, $n.workingSetMB.peak,
            (Med $n.privateWorkingSetMB),
            $n.privateMB.median, $n.privateMB.p95, $n.privateMB.peak,
            $n.cpuPercent.mean, $n.cpuPercent.median, $n.cpuPercent.p95, $n.cpuPercent.peak,
            $n.cpuSecondsPerMinute,
            (Med $n.handles), (Med $n.gdiObjects), (Med $n.userObjects),
            (Med $n.wakeupsPerSecond))
    }
    if ($results.Count) {
        $m = $results[0].machine
        $lines += ''
        $lines += ('Machine: {0}, {1} cores / {2} logical CPUs, {3} GB RAM; {4}; {5} display(s) at {6}; power plan {7}, {8}. Settle {9} s after the services answered, then {10} min sampled every {11} s.' -f
            $m.cpuName, $m.cores, $m.logicalCpus, $m.ramGB, $results[0].system, @($m.displays).Count,
            ((@($m.displays) | ForEach-Object { "$($_.scalePercent) %" }) -join ', '),
            $m.powerPlan, $(if ($m.onBattery) { 'on battery' } else { 'plugged in' }),
            $results[0].method.settleSeconds, $results[0].method.minutes, $results[0].method.intervalSeconds)
        foreach ($r in $results) {
            $line = "- $($r.subject.label), run $($r.run): layout: $($r.method.layout)"
            if ($r.subject.note) { $line += ". $($r.subject.note)" }
            $lines += $line
        }
    }
    return $lines -join "`r`n"
}

function Read-Results([string]$folder, [string]$what) {
    return @(Get-ChildItem -Path $folder -Filter *.json | ForEach-Object {
        $j = Get-Content $_.FullName -Raw | ConvertFrom-Json
        if ("$($j.what)".StartsWith($what)) { $j }
    } | Sort-Object { $_.subject.label }, { $_.run })
}

if ($mode -eq 'Table') {
    $text = Write-Table (Read-Results $Table 'memory and CPU at rest')
    Write-Output $text
    Set-Content -Path (Join-Path $Table 'lightness.md') -Value $text -Encoding UTF8
    exit 0
}

# --- A dry run: the made-up processes, machine and start-up it reads.
if ($dry) {
    if (-not $Fake) { $Fake = $env:USHELLNT_MEASURE_FAKE }
    if (-not $Fake -or -not (Test-Path -LiteralPath $Fake)) {
        Write-Output 'measure-windows: a dry run needs the made-up process list (-Fake <file> or USHELLNT_MEASURE_FAKE)'
        exit 2
    }
    $script:fake = Get-Content -LiteralPath $Fake -Raw | ConvertFrom-Json
    if ($script:fake.intervalSeconds) { $Interval = [double]$script:fake.intervalSeconds }
    $script:fakeAt = 0
    # Every optional part on, so all of the schema is written and checked.
    $Gpu = [switch]$true; $Wakeups = [switch]$true; $Runs = 1
}

# --- The machine, so numbers are only compared on the same one.
if (-not $dry) {
    Add-Type -Namespace Lightness -Name Dpi -UsingNamespace System.Runtime.InteropServices -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(System.IntPtr value);
[DllImport("shcore.dll")] public static extern int GetDpiForMonitor(System.IntPtr monitor, int type, out uint x, out uint y);
public delegate bool MonitorProc(System.IntPtr monitor, System.IntPtr dc, System.IntPtr rect, System.IntPtr data);
[DllImport("user32.dll")] public static extern bool EnumDisplayMonitors(System.IntPtr dc, System.IntPtr clip, MonitorProc proc, System.IntPtr data);
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
[StructLayout(LayoutKind.Sequential)] public struct MONITORINFO { public int Size; public RECT Monitor, Work; public uint Flags; }
[DllImport("user32.dll")] public static extern bool GetMonitorInfo(System.IntPtr monitor, ref MONITORINFO info);
// One entry per monitor: { width, height, scale percent, primary 0/1 } in physical pixels.
public static System.Collections.Generic.List<int[]> Displays() {
    try { SetProcessDpiAwarenessContext(new System.IntPtr(-4)); } catch { } // per monitor v2, so the real DPI and size are reported
    var list = new System.Collections.Generic.List<int[]>();
    EnumDisplayMonitors(System.IntPtr.Zero, System.IntPtr.Zero, (m, d, r, p) => {
        uint x, y;
        var info = new MONITORINFO(); info.Size = Marshal.SizeOf(typeof(MONITORINFO));
        GetMonitorInfo(m, ref info);
        list.Add(new int[] { info.Monitor.Right - info.Monitor.Left, info.Monitor.Bottom - info.Monitor.Top,
                             GetDpiForMonitor(m, 0, out x, out y) == 0 ? (int)(x * 100 / 96) : 0, (int)(info.Flags & 1) });
        return true;
    }, System.IntPtr.Zero);
    return list;
}
'@
    # What Get-Process does not tell: the private working set (the part of
    # the working set no other process shares) and the GDI and USER objects.
    Add-Type -Namespace Lightness -Name Probe -UsingNamespace System.Runtime.InteropServices -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct COUNTERS {
    public uint Cb, PageFaultCount;
    public System.UIntPtr PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
        QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage, PrivateUsage,
        PrivateWorkingSetSize, SharedCommitUsage;
}
[DllImport("kernel32.dll")] static extern System.IntPtr OpenProcess(uint access, bool inherit, int pid);
[DllImport("kernel32.dll")] static extern bool CloseHandle(System.IntPtr handle);
[DllImport("psapi.dll")] static extern bool GetProcessMemoryInfo(System.IntPtr process, ref COUNTERS counters, uint size);
[DllImport("user32.dll")] static extern uint GetGuiResources(System.IntPtr process, uint flags);
// { private working set in bytes (0: Windows did not say), GDI objects, USER objects },
// or null when the process cannot be opened (ended, or elevated).
public static long[] Read(int pid) {
    System.IntPtr h = OpenProcess(0x1000, false, pid); // PROCESS_QUERY_LIMITED_INFORMATION
    if (h == System.IntPtr.Zero) return null;
    try {
        var c = new COUNTERS(); c.Cb = (uint)Marshal.SizeOf(typeof(COUNTERS));
        long privateWs = 0;
        if (GetProcessMemoryInfo(h, ref c, c.Cb)) privateWs = (long)c.PrivateWorkingSetSize.ToUInt64();
        return new long[] { privateWs, GetGuiResources(h, 0), GetGuiResources(h, 1) };
    } finally { CloseHandle(h); }
}
'@
}

function Get-Machine {
    if ($dry) { return $script:fake.machine }
    $cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
    $cs = Get-CimInstance Win32_ComputerSystem
    $os = Get-CimInstance Win32_OperatingSystem
    $ubr = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -ErrorAction SilentlyContinue).UBR
    $displays = @([Lightness.Dpi]::Displays() | ForEach-Object {
        [ordered]@{ width = $_[0]; height = $_[1]; scalePercent = $_[2]; primary = [bool]$_[3] } })
    $gpus = @(Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue | ForEach-Object { $_.Name.Trim() })
    $elevated = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    return [ordered]@{
        cpuName      = $cpu.Name.Trim()
        cores        = [int]$cpu.NumberOfCores
        logicalCpus  = [int]$cs.NumberOfLogicalProcessors
        ramGB        = [Math]::Round($cs.TotalPhysicalMemory / 1GB, 1)
        windows      = "$($os.Caption) $($os.Version).$ubr"
        windowsBuild = "$($os.BuildNumber).$ubr"
        displays     = $displays
        displayCount = $displays.Count
        gpus         = $gpus
        elevated     = [bool]$elevated
        powerPlan    = ((powercfg /getactivescheme) -replace '^.*\((.*)\).*$', '$1')
        onBattery    = [bool](Get-CimInstance Win32_Battery -ErrorAction SilentlyContinue | Where-Object { $_.BatteryStatus -eq 1 })
    }
}

function Get-QtVersion([string]$bin) {
    $core = Join-Path $bin 'Qt6Core.dll'
    if (-not (Test-Path $core)) {
        $onPath = Get-Command Qt6Core.dll -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($onPath) { $core = $onPath.Source } else { return 'unknown' }
    }
    return (Get-Item $core).VersionInfo.ProductVersion
}

# --- Talking to the shell: `ushellnt msg <words>`, its reply as one string
# ($null when nothing answered). The program is USHELLNT_MSG, else
# ushellnt-msg.exe next to the shell, else `ushellnt msg` from the PATH (the
# Store package's alias).
function Invoke-Msg([string[]]$words) {
    $script:msgExit = 1
    $ErrorActionPreference = 'Continue' # a native program's stderr is not a script error here
    try {
        if ($env:USHELLNT_MSG) { $text = & $env:USHELLNT_MSG @words 2>$null }
        elseif ($script:bin -and (Test-Path (Join-Path $script:bin 'ushellnt-msg.exe'))) { $text = & (Join-Path $script:bin 'ushellnt-msg.exe') @words 2>$null }
        elseif (Get-Command ushellnt -ErrorAction SilentlyContinue) { $text = & ushellnt msg @words 2>$null }
        else { return $null }
    } catch { return $null }
    $script:msgExit = $LASTEXITCODE # not 0: the shell refused (the reply says why)
    if ($null -eq $text) { return $null }
    return (@($text) -join "`n").Trim()
}

# True when `ushellnt msg startup`'s JSON lists every service answering.
function Test-ServicesAnswered($startup) {
    if ($null -eq $startup) { return $false }
    return [bool](@($startup.phases | Where-Object { $_.phase -eq 'services answer' }).Count)
}

# Waits until the shell's services answer; the start-up phases are returned
# for the result. A shell whose services never answer is not at rest.
function Wait-ServicesAnswer {
    if ($dry) {
        if (-not (Test-ServicesAnswered $script:fake.startup)) { throw 'the made-up start-up has no "services answer" phase' }
        return $script:fake.startup
    }
    $deadline = (Get-Date).AddSeconds($ReadyTimeout)
    while ((Get-Date) -lt $deadline) {
        if ($script:guard -and $script:guard.HasExited) { throw "uShellNT ended before its services answered (exit code $($script:guard.ExitCode))." }
        $text = Invoke-Msg @('startup')
        if ($text -and $text.StartsWith('{')) {
            $j = $text | ConvertFrom-Json
            if (Test-ServicesAnswered $j) { return $j }
        }
        Start-Sleep -Seconds 1
    }
    throw "uShellNT's services did not all answer within $ReadyTimeout s (ushellnt msg startup): not at rest, not measured."
}

# --- The processes. One list: { id, parent, born, name, path } each, from
# Windows or from the made-up file.
function Get-ProcessList {
    if ($dry) {
        return @($script:fake.processes | ForEach-Object {
            [pscustomobject]@{ id = [int]$_.pid; parent = [int]$_.parentPid; born = [datetime]::MinValue.AddSeconds([double]$_.born)
                               name = [string]$_.name; path = [string]$_.path } })
    }
    return @(Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId, CreationDate, Name, ExecutablePath | ForEach-Object {
        [pscustomobject]@{ id = [int]$_.ProcessId; parent = [int]$_.ParentProcessId; born = $_.CreationDate
                           name = ($_.Name -replace '\.exe$', ''); path = $_.ExecutablePath } })
}

# The subject's processes: the roots, every process whose program is in
# $folder, and (with $descend) the processes they started - only those whose
# name is like $childLike when it is given, so the apps someone opened from
# the dock are not counted as the shell. Returns @{ ids; excluded }.
function Get-Tree($all, [int[]]$rootIds, [string]$folder, [bool]$descend, [string]$childLike) {
    $born = @{}
    foreach ($p in $all) { $born[$p.id] = $p.born }
    $ids = New-Object 'System.Collections.Generic.HashSet[int]'
    foreach ($r in $rootIds) { [void]$ids.Add($r) }
    if ($folder) {
        $prefix = $folder.TrimEnd('\') + '\'
        foreach ($p in $all) {
            if ($p.path -and $p.path.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)) { [void]$ids.Add($p.id) }
        }
    }
    $excluded = New-Object 'System.Collections.Generic.HashSet[string]'
    if ($descend) {
        $skip = New-Object 'System.Collections.Generic.HashSet[int]'
        do {
            $grew = $false
            foreach ($p in $all) {
                # A child is younger than its parent: Windows reuses process ids, so
                # an old process whose parent id now names one of ours is not ours.
                if ($ids.Contains($p.parent) -and -not $ids.Contains($p.id) -and -not $skip.Contains($p.id) -and $p.born -ge $born[$p.parent]) {
                    if ($childLike -and $p.name -notlike $childLike) {
                        [void]$skip.Add($p.id); [void]$excluded.Add("$($p.name).exe")
                    } else {
                        [void]$ids.Add($p.id); $grew = $true
                    }
                }
            }
        } while ($grew)
    }
    return @{ ids = @($ids); excluded = @($excluded) }
}

function Get-Roots($all) {
    if ($mode -eq 'Stage') {
        if ($script:guard.HasExited) { throw "uShellNT ended while it was measured (exit code $($script:guard.ExitCode))." }
        return @($script:guard.Id)
    }
    $names = @($script:subject.names | ForEach-Object { $_ -replace '\.exe$', '' })
    return @($all | Where-Object { $names -contains $_.name } | ForEach-Object { $_.id })
}

# One process now: { name, ws, priv, privWs, handles, threads, gdi, user, cpu,
# gpu } in bytes and CPU seconds; $null when it is gone. A value Windows does
# not tell (an elevated process) is $null.
function Read-Process([int]$id) {
    if ($dry) {
        $entry = $script:fake.samples[$script:fakeAt].PSObject.Properties["$id"]
        if (-not $entry) { return $null }
        $v = $entry.Value
        return @{
            name = "$($script:fakeName[$id]).exe"; ws = [double]$v.wsMB * $MB; priv = [double]$v.privMB * $MB
            privWs = [double]$v.privWsMB * $MB; handles = [int]$v.handles; threads = [int]$v.threads
            gdi = [int]$v.gdi; user = [int]$v.user; cpu = [double]$v.cpuSeconds
            gpu = $(if ($null -ne $v.gpuMB) { [double]$v.gpuMB * $MB } else { $null })
        }
    }
    $p = Get-Process -Id $id -ErrorAction SilentlyContinue
    if (-not $p) { return $null }
    $r = @{ name = "$($p.ProcessName).exe"; ws = [double]$p.WorkingSet64; priv = [double]$p.PrivateMemorySize64
            privWs = $null; handles = $p.HandleCount; threads = $p.Threads.Count; gdi = $null; user = $null; cpu = $null; gpu = $null }
    try { $r.cpu = $p.TotalProcessorTime.TotalSeconds } catch { } # access denied: an elevated process
    $g = [Lightness.Probe]::Read($id)
    if ($g) {
        if ($g[0] -gt 0) { $r.privWs = [double]$g[0] }
        $r.gdi = [int]$g[1]; $r.user = [int]$g[2]
    }
    return $r
}

# Dedicated GPU memory per process id, where Windows has the counters
# (instance names "pid_<id>_luid_..._phys_<n>"); $null when it has not.
function Get-GpuMemory {
    if ($dry) { return @{} } # the made-up values come with each process (gpuMB)
    try {
        $c = Get-Counter -Counter '\GPU Process Memory(*)\Dedicated Usage' -ErrorAction Stop
    } catch { return $null }
    $byPid = @{}
    foreach ($v in $c.CounterSamples) {
        if ($v.InstanceName -match '^pid_(\d+)_') { $byPid[[int]$matches[1]] = [double]$byPid[[int]$matches[1]] + $v.CookedValue }
    }
    return $byPid
}

# Context switches per second of each process's threads, summed per process
# id ($ids only); $null when the counters cannot be read. Thread instances
# are "<program>/<n>#<k>": read by the subject's program names, matched to
# processes by each thread's "ID Process".
function Read-Wakeups([int[]]$ids) {
    $byPid = @{}
    if ($dry) {
        $sample = $script:fake.samples[$script:fakeAt]
        foreach ($id in $ids) {
            $entry = $sample.PSObject.Properties["$id"]
            if ($entry -and $null -ne $entry.Value.switchesPerSecond) { $byPid[$id] = [double]$entry.Value.switchesPerSecond }
        }
        return $byPid
    }
    $names = @($ids | ForEach-Object { $script:idName[$_] } | Where-Object { $_ } | Sort-Object -Unique)
    if (-not $names.Count) { return $byPid }
    $paths = @()
    foreach ($n in $names) { $paths += "\Thread($n*)\Context Switches/sec"; $paths += "\Thread($n*)\ID Process" }
    $c = Get-Counter -Counter $paths -ErrorAction SilentlyContinue
    if (-not $c) { return $null }
    $rate = @{}; $owner = @{}
    foreach ($s in $c.CounterSamples) {
        if ($s.Path -like '*\id process') { $owner[$s.InstanceName] = [int]$s.CookedValue } else { $rate[$s.InstanceName] = [double]$s.CookedValue }
    }
    if (-not $owner.Count) { return $null }
    foreach ($k in $rate.Keys) {
        if ($owner.ContainsKey($k) -and ($ids -contains $owner[$k])) { $byPid[$owner[$k]] = [double]$byPid[$owner[$k]] + $rate[$k] }
    }
    return $byPid
}

# The compositor's CPU seconds so far; $null when they cannot be read.
function Read-Dwm {
    if ($dry) {
        if ($script:fake.dwmCpuSeconds) { return [double]$script:fake.dwmCpuSeconds[$script:fakeAt] }
        return $null
    }
    $dwm = Get-Process -Name dwm -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $dwm) { return $null }
    try { return $dwm.TotalProcessorTime.TotalSeconds } catch { return $null }
}

function Measure-Once([int]$run) {
    if (-not $dry) {
        Write-Host "Run ${run}: settling for $Settle s - leave the mouse and keyboard alone."
        Start-Sleep -Seconds $Settle
        Write-Host "Run ${run}: sampling for $Minutes min, every $Interval s."
    }
    $cpus = [int]$machine.logicalCpus
    if ($cpus -lt 1) { $cpus = [Environment]::ProcessorCount }
    $samples = New-Object System.Collections.ArrayList
    $seen = New-Object 'System.Collections.Generic.HashSet[string]'
    $excluded = New-Object 'System.Collections.Generic.HashSet[string]'
    $last = @{} # process id -> @(cpu seconds, time)
    $lastDwm = $null
    $cpuSeconds = 0.0; $first = $null; $lastAt = $null
    $ids = @(); $treeAt = [datetime]::MinValue
    $gpuWanted = [bool]$Gpu; $gpuSeen = $false; $gpuNote = $null
    $wakeWanted = [bool]$Wakeups; $wakeAt = [datetime]::MinValue; $wakeNote = $null
    $per = @{} # process name -> @{ field -> list }
    $fields = 'ws', 'priv', 'privWs', 'gdi', 'user', 'cpu', 'wake'
    $start = Get-Date
    $end = $start.AddMinutes($Minutes)
    $script:fakeAt = 0
    while ($true) {
        if ($dry) {
            if ($script:fakeAt -ge @($script:fake.samples).Count) { break }
            $now = $start.AddSeconds($script:fakeAt * $Interval)
        } else {
            $now = Get-Date
            if ($now -ge $end) { break }
        }
        if (($now - $treeAt).TotalSeconds -ge $TreeEvery) {
            $all = Get-ProcessList
            $tree = Get-Tree $all (Get-Roots $all) $script:subject.folder $script:subject.descend $script:subject.childLike
            $ids = $tree.ids
            foreach ($x in $tree.excluded) { [void]$excluded.Add($x) }
            $script:idName = @{}
            foreach ($p in $all) { if ($ids -contains $p.id) { $script:idName[$p.id] = $p.name } }
            $treeAt = $now
        }
        $gpuMem = $null
        if ($gpuWanted) {
            $gpuMem = Get-GpuMemory
            if ($null -eq $gpuMem) { $gpuWanted = $false; $gpuNote = 'no GPU memory counters on this machine'; Write-Host 'No GPU memory counters on this machine: left out.' }
        }
        $wake = $null
        if ($wakeWanted -and ($now - $wakeAt).TotalSeconds -ge $WakeupsEvery) {
            $wake = Read-Wakeups $ids
            $wakeAt = $now
            if ($null -eq $wake) {
                $wakeWanted = $false
                $wakeNote = 'no "Thread" performance counters by their English names on this machine: wake-ups left out'
                Write-Host "Wake-ups: $wakeNote."
            }
        }
        $ws = 0.0; $priv = 0.0; $cpu = $null; $count = 0; $handles = 0; $threads = 0; $gpuBytes = $null
        $privWs = 0.0; $gdi = 0; $user = 0; $privWsKnown = $true; $guiKnown = $true; $switches = $null
        $gone = $false
        foreach ($id in $ids) {
            $p = Read-Process $id
            if (-not $p) { $gone = $true; continue }
            $count++
            $name = $p.name
            [void]$seen.Add($name)
            if (-not $per.ContainsKey($name)) {
                $per[$name] = @{}
                foreach ($f in $fields) { $per[$name][$f] = New-Object System.Collections.ArrayList }
            }
            $ws += $p.ws; $priv += $p.priv
            $handles += $p.handles; $threads += $p.threads
            [void]$per[$name].ws.Add($p.ws / $MB)
            [void]$per[$name].priv.Add($p.priv / $MB)
            # A sum with a process Windows did not tell about would read low: none then.
            if ($null -ne $p.privWs) { $privWs += $p.privWs; [void]$per[$name].privWs.Add($p.privWs / $MB) } else { $privWsKnown = $false }
            if ($null -ne $p.gdi) {
                $gdi += $p.gdi; $user += $p.user
                [void]$per[$name].gdi.Add($p.gdi); [void]$per[$name].user.Add($p.user)
            } else { $guiKnown = $false }
            if ($dry -and $null -ne $p.gpu) { $gpuBytes = [double]$gpuBytes + $p.gpu; $gpuSeen = $true }
            elseif ($gpuMem -and $gpuMem.ContainsKey($id)) { $gpuBytes = [double]$gpuBytes + $gpuMem[$id]; $gpuSeen = $true }
            if ($null -ne $wake) {
                $rate = 0.0
                if ($wake.ContainsKey($id)) { $rate = $wake[$id] }
                $switches = [double]$switches + $rate
                [void]$per[$name].wake.Add($rate)
            }
            if ($null -eq $p.cpu) { continue }
            $t = $p.cpu
            if ($last.ContainsKey($id)) {
                $dt = ($now - $last[$id][1]).TotalSeconds
                if ($dt -gt 0) {
                    $share = ($t - $last[$id][0]) / ($dt * $cpus) * 100
                    $cpuSeconds += $t - $last[$id][0]
                    $cpu = [double]$cpu + $share
                    [void]$per[$name].cpu.Add($share)
                }
            } elseif ($null -ne $first) {
                $cpu = [double]$cpu # a process that came after the first sample: counted from its next one
            }
            $last[$id] = @($t, $now)
        }
        if ($gone) { $treeAt = [datetime]::MinValue } # one ended: look for its successor at the next sample
        # The compositor draws our windows: its CPU is shown beside ours, never added.
        $dwmCpu = $null
        $t = Read-Dwm
        if ($null -ne $t) {
            if ($lastDwm) {
                $dt = ($now - $lastDwm[1]).TotalSeconds
                if ($dt -gt 0) { $dwmCpu = ($t - $lastDwm[0]) / ($dt * $cpus) * 100 }
            }
            $lastDwm = @($t, $now)
        }
        if ($null -eq $first) { $first = $now }
        $lastAt = $now
        [void]$samples.Add([ordered]@{
            at = $now.ToString('o'); processes = $count
            workingSetMB = [Math]::Round($ws / $MB, 1); privateMB = [Math]::Round($priv / $MB, 1)
            privateWorkingSetMB = $(if ($privWsKnown -and $count) { [Math]::Round($privWs / $MB, 1) } else { $null })
            cpuPercent = $(if ($null -ne $cpu) { [Math]::Round($cpu, 3) } else { $null })
            handles = $handles; threads = $threads
            gdiObjects = $(if ($guiKnown -and $count) { $gdi } else { $null })
            userObjects = $(if ($guiKnown -and $count) { $user } else { $null })
            wakeupsPerSecond = $(if ($null -ne $switches) { [Math]::Round($switches, 1) } else { $null })
            gpuDedicatedMB = $(if ($null -ne $gpuBytes) { [Math]::Round($gpuBytes / $MB, 1) } else { $null })
            dwmCpuPercent = $(if ($null -ne $dwmCpu) { [Math]::Round($dwmCpu, 3) } else { $null })
        })
        if ($dry) {
            $script:fakeAt++
        } else {
            $sleep = $Interval - ((Get-Date) - $now).TotalSeconds
            if ($sleep -gt 0) { Start-Sleep -Milliseconds ([int]($sleep * 1000)) }
        }
    }
    # The first sample has no CPU yet (nothing to compare with): memory only.
    $span = 0
    if ($first -and $lastAt) { $span = ($lastAt - $first).TotalMinutes }
    $perProcess = @($per.Keys | Sort-Object | ForEach-Object {
        [ordered]@{
            name = $_
            workingSetMB        = Stats ([double[]]@($per[$_].ws)) 1
            privateMB           = Stats ([double[]]@($per[$_].priv)) 1
            privateWorkingSetMB = Stats ([double[]]@($per[$_].privWs)) 1
            cpuPercent          = Stats ([double[]]@($per[$_].cpu)) 3
            gdiObjects          = Stats ([double[]]@($per[$_].gdi)) 0
            userObjects         = Stats ([double[]]@($per[$_].user)) 0
            wakeupsPerSecond    = Stats ([double[]]@($per[$_].wake)) 1
        } })
    return [ordered]@{
        samples = @($samples)
        seen = @($seen)
        excluded = @($excluded)
        numbers = [ordered]@{
            workingSetMB        = Stats (Column $samples 'workingSetMB') 1
            privateMB           = Stats (Column $samples 'privateMB') 1
            privateWorkingSetMB = Stats (Column $samples 'privateWorkingSetMB') 1
            cpuPercent          = Stats (Column $samples 'cpuPercent') 3
            cpuSecondsPerMinute = $(if ($span -gt 0) { [Math]::Round($cpuSeconds / $span, 3) } else { $null })
            handles             = Stats (Column $samples 'handles') 0
            threads             = Stats (Column $samples 'threads') 0
            gdiObjects          = Stats (Column $samples 'gdiObjects') 0
            userObjects         = Stats (Column $samples 'userObjects') 0
            wakeupsPerSecond    = Stats (Column $samples 'wakeupsPerSecond') 1
            gpuDedicatedMB      = $(if ($gpuSeen) { Stats (Column $samples 'gpuDedicatedMB') 1 } else { $null })
        }
        perProcess = $perProcess
        context = [ordered]@{
            dwmCpuPercent = Stats (Column $samples 'dwmCpuPercent') 3
            wakeups = $(if ($wakeNote) { $wakeNote } elseif ($Wakeups) { "context switches per second of the subject's threads, read every $WakeupsEvery s over about a second each" } else { 'not asked (-Wakeups)' })
            gpu = $(if ($gpuNote) { $gpuNote } elseif ($Gpu) { 'GPU Process Memory counters' } else { 'not asked (-Gpu)' })
        }
    }
}

# The result of one run: the summary and every sample.
function New-Result($m, [int]$run, $startup, [string]$layoutText, $version, $qt) {
    return [ordered]@{
        what    = $(if ($dry) { $WHAT_DRY } else { $WHAT })
        qt      = $qt
        system  = $machine.windows
        cpu     = $machine.cpuName
        machine = $machine
        method  = [ordered]@{
            settleSeconds = $Settle; minutes = $Minutes; intervalSeconds = $Interval; runs = $Runs
            treeEverySeconds = $TreeEvery; gpu = [bool]$Gpu; wakeups = [bool]$Wakeups; wakeupsEverySeconds = $WakeupsEvery
            elevated = $machine.elevated
            started = $(switch ($mode) { 'Stage' { 'fresh, by this script' } 'Attach' { 'already running' } 'Process' { 'already running' } default { 'dry run' } })
            settledAfter = $(if ($null -ne $startup) { 'services answer' } else { 'the script started measuring' })
            startup = $startup
            children = $script:subject.descend
            childrenLike = $script:subject.childLike
            folder = $script:subject.folder
            state = $(if ($mode -eq 'Stage') { if ($StateDir -eq 'user') { "the user's own" } else { 'fresh' } } else { 'as running' })
            layout = $layoutText
            dryRun = $dry
            doc = 'docs/lightness.md'
        }
        subject = [ordered]@{
            label = $script:subject.label
            version = $(if ($version) { $version } else { 'unknown' })
            processesSeen = (@($m.seen) | Sort-Object) -join ', '
            excludedChildren = (@($m.excluded) | Sort-Object) -join ', '
            note = $script:subject.note
            args = $HostArgs
        }
        run     = $run
        numbers = $m.numbers
        perProcess = $m.perProcess
        context = $m.context
        samples = $m.samples
    }
}

# Writes <label>-<run>.json and .csv; returns the JSON file's path.
function Save-Result($result) {
    $safeLabel = ($result.subject.label -replace '[^\w.-]+', '-').Trim('-')
    $file = Join-Path $Out ("{0}-{1}.json" -f $safeLabel, $result.run)
    $result | ConvertTo-Json -Depth 8 | Set-Content -Path $file -Encoding UTF8
    # Every sample as a row, for a spreadsheet or a plot.
    $csv = [IO.Path]::ChangeExtension($file, '.csv')
    $result.samples | ForEach-Object { [pscustomobject]$_ } | Export-Csv -Path $csv -NoTypeInformation -Encoding UTF8
    return $file
}

# --- A dry run's check: the files on disk have every field the method and
# tools/compare-measurements.py read, and the numbers the made-up file expects.
$CSV_COLUMNS = 'at', 'processes', 'workingSetMB', 'privateMB', 'privateWorkingSetMB', 'cpuPercent', 'handles', 'threads',
    'gdiObjects', 'userObjects', 'wakeupsPerSecond', 'gpuDedicatedMB', 'dwmCpuPercent'
$REQUIRED = 'what', 'qt', 'system', 'cpu', 'machine.cpuName', 'machine.cores', 'machine.logicalCpus', 'machine.ramGB',
    'machine.windows', 'machine.windowsBuild', 'machine.displays', 'machine.displayCount', 'machine.powerPlan',
    'machine.onBattery', 'machine.elevated', 'method.settleSeconds', 'method.minutes', 'method.intervalSeconds',
    'method.runs', 'method.settledAfter', 'method.layout', 'method.doc', 'subject.label', 'subject.version',
    'subject.processesSeen', 'run', 'numbers.cpuSecondsPerMinute', 'perProcess', 'samples'
$STATS = 'workingSetMB', 'privateMB', 'privateWorkingSetMB', 'cpuPercent', 'handles', 'threads', 'gdiObjects', 'userObjects',
    'wakeupsPerSecond', 'gpuDedicatedMB'

function Get-Field($object, [string]$path) {
    $v = $object
    foreach ($part in $path.Split('.')) {
        if ($null -eq $v) { return $null }
        $prop = $v.PSObject.Properties[$part]
        if (-not $prop) { return $null }
        $v = $prop.Value
    }
    return $v
}

function Test-Result([string]$file, $expect) {
    $bad = @()
    $j = Get-Content -LiteralPath $file -Raw | ConvertFrom-Json
    foreach ($f in $REQUIRED) { if ($null -eq (Get-Field $j $f)) { $bad += "missing $f" } }
    foreach ($s in $STATS) {
        foreach ($k in 'mean', 'median', 'p95', 'peak') { if ($null -eq (Get-Field $j "numbers.$s.$k")) { $bad += "missing numbers.$s.$k" } }
    }
    if (-not "$($j.what)".StartsWith('dry run')) { $bad += 'a dry run result must not read as a measurement' }
    $n = @($j.samples).Count
    if ($n -ne @($script:fake.samples).Count) { $bad += "$n samples, the made-up file has $(@($script:fake.samples).Count)" }
    $csv = [IO.Path]::ChangeExtension($file, '.csv')
    if (-not (Test-Path -LiteralPath $csv)) { $bad += "no $csv" } else {
        $rows = @(Import-Csv -LiteralPath $csv)
        if ($rows.Count -ne $n) { $bad += "the CSV has $($rows.Count) rows, not $n" }
        if ($rows.Count) {
            $have = @($rows[0].PSObject.Properties | ForEach-Object { $_.Name })
            foreach ($c in $CSV_COLUMNS) { if ($have -notcontains $c) { $bad += "the CSV has no column $c" } }
        }
    }
    if ($expect) {
        $seenNames = @("$($j.subject.processesSeen)" -split ', ' | Where-Object { $_ } | Sort-Object)
        $wantNames = @($expect.processesSeen | Sort-Object)
        if (($seenNames -join '|') -ne ($wantNames -join '|')) { $bad += "processes seen: $($seenNames -join ', '); expected $($wantNames -join ', ')" }
        foreach ($x in @($expect.excludedChildren)) {
            if ($x -and "$($j.subject.excludedChildren)" -notlike "*$x*") { $bad += "$x should be listed as an excluded child" }
        }
        foreach ($prop in $expect.medians.PSObject.Properties) {
            $got = Get-Field $j "numbers.$($prop.Name).median"
            if ($null -eq $got -or [Math]::Abs([double]$got - [double]$prop.Value) -gt 0.0015) { $bad += "numbers.$($prop.Name).median is $got, expected $($prop.Value)" }
        }
        foreach ($prop in $expect.means.PSObject.Properties) {
            $got = Get-Field $j "numbers.$($prop.Name).mean"
            if ($null -eq $got -or [Math]::Abs([double]$got - [double]$prop.Value) -gt 0.0015) { $bad += "numbers.$($prop.Name).mean is $got, expected $($prop.Value)" }
        }
    }
    return @($bad | ForEach-Object { "$([IO.Path]::GetFileName($file)): $_" })
}

if ($dry) {
    $machine = Get-Machine
    if (-not $Out) { $Out = Join-Path (Get-Location) 'lightness-dry-run' }
    New-Item -ItemType Directory -Force -Path $Out | Out-Null
    $script:fakeName = @{}
    foreach ($p in $script:fake.processes) { $script:fakeName[[int]$p.pid] = [string]$p.name }
    $startup = Wait-ServicesAnswer
    $bad = @(); $written = @()
    foreach ($s in $script:fake.subjects) {
        $script:subject = @{ label = [string]$s.label; names = @($s.names); folder = [string]$s.folder; descend = [bool]$s.descend
                             childLike = [string]$s.childLike; note = [string]$s.note }
        $m = Measure-Once 1
        $st = $null
        if ($s.folder) { $st = $startup }
        $file = Save-Result (New-Result $m 1 $st ([string]$s.layout) ([string]$s.version) 'n/a')
        $written += $file
        $bad += Test-Result $file $s.expect
    }
    $results = @($written | ForEach-Object { Get-Content -LiteralPath $_ -Raw | ConvertFrom-Json })
    $text = Write-Table $results
    Set-Content -Path (Join-Path $Out 'lightness.md') -Value $text -Encoding UTF8
    foreach ($r in $results) { if ($text -notlike "*| $($r.subject.label) | 1 |*") { $bad += "lightness.md has no row for $($r.subject.label)" } }
    if ($bad.Count) {
        $bad | ForEach-Object { Write-Output "FAIL $_" }
        exit 1
    }
    Write-Output "dry run: $($written.Count) results in $Out, every field and the expected numbers there"
    exit 0
}

# --- Start uShellNT, find the running one, or find the other shell's processes.
$machine = Get-Machine
$script:guard = $null
$script:bin = $null
$layoutText = $Layout
if ($mode -eq 'Stage') {
    $Stage = (Resolve-Path $Stage).Path.TrimEnd('\')
    $bin = if (Test-Path (Join-Path $Stage 'bin\ushellnt-guard.exe')) { Join-Path $Stage 'bin' } else { $Stage }
    $script:bin = $bin
    $guardExe = Join-Path $bin 'ushellnt-guard.exe'
    if (-not (Test-Path $guardExe)) { Write-Output "no ushellnt-guard.exe in $Stage or $Stage\bin"; exit 1 }
    if (-not $Label) { $Label = 'uShellNT' }
    $qt = Get-QtVersion $bin
    $version = (Get-Item (Join-Path $bin 'ushellnt.exe') -ErrorAction SilentlyContinue).VersionInfo.ProductVersion
    if (-not $version) { $version = (Get-Item $guardExe).VersionInfo.ProductVersion }
    if (Get-Process -Name ushellnt, ushellnt-guard -ErrorAction SilentlyContinue) {
        Write-Output 'uShellNT is running already: quit it first (ushellnt msg quit), so this run starts it fresh - or measure it as it is with -Attach.'
        exit 1
    }
    if (-not $layoutText) {
        if ($StateDir -eq 'user') { $layoutText = "the user's own layout" }
        elseif ($Preset) { $layoutText = "preset $Preset on a fresh state folder" }
        else { $layoutText = 'the default layout on a fresh state folder' }
    }
    $script:subject = @{ label = $Label; names = @(); folder = $bin; descend = $true; childLike = 'ushellnt*'; note = '' }
} elseif ($mode -eq 'Attach') {
    $hostProc = Get-Process -Name ushellnt -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $hostProc) { Write-Output 'uShellNT is not running: start it, or let this script start it fresh with -Stage.'; exit 1 }
    $hostPath = $null
    try { $hostPath = $hostProc.Path } catch { }
    if (-not $hostPath) { Write-Output 'cannot read where the running uShellNT is installed (an elevated shell? run this elevated too).'; exit 1 }
    $bin = Split-Path -Parent $hostPath
    $script:bin = $bin
    if (-not $Label) { $Label = 'uShellNT' }
    $qt = Get-QtVersion $bin
    $version = (Get-Item $hostPath).VersionInfo.ProductVersion
    if (-not $layoutText) { $layoutText = 'as running - not stated (pass -Layout)' }
    $script:subject = @{ label = $Label; names = @('ushellnt-guard', 'ushellnt'); folder = $bin; descend = $true; childLike = 'ushellnt*'; note = '' }
} else {
    if (-not $Label) { $Label = ($Process -join '+') }
    $qt = 'n/a'
    # The version of the first process found by the first name, where Windows tells it.
    $firstProc = Get-Process -Name ($Process[0] -replace '\.exe$', '') -ErrorAction SilentlyContinue | Select-Object -First 1
    $version = try { $firstProc.MainModule.FileVersionInfo.ProductVersion } catch { $null }
    if (-not $layoutText) { $layoutText = 'its own settings, as running - not stated (pass -Layout)' }
    $note = 'another shell, measured as running with its own settings; only the processes named'
    if ($Children) { $note += ' and the processes they started' }
    if (@($Process | Where-Object { ($_ -replace '\.exe$', '') -eq 'explorer' }).Count) {
        $note = 'explorer.exe also runs the desktop, File Explorer windows and shell extensions: an upper bound for the taskbar, not like for like with a dock and a menu bar'
    }
    $script:subject = @{ label = $Label; names = $Process; folder = $null; descend = [bool]$Children; childLike = $null; note = $note }
    if (-not (Get-Roots (Get-ProcessList))) { Write-Output "none of these is running: $($Process -join ', ')"; exit 1 }
}
if (-not $Out) { $Out = Join-Path (Get-Location) ('lightness-' + (Get-Date -Format 'yyyy-MM-dd')) }
New-Item -ItemType Directory -Force -Path $Out | Out-Null

$results = @()
for ($run = 1; $run -le $Runs; $run++) {
    $script:guard = $null
    $startup = $null
    if ($mode -eq 'Stage') {
        $oldState = $env:USHELLNT_STATE_DIR
        if ($StateDir -ne 'user') {
            $state = if ($StateDir) { $StateDir } else { Join-Path $env:TEMP "ushellnt-lightness-$PID-$run" }
            New-Item -ItemType Directory -Force -Path $state | Out-Null
            # No welcome panel: a fresh state would open it on the first start.
            Set-Content -Path (Join-Path $state 'welcome.ini') -Value "[General]`r`nshown=true" -Encoding ASCII
            $env:USHELLNT_STATE_DIR = $state
        }
        $argList = @($HostArgs | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } })
        $script:guard = if ($argList.Count) { Start-Process -FilePath $guardExe -ArgumentList $argList -PassThru } else { Start-Process -FilePath $guardExe -PassThru }
        $env:USHELLNT_STATE_DIR = $oldState
    }
    try {
        if ($mode -eq 'Stage' -or $mode -eq 'Attach') {
            Write-Host "Run ${run}: waiting for the services to answer (ushellnt msg startup)."
            $startup = Wait-ServicesAnswer
            if ($Preset) {
                $reply = Invoke-Msg @('preset', $Preset)
                if (-not $reply -or $script:msgExit -ne 0) { throw "preset ${Preset} was not put on: $reply" }
                [void](Invoke-Msg @('preset', 'keep'))
            }
        }
        $m = Measure-Once $run
    } finally {
        # Only the uShellNT this script started is stopped: never an attached
        # one, never another shell.
        if ($script:guard -and -not $script:guard.HasExited) {
            [void](Invoke-Msg @('quit'))
            if (-not $script:guard.WaitForExit(15000)) { Stop-Process -Id $script:guard.Id -Force -ErrorAction SilentlyContinue }
        }
    }
    $result = New-Result $m $run $startup $layoutText $version $qt
    $file = Save-Result $result
    Write-Output "Run ${run}: $file"
    $results += (Get-Content -LiteralPath $file -Raw | ConvertFrom-Json)
    if ($run -lt $Runs -and $mode -eq 'Stage') { Start-Sleep -Seconds 10 }
}
# The table of every result in the folder (other shells measured into it too).
$text = Write-Table (Read-Results $Out 'memory and CPU at rest')
Set-Content -Path (Join-Path $Out 'lightness.md') -Value $text -Encoding UTF8
Write-Output ''
Write-Output (Write-Table $results)

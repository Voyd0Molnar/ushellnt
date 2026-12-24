# SPDX-License-Identifier: MPL-2.0
# Which processor a program is for, and which this Windows runs on: shared by
# the packaging scripts (dot-sourced: . "$PSScriptRoot\pe.ps1"), so an arm64
# stage is never packed as x64, nor started on an x64 Windows.

# The machine a PE file (.exe, .dll) is built for: x64, arm64, x86, or the
# raw value in hex.
function Get-PeMachine([string]$file) {
    $s = [IO.File]::OpenRead($file)
    try {
        $b = New-Object byte[] 4096
        $n = $s.Read($b, 0, $b.Length)
    } finally { $s.Dispose() }
    if ($n -lt 0x40 -or $b[0] -ne 0x4D -or $b[1] -ne 0x5A) { return 'not-pe' }
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    if ($pe -lt 0 -or $pe + 6 -gt $n) { return 'not-pe' }
    return ConvertTo-ArchName ([BitConverter]::ToUInt16($b, $pe + 4))
}

function ConvertTo-ArchName([uint16]$machine) {
    switch ($machine) {
        0x8664 { return 'x64' }
        0xAA64 { return 'arm64' }
        0x014C { return 'x86' }
        default { return ('0x{0:X4}' -f $machine) }
    }
}

# The machine Windows itself runs on, also from an emulated x64 PowerShell on
# Windows on ARM (IsWow64Process2 tells the native one; Windows 10 1709+).
function Get-OsArch {
    if (-not ('UShellNT.NativeArch' -as [type])) {
        Add-Type -Namespace UShellNT -Name NativeArch -MemberDefinition @'
[DllImport("kernel32.dll", SetLastError = true)]
public static extern bool IsWow64Process2(IntPtr process, out ushort processMachine, out ushort nativeMachine);
'@
    }
    try {
        [uint16]$process = 0; [uint16]$native = 0
        $self = [Diagnostics.Process]::GetCurrentProcess().Handle
        if ([UShellNT.NativeArch]::IsWow64Process2($self, [ref]$process, [ref]$native)) {
            return ConvertTo-ArchName $native
        }
    } catch { }
    $a = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
    switch ($a) {
        'AMD64' { return 'x64' }
        'ARM64' { return 'arm64' }
        'x86' { return 'x86' }
        default { return "$a".ToLower() }
    }
}

# Whether this Windows can start a program built for $arch: its own machine,
# and x64 (and x86) on Windows 11 on ARM through emulation.
function Test-CanRun([string]$arch) {
    $os = Get-OsArch
    if ($arch -eq $os) { return $true }
    if ($os -eq 'x64' -and $arch -eq 'x86') { return $true }
    if ($os -eq 'arm64' -and ($arch -eq 'x64' -or $arch -eq 'x86')) { return $true }
    return $false
}

# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
#
# Test VM only: adds (or removes) the Virtual Display Driver's root device,
# so the VM has extra monitors to test screens, mixed scale and plugging.
# Never part of uShellNT or its packages.
#
#   vdd-install.ps1 -Driver <folder with MttVDD.inf> [-Count 1]
#   vdd-install.ps1 -Remove
#   vdd-install.ps1 -Count 2          (changes the number of monitors)
#   vdd-install.ps1 -Unplug / -Plug   (the device off / on: a monitor unplugged)
#
# The driver (github.com/VirtualDrivers/Virtual-Display-Driver, MIT) reads
# C:\VirtualDisplayDriver\vdd_settings.xml; the device is created the way
# devcon install does: SetupDiCreateDeviceInfo + DIF_REGISTERDEVICE, then
# UpdateDriverForPlugAndPlayDevices for the hardware id Root\MttVDD.

param(
    [string]$Driver,
    [int]$Count = 0,
    [switch]$Remove,
    [switch]$Unplug,
    [switch]$Plug
)

$ErrorActionPreference = 'Stop'
$hwid = 'Root\MttVDD'
$settingsDir = 'C:\VirtualDisplayDriver'

function Get-VddDevice {
    Get-PnpDevice -Class Display -ErrorAction SilentlyContinue |
        Where-Object { $_.HardwareID -contains $hwid }
}

if ($Remove) {
    foreach ($d in @(Get-VddDevice)) {
        & pnputil.exe /remove-device $d.InstanceId
    }
    $oem = & pnputil.exe /enum-drivers | Select-String -Context 1, 0 'MttVDD.inf'
    foreach ($m in $oem) {
        $name = ($m.Context.PreContext[0] -split ':\s*')[-1].Trim()
        if ($name -like 'oem*.inf') { & pnputil.exe /delete-driver $name /uninstall /force }
    }
    Write-Output 'removed'
    exit 0
}

if ($Unplug -or $Plug) {
    $d = Get-VddDevice | Select-Object -First 1
    if (-not $d) { Write-Error 'the virtual display device is not installed' }
    if ($Unplug) { Disable-PnpDevice -InstanceId $d.InstanceId -Confirm:$false }
    else { Enable-PnpDevice -InstanceId $d.InstanceId -Confirm:$false }
    Write-Output ($(if ($Unplug) { 'unplugged' } else { 'plugged' }))
    exit 0
}

if ($Count -gt 0) {
    New-Item -ItemType Directory -Force -Path $settingsDir | Out-Null
    $xmlPath = Join-Path $settingsDir 'vdd_settings.xml'
    if (-not (Test-Path $xmlPath)) {
        if (-not $Driver) { Write-Error "no $xmlPath and no -Driver to copy it from" }
        Copy-Item (Join-Path $Driver 'vdd_settings.xml') $xmlPath
    }
    $xml = [xml](Get-Content -Raw $xmlPath)
    $xml.vdd_settings.monitors.count = [string]$Count
    $xml.Save($xmlPath)
    Write-Output "monitors: $Count"
}

if (-not $Driver) {
    $d = Get-VddDevice | Select-Object -First 1
    if ($d -and $Count -gt 0) {
        Disable-PnpDevice -InstanceId $d.InstanceId -Confirm:$false
        Enable-PnpDevice -InstanceId $d.InstanceId -Confirm:$false
        Write-Output 'driver restarted'
    }
    exit 0
}

if (-not (Test-Path (Join-Path $Driver 'MttVDD.inf'))) { Write-Error "no MttVDD.inf in $Driver" }
# Installed from a local copy: the setup API is given a plain path (Resolve-Path
# on a share gives PowerShell's provider-qualified one, which it cannot find),
# and Windows' driver install, running as SYSTEM, cannot read the user's share.
New-Item -ItemType Directory -Force -Path $settingsDir | Out-Null
$local = Join-Path $settingsDir 'driver'
New-Item -ItemType Directory -Force -Path $local | Out-Null
foreach ($f in 'MttVDD.inf', 'MttVDD.cat', 'MttVDD.dll') { Copy-Item -Force (Join-Path $Driver $f) $local }
$inf = Join-Path $local 'MttVDD.inf'
$sig = Get-AuthenticodeSignature (Join-Path $local 'MttVDD.cat')
Write-Output "catalog signature: $($sig.Status) $($sig.SignerCertificate.Subject)"
if ($sig.Status -ne 'Valid') { Write-Error 'the driver catalog is not validly signed: stopped' }

$xmlPath = Join-Path $settingsDir 'vdd_settings.xml'
if (-not (Test-Path $xmlPath)) { Copy-Item (Join-Path $Driver 'vdd_settings.xml') $xmlPath }

if (Get-VddDevice) {
    Write-Output 'device already there: updating its driver'
}
else {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class VddSetup {
    [StructLayout(LayoutKind.Sequential)]
    struct SP_DEVINFO_DATA { public int cbSize; public Guid ClassGuid; public int DevInst; public IntPtr Reserved; }
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern IntPtr SetupDiCreateDeviceInfoList(ref Guid classGuid, IntPtr hwnd);
    [DllImport("setupapi.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool SetupDiCreateDeviceInfoW(IntPtr set, string name, ref Guid classGuid, string desc, IntPtr hwnd, int flags, ref SP_DEVINFO_DATA data);
    [DllImport("setupapi.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool SetupDiSetDeviceRegistryPropertyW(IntPtr set, ref SP_DEVINFO_DATA data, int property, byte[] buffer, int size);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiCallClassInstaller(int function, IntPtr set, ref SP_DEVINFO_DATA data);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
    const int DICD_GENERATE_ID = 1, SPDRP_HARDWAREID = 1, DIF_REGISTERDEVICE = 0x19;
    public static void Create(string hwid) {
        Guid display = new Guid("4d36e968-e325-11ce-bfc1-08002be10318");
        IntPtr set = SetupDiCreateDeviceInfoList(ref display, IntPtr.Zero);
        if (set == new IntPtr(-1)) throw new System.ComponentModel.Win32Exception();
        try {
            SP_DEVINFO_DATA data = new SP_DEVINFO_DATA();
            data.cbSize = Marshal.SizeOf(typeof(SP_DEVINFO_DATA));
            if (!SetupDiCreateDeviceInfoW(set, "Display", ref display, null, IntPtr.Zero, DICD_GENERATE_ID, ref data))
                throw new System.ComponentModel.Win32Exception();
            byte[] ids = System.Text.Encoding.Unicode.GetBytes(hwid + "\0\0");
            if (!SetupDiSetDeviceRegistryPropertyW(set, ref data, SPDRP_HARDWAREID, ids, ids.Length))
                throw new System.ComponentModel.Win32Exception();
            if (!SetupDiCallClassInstaller(DIF_REGISTERDEVICE, set, ref data))
                throw new System.ComponentModel.Win32Exception();
        } finally { SetupDiDestroyDeviceInfoList(set); }
    }
    [DllImport("newdev.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwnd, string hwid, string inf, int flags, out bool reboot);
    public static bool Install(string hwid, string inf) {
        bool reboot;
        if (!UpdateDriverForPlugAndPlayDevicesW(IntPtr.Zero, hwid, inf, 1, out reboot))
            throw new System.ComponentModel.Win32Exception();
        return reboot;
    }
}
'@
    [VddSetup]::Create($hwid)
    Write-Output 'device created'
}
if (-not ('VddSetup' -as [type])) {
    & pnputil.exe /add-driver $inf /install
}
else {
    $reboot = [VddSetup]::Install($hwid, $inf)
    Write-Output "driver installed$(if ($reboot) { ' (Windows asks for a restart)' })"
}
Get-VddDevice | Format-Table -AutoSize Status, FriendlyName, InstanceId | Out-String | Write-Output
Get-CimInstance -Namespace root\wmi -ClassName WmiMonitorBasicDisplayParams -ErrorAction SilentlyContinue |
    Measure-Object | ForEach-Object { Write-Output "monitors Windows sees: $($_.Count)" }

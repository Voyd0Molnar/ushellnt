# SPDX-License-Identifier: MPL-2.0
# A window that puts progress and a badge on its taskbar button
# (ITaskbarList3), to check that the dock shows them:
#   powershell -ExecutionPolicy Bypass -File taskbar-progress.ps1
# 0 -> 100 % in 10 s, then paused, error, indeterminate, 3 s each; a badge
# (the "information" icon, "Test badge") all along; then no progress, no
# badge, and the window closes.
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
[ComImport, Guid("ea1afb91-9e28-4b86-90e9-9e9f8a5eefaf"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface ITaskbarList3 {
    void HrInit(); void AddTab(IntPtr h); void DeleteTab(IntPtr h); void ActivateTab(IntPtr h); void SetActiveAlt(IntPtr h);
    void MarkFullscreenWindow(IntPtr h, [MarshalAs(UnmanagedType.Bool)] bool f);
    void SetProgressValue(IntPtr h, ulong done, ulong total);
    void SetProgressState(IntPtr h, int flags);
    void RegisterTab(IntPtr t, IntPtr m); void UnregisterTab(IntPtr t); void SetTabOrder(IntPtr t, IntPtr i);
    void SetTabActive(IntPtr t, IntPtr m, uint r);
    void ThumbBarAddButtons(IntPtr h, uint c, IntPtr b); void ThumbBarUpdateButtons(IntPtr h, uint c, IntPtr b);
    void ThumbBarSetImageList(IntPtr h, IntPtr l);
    void SetOverlayIcon(IntPtr h, IntPtr icon, [MarshalAs(UnmanagedType.LPWStr)] string description);
}
[ComImport, Guid("56fdf344-fd6d-11d0-958a-006097c9a090")] public class TaskbarList {}
// PowerShell cannot cast the COM object to the interface; C# can.
public static class Taskbar {
    static ITaskbarList3 list;
    public static void Init() { list = (ITaskbarList3)new TaskbarList(); list.HrInit(); }
    public static void Value(IntPtr h, ulong done, ulong total) { list.SetProgressValue(h, done, total); }
    public static void State(IntPtr h, int flags) { list.SetProgressState(h, flags); }
    public static void Badge(IntPtr h, IntPtr icon, string text) { list.SetOverlayIcon(h, icon, text); }
}
"@
$form = New-Object System.Windows.Forms.Form
$form.Text = "Progress test"
$form.Width = 360; $form.Height = 120
$form.Show()
function Wait($ms) { $end = [DateTime]::Now.AddMilliseconds($ms); while ([DateTime]::Now -lt $end) { [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 30 } }
Wait 1500   # the button exists
[Taskbar]::Init()
$h = $form.Handle
[Taskbar]::Badge($h, [System.Drawing.SystemIcons]::Information.Handle, "Test badge")
[Taskbar]::State($h, 2)                     # normal
for ($i = 0; $i -le 100; $i += 5) { [Taskbar]::Value($h, $i, 100); $form.Text = "Progress test $i%"; Wait 500 }
[Taskbar]::Value($h, 60, 100)
$form.Text = "Progress test: paused";        [Taskbar]::State($h, 8); Wait 3000
$form.Text = "Progress test: error";         [Taskbar]::State($h, 4); Wait 3000
$form.Text = "Progress test: indeterminate"; [Taskbar]::State($h, 1); Wait 3000
[Taskbar]::State($h, 0)
[Taskbar]::Badge($h, [IntPtr]::Zero, $null)
Wait 1500
$form.Close()

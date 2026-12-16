param([string]$out1, [string]$out2)
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public class TurnShot {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, UIntPtr e);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, IntPtr pid);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    public static void ForceForeground(IntPtr h) {
        uint foreThread = GetWindowThreadProcessId(GetForegroundWindow(), IntPtr.Zero);
        uint myThread = GetCurrentThreadId();
        if (foreThread != myThread) {
            AttachThreadInput(foreThread, myThread, true);
            SetForegroundWindow(h);
            AttachThreadInput(foreThread, myThread, false);
        } else { SetForegroundWindow(h); }
    }
}
"@

$h = [TurnShot]::FindWindow([NullString]::Value, "Toy Renderer")
if ($h -eq [IntPtr]::Zero) { Write-Output "NOWINDOW"; exit 1 }
[void][TurnShot]::ShowWindow($h, 9)      # SW_RESTORE
[TurnShot]::ForceForeground($h)
Start-Sleep -Milliseconds 900

# 第一视角
[void][TurnShot]::mouse_event(0x0008, 0, 0, 0, [UIntPtr]::Zero)
for ($i = 0; $i -lt 14; $i++) { [void][TurnShot]::mouse_event(0x0001, 25, 5, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 20 }
[void][TurnShot]::mouse_event(0x0010, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 600

$bounds = [System.Windows.Forms.SystemInformation]::VirtualScreen
$bmp = New-Object System.Drawing.Bitmap($bounds.Width, $bounds.Height)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen(0, 0, 0, 0, $bmp.Size)
$bmp.Save($out1, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
Write-Output "SHOT1"

# 第二视角
[void][TurnShot]::mouse_event(0x0008, 0, 0, 0, [UIntPtr]::Zero)
for ($i = 0; $i -lt 14; $i++) { [void][TurnShot]::mouse_event(0x0001, [uint32]::MaxValue - 29, 8, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 20 }
[void][TurnShot]::mouse_event(0x0010, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 600

$bmp2 = New-Object System.Drawing.Bitmap($bounds.Width, $bounds.Height)
$g2 = [System.Drawing.Graphics]::FromImage($bmp2)
$g2.CopyFromScreen(0, 0, 0, 0, $bmp2.Size)
$bmp2.Save($out2, [System.Drawing.Imaging.ImageFormat]::Png)
$g2.Dispose(); $bmp2.Dispose()
Write-Output "SHOT2"

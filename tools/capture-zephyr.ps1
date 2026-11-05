# Captures Zephyr's own window and posts real input to it.
#
# Two traps from AGENTS.md, both handled here:
#   * SetProcessDPIAware() first, or a 150% display reports a virtualised client
#     rect and PrintWindow crops the bitmap to it.
#   * GLFW reads the OS cursor every frame, so a posted WM_MOUSEMOVE does not move
#     ImGui's mouse. ClientToScreen + SetCursorPos must happen before the click.
param(
    [string]$ProfileHome = "$env:TEMP\bots8",
    [int]$Width = 0,
    [int]$Height = 0,
    [string]$Out = "$env:TEMP\bots8.png",
    [int]$ClickX = -1,
    [int]$ClickY = -1,
    [int]$Click2X = -1,
    [int]$Click2Y = -1,
    [int]$Click3X = -1,
    [int]$Click3Y = -1,
    [int]$WheelX = -1,
    [int]$WheelY = -1,
    [int]$WheelNotches = 0,
    [int]$RightClickX = -1,
    [int]$RightClickY = -1
)

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class W {
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out R r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref P p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ScreenToClient(IntPtr h, ref P p);
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out P p);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [StructLayout(LayoutKind.Sequential)] public struct R { public int L, T, Rt, B; }
    [StructLayout(LayoutKind.Sequential)] public struct P { public int X, Y; }
}
'@

[W]::SetProcessDPIAware() | Out-Null

$env:ZEPHYR_HOME = $ProfileHome
$env:ZEPHYR_DEV_BYPASS_GATE = "1"
$p = Start-Process -FilePath ".\build-vs\x64\Debug\Zephyr.exe" -PassThru
Start-Sleep -Seconds 9
$p.Refresh()
$hwnd = $p.MainWindowHandle
if ($hwnd -eq 0) { Write-Output "no window"; Stop-Process -Id $p.Id -Force; exit 1 }

if ($Width -gt 0 -and $Height -gt 0) {
    # HWND_TOPMOST, not HWND_TOP: CopyFromScreen copies whatever the desktop is
    # showing at the client's pixels, and a window that is merely "top" can sit
    # under Discord or a terminal. This bit the PRD pass once and produced a
    # screenshot of another application.
    [W]::SetWindowPos($hwnd, [IntPtr](-1), 60, 60, $Width, $Height, 0x0040) | Out-Null
    [W]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 900
}

$r = New-Object W+R
[W]::GetClientRect($hwnd, [ref]$r) | Out-Null
$cw = $r.Rt
$ch = $r.B
Write-Output ("client=" + $cw + "x" + $ch)

$pt = New-Object W+P
$pt.X = 0; $pt.Y = 0
[W]::ClientToScreen($hwnd, [ref]$pt) | Out-Null

function Invoke-LeftClick([int]$X, [int]$Y) {
    [W]::SetForegroundWindow($hwnd) | Out-Null
    [W]::SetCursorPos(($pt.X + $X), ($pt.Y + $Y)) | Out-Null
    Start-Sleep -Milliseconds 250
    $lp = (($Y -shl 16) -bor $X)
    [W]::PostMessage($hwnd, 0x0200, [IntPtr]::Zero, [IntPtr]$lp) | Out-Null
    Start-Sleep -Milliseconds 120
    [W]::PostMessage($hwnd, 0x0201, [IntPtr]1, [IntPtr]$lp) | Out-Null
    Start-Sleep -Milliseconds 120
    [W]::PostMessage($hwnd, 0x0202, [IntPtr]::Zero, [IntPtr]$lp) | Out-Null
    Start-Sleep -Milliseconds 700
}

if ($ClickX -ge 0 -and $ClickY -ge 0) { Invoke-LeftClick $ClickX $ClickY }
if ($Click2X -ge 0 -and $Click2Y -ge 0) { Invoke-LeftClick $Click2X $Click2Y }
if ($Click3X -ge 0 -and $Click3Y -ge 0) { Invoke-LeftClick $Click3X $Click3Y }

if ($RightClickX -ge 0 -and $RightClickY -ge 0) {
    [W]::SetForegroundWindow($hwnd) | Out-Null
    [W]::ShowWindow($hwnd, 5) | Out-Null
    Start-Sleep -Milliseconds 400
    [W]::SetCursorPos(($pt.X + $RightClickX), ($pt.Y + $RightClickY)) | Out-Null
    Start-Sleep -Milliseconds 250
    $lp = (($RightClickY -shl 16) -bor $RightClickX)
    [W]::PostMessage($hwnd, 0x0200, [IntPtr]::Zero, [IntPtr]$lp) | Out-Null
    Start-Sleep -Milliseconds 120
    [W]::PostMessage($hwnd, 0x0204, [IntPtr]2, [IntPtr]$lp) | Out-Null
    Start-Sleep -Milliseconds 120
    [W]::PostMessage($hwnd, 0x0205, [IntPtr]::Zero, [IntPtr]$lp) | Out-Null
    Start-Sleep -Milliseconds 700
}

if ($WheelX -ge 0 -and $WheelY -ge 0 -and $WheelNotches -ne 0) {
    [W]::SetForegroundWindow($hwnd) | Out-Null
    [W]::SetCursorPos(($pt.X + $WheelX), ($pt.Y + $WheelY)) | Out-Null
    Start-Sleep -Milliseconds 300
    for ($i = 0; $i -lt $WheelNotches; $i++) {
        $delta = -120
        $wp = (($delta -band 0xFFFF) -shl 16)
        $wx = New-Object W+P
        $wx.X = $pt.X + $WheelX; $wx.Y = $pt.Y + $WheelY
        $lp = (($wx.Y -shl 16) -bor ($wx.X -band 0xFFFF))
        [W]::PostMessage($hwnd, 0x020A, [IntPtr]$wp, [IntPtr]$lp) | Out-Null
        Start-Sleep -Milliseconds 140
    }
    Start-Sleep -Milliseconds 500
}

# Pin it again immediately before the grab: the 9s startup wait is long enough
# for another window to take the foreground on its own.
[W]::SetWindowPos($hwnd, [IntPtr](-1), 0, 0, 0, 0, 0x0003) | Out-Null
[W]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds 300
$bmp = New-Object System.Drawing.Bitmap $cw, $ch
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($pt.X, $pt.Y, 0, 0, (New-Object System.Drawing.Size($cw, $ch)))
$bmp.Save($Out)
$g.Dispose(); $bmp.Dispose()
Write-Output ("saved " + $Out)

$p.CloseMainWindow() | Out-Null
# Wait for the graceful shutdown to finish before the next launch: the app's
# single-instance guard makes a second start exit immediately, which the next
# capture in a batch reads as "no window".
if (-not $p.WaitForExit(8000)) {
    Stop-Process -Id $p.Id -Force
    $p.WaitForExit(3000) | Out-Null
}

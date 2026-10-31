# Reproduce the Debug build's shutdown path deterministically:
#   launch, let it render, post WM_CLOSE, report the process exit code.
# No login is attempted (bots.auto_start is false in the copied profile).
param(
    [string]$Root = "$env:LOCALAPPDATA\Temp\opencode\ui-home",
    [int]$RunSeconds = 6
)

$exe = Join-Path $PSScriptRoot '..\build-vs\x64\Debug\Sylphie.exe'
if (-not (Test-Path $exe)) { throw "no exe at $exe" }

$env:SYLPHIE_DEV_BYPASS_GATE = '1'
$env:SYLPHIE_HOME = $Root

$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Seconds $RunSeconds
# A Process object caches MainWindowHandle from its first read; without this the
# handle can still be "0" even though the window is up, and the post goes nowhere
# (or the argument conversion throws).
$proc.Refresh()

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class W {
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
"@
[W]::PostMessage($proc.MainWindowHandle, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null

if (-not $proc.WaitForExit(60000)) {
    $proc.Kill()
    Write-Host "TIMEOUT: window never closed"
}
$proc.Refresh()
$code = $proc.ExitCode
Write-Host ("exit code: 0x{0:X8} ({1})" -f $code, $code)

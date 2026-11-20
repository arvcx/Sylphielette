param(
    [Parameter(Mandatory)]
    [string]$ZephyrExe
)

$ErrorActionPreference = 'Stop'
$executable = Get-Item -LiteralPath $ZephyrExe
if ($executable.PSIsContainer -or $executable.Name -ne 'Zephyr.exe') {
    throw 'Select a Zephyr.exe file.'
}

$restarts = [System.Collections.Generic.Queue[TimeSpan]]::new()
$clock = [System.Diagnostics.Stopwatch]::StartNew()
$window = [TimeSpan]::FromMinutes(10)
while ($true) {
    $process = Start-Process -FilePath $executable.FullName -WorkingDirectory $executable.DirectoryName -WindowStyle Normal -PassThru
    try {
        $process.WaitForExit()
        $exitCode = $process.ExitCode
    } finally {
        $process.Dispose()
    }

    # Normal exit and startup refusals must not start another process.
    if ($exitCode -ge 0 -and $exitCode -le 3) { exit $exitCode }

    $now = $clock.Elapsed
    while ($restarts.Count -gt 0 -and $now - $restarts.Peek() -ge $window) {
        [void]$restarts.Dequeue()
    }
    if ($restarts.Count -ge 3) {
        Write-Warning 'Zephyr crashed repeatedly. Restart limit reached.'
        exit $exitCode
    }

    $delay = 2 * [Math]::Pow(2, $restarts.Count)
    Write-Warning "Zephyr exited with code $exitCode. Restarting in $delay seconds."
    Start-Sleep -Seconds $delay
    $restarts.Enqueue($clock.Elapsed)
}

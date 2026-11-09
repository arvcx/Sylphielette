# Capture a Lucifer login and short world session through the existing
# GrowTrace launcher. The launcher owns preflight, certificate setup, hosts
# backup/restore, relay lifetime, and analysis; keep that logic in one place.
[CmdletBinding()]
param(
    [ValidateRange(1, 120)][int]$Minutes = 15,
    [switch]$Restore,
    [switch]$AnalyzeOnly,
    [switch]$NoPause
)
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent (Split-Path -Parent $PSCommandPath)
$growTraceRoot = Join-Path (Split-Path -Parent $projectRoot) 'GrowTrace'
$launcher = Join-Path $growTraceRoot 'Tools\capture.ps1'
$captures = Join-Path $growTraceRoot 'captures'
if (-not (Test-Path -LiteralPath $launcher)) {
    throw "GrowTrace launcher tidak ditemukan: $launcher"
}

if ($Restore) {
    & $launcher -Restore -NoPause:$NoPause
    exit $LASTEXITCODE
}

if ($AnalyzeOnly) {
    $latest = Get-ChildItem -LiteralPath $captures -Filter 'lucifer-trace-*.log' `
        -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending |
        Select-Object -First 1
    if (-not $latest) { throw 'Belum ada capture Lucifer untuk dianalisis.' }
    $web = Join-Path $captures ($latest.Name -replace '^lucifer-trace-', 'lucifer-web-')
    $arguments = @('-AnalyzeOnly', '-Trace', $latest.FullName)
    if (Test-Path -LiteralPath $web) { $arguments += @('-WebLog', $web) }
    if ($NoPause) { $arguments += '-NoPause' }
    & $launcher @arguments
    exit $LASTEXITCODE
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$trace = Join-Path $captures "lucifer-trace-$stamp.log"
$web = Join-Path $captures "lucifer-web-$stamp.log"
Write-Host 'Setelah GrowTrace siap, buka Lucifer lalu login satu bot, masuk dunia, dan gerak sekali.'
Write-Host 'Jendela GrowTrace masih menyebut Growtopia; untuk sesi ini gunakan Lucifer.'
Write-Host 'Trace memuat token sesi. Simpan lokal dan bagikan hanya hasil yang sudah disensor.'
& $launcher -Minutes $Minutes -Trace $trace -WebLog $web -NoPause:$NoPause
exit $LASTEXITCODE

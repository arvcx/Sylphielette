# Produce an unsigned BLA candidate from an xollvm build. This is not a release gate.
param(
    [Parameter(Mandatory=$true)][string]$BlaCli,
    [Parameter(Mandatory=$true)][string]$Output,
    [string]$InputExe = ''
)
$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($InputExe)) {
    $InputExe = Join-Path (Split-Path -Parent $PSScriptRoot) 'build-vs\x64\ReleaseXollvm\Zephyr.exe'
}
$inputPath = (Resolve-Path -LiteralPath $InputExe).Path
$cliPath = (Resolve-Path -LiteralPath $BlaCli).Path
$outputPath = [IO.Path]::GetFullPath($Output)
if (Test-Path -LiteralPath $outputPath) { throw "Output already exists: $outputPath" }
if ((Get-AuthenticodeSignature -LiteralPath $inputPath).Status -ne 'NotSigned') {
    throw 'Input must be unsigned. BLA preserves signed PE files without hardening them.'
}
$package = Get-Content -Raw -LiteralPath (Join-Path (Split-Path (Split-Path $cliPath -Parent) -Parent) 'package.json') | ConvertFrom-Json
if ($package.name -ne 'bla-agents' -or $package.version -ne '3.7.0') { throw 'Expected bla-agents 3.7.0.' }
$node = Get-Command node -ErrorAction Stop
$scratch = Join-Path ([IO.Path]::GetTempPath()) ('zephyr-bla-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $scratch | Out-Null
$candidate = Join-Path $scratch 'Zephyr.exe'
$before = (Get-FileHash -LiteralPath $inputPath -Algorithm SHA256).Hash
Push-Location -LiteralPath $scratch
try {
    & $node.Source $cliPath protect $inputPath --output $candidate --intensity balanced --seed zephyr-bla-3.7.0
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $candidate)) { throw 'BLA protect failed.' }
    if ((Get-FileHash -LiteralPath $candidate -Algorithm SHA256).Hash -eq $before) { throw 'BLA did not change the executable.' }
    & $node.Source $cliPath verify $candidate $inputPath
    if ($LASTEXITCODE -ne 0) { throw 'BLA structural verification failed.' }
    if ((Get-FileHash -LiteralPath $inputPath -Algorithm SHA256).Hash -ne $before) { throw 'Input changed during protection.' }
    if ((Get-AuthenticodeSignature -LiteralPath $candidate).Status -ne 'NotSigned') { throw 'Unexpected candidate signature.' }
    Copy-Item -LiteralPath $candidate -Destination $outputPath -ErrorAction Stop
    Write-Host "Candidate: $outputPath"
    Write-Warning 'Runtime equivalence has not been verified. Do not sign or ship without testing this exact candidate.'
} finally {
    Pop-Location
}

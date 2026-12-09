$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

Write-Host 'Zephyr Release Builder (Windows x64)' -ForegroundColor Cyan
Write-Host '  1. MSVC'
Write-Host '  2. LLVM / xollvm (protected build + tests)'
Write-Host '  Q. Cancel'

do {
    $choice = (Read-Host 'Select toolchain').Trim()
} until ($choice -in '1', '2', 'Q')
if ($choice -eq 'Q') { exit 0 }

while ($true) {
    $version = (Read-Host 'Version (example 1.0.4, Q to cancel)').Trim()
    if ($version -eq 'Q') { exit 0 }
    if ($version -match '\A(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})\z') {
        $parts = $version.Split('.') | ForEach-Object { [int]$_ }
        if (($parts | Measure-Object -Maximum).Maximum -le 65535) { break }
    }
    Write-Host 'Enter three numbers from 0 to 65535, without leading zeroes.' -ForegroundColor Yellow
}

$configuration = if ($choice -eq '1') { 'Release' } else { 'ReleaseXollvm' }
$exe = Join-Path $root "build-vs\x64\$configuration\Zephyr.exe"
Write-Host ""
Write-Host "Configuration  $configuration"
Write-Host "Version        $version"
Write-Host "Output         $exe"
if ((Read-Host 'Start build? [y/N]') -ne 'y') { exit 0 }

$env:ZephyrVersionMajor = [string]$parts[0]
$env:ZephyrVersionMinor = [string]$parts[1]
$env:ZephyrVersionPatch = [string]$parts[2]

Push-Location -LiteralPath $root
try {
    if ($choice -eq '1') {
        $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
        if (!(Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio Installer was not found.' }
        $msbuild = & $vswhere -latest -products '*' -requires Microsoft.Component.MSBuild `
            Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find 'MSBuild\Current\Bin\MSBuild.exe' |
            Select-Object -First 1
        if (!$msbuild) { throw 'Install Visual Studio with the C++ desktop workload.' }
        & $msbuild 'vs\Zephyr.vcxproj' /p:Configuration=Release /p:Platform=x64 /m:4 /v:minimal /nologo
    } else {
        & "$PSScriptRoot\build-release-olllvm.bat" --no-pause
    }
    if ($LASTEXITCODE -ne 0) { throw "The build failed (exit code $LASTEXITCODE)." }
    if (!(Test-Path -LiteralPath $exe)) { throw "Executable not found: $exe" }
    $builtVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo($exe).ProductVersion
    if ($builtVersion -ne $version) { throw "Expected version $version, found '$builtVersion' in the executable." }
    Write-Host "Zephyr $builtVersion is ready at $exe" -ForegroundColor Green
} catch {
    Write-Host $_.Exception.Message -ForegroundColor Red
    exit 1
} finally {
    Pop-Location
}

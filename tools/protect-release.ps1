# Protects a Release build, and shows what the protection bought.
#
# Two stages, both optional and both release-only:
#
#   1. The leak report (always). It counts the strings in the binary that
#      name a feature, a Lua API, a protocol literal or a licence error. That
#      is the number that matters: packing the code hides nothing while the
#      product's shape is written in plain text inside the image.
#
#   2. An external protector (VMProtect, Themida, ...), when one is
#      configured. The project's own hardening (Directory.Build.props) already
#      does /GL + /LTCG, /OPT:REF + /OPT:ICF, /Brepro, no PDB, CFG and ASLR,
#      and it deliberately refuses a packer: a packed image unpacks itself in
#      memory for anyone who asks, and it breaks Authenticode. A commercial
#      protector is the same trade with a licence attached, so it is opt-in
#      here rather than baked into the build.
#
# The protected output is re-signed afterwards: the protector rewrites the
# image, so the signature has to be applied to the *protected* file or the
# shipped binary is unsigned (and Windows then treats it as unknown).
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\protect-release.ps1 `
#       [-Exe build-vs\x64\Release\Zephyr.exe] [-OutDir dist\protected]
#
# Environment:
#   ZEPHYR_PROTECTOR      path to the protector's console binary
#                         (VMProtect_Con.exe). Unset = report only.
#   ZEPHYR_PROTECTOR_ARGS  extra arguments for it, e.g. a project file.
#   ARVC_PFX_PASSWORD     the Authenticode password, for the re-sign.
#
# ASCII only on purpose: Windows PowerShell reads a .ps1 without a BOM as
# the ANSI code page, so a non-ASCII character in a comment turns into
# mojibake (and a stray byte can break the parse).

param(
    [string]$Exe = "",
    [string]$OutDir = ""
)
$ErrorActionPreference = "Stop"

# $PSScriptRoot is empty under some hosts; MyInvocation always knows.
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
if ([string]::IsNullOrWhiteSpace($scriptDir)) {
    $scriptDir = (Get-Location).Path
}
$root = Split-Path -Parent $scriptDir
if ([string]::IsNullOrWhiteSpace($root)) {
    $root = (Get-Location).Path
}

if ([string]::IsNullOrWhiteSpace($Exe)) {
    $Exe = Join-Path $root "build-vs\x64\Release\Zephyr.exe"
}
if (-not (Test-Path $Exe)) {
    throw "no exe at $Exe -- build Release first"
}
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $root "dist\protected"
}

# Only a Release build goes through this. A Debug build has full symbols and
# every debug string, and protecting it would protect nothing.
if ($Exe -notmatch '(?i)release') {
    Write-Warning "the exe path does not look like a Release build ($Exe)"
}

$node = Get-Command node -ErrorAction SilentlyContinue
if (-not $node) {
    throw "node is needed for the leak report"
}
$report = Join-Path $root "tools\leak-report.js"

Write-Host "== before ==" -ForegroundColor Cyan
& $node.Source $report $Exe
$before = $LASTEXITCODE

$protected = $Exe
$after = $before
$protector = $env:ZEPHYR_PROTECTOR
if (-not [string]::IsNullOrWhiteSpace($protector)) {
    if (-not (Test-Path $protector)) {
        throw "ZEPHYR_PROTECTOR points at $protector, which does not exist"
    }
    New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
    $protected = Join-Path $OutDir (Split-Path -Leaf $Exe)
    Write-Host "== protecting ==" -ForegroundColor Cyan
    $protectorArgs = @($Exe, $protected)
    if (-not [string]::IsNullOrWhiteSpace($env:ZEPHYR_PROTECTOR_ARGS)) {
        $protectorArgs += $env:ZEPHYR_PROTECTOR_ARGS.Split(' ')
    }
    & $protector @protectorArgs
    if ($LASTEXITCODE -ne 0) {
        throw "the protector failed with exit code $LASTEXITCODE"
    }
    # The protector rewrote the image, so the signature has to go on the new
    # file: a signed-then-protected binary carries a signature that no longer
    # matches its bytes.
    $pfx = $env:ARVC_PFX_PASSWORD
    if (-not [string]::IsNullOrWhiteSpace($pfx)) {
        & (Join-Path $root "tools\sign-zephyr.ps1") -Exe $protected -PfxPassword $pfx
    } else {
        Write-Warning "ARVC_PFX_PASSWORD is not set: the protected binary is unsigned"
    }
    Write-Host "== after ==" -ForegroundColor Cyan
    & $node.Source $report $protected
    $after = $LASTEXITCODE
    Write-Host "protected binary: $protected"
} else {
    Write-Host "ZEPHYR_PROTECTOR is not set: report only, nothing was protected." -ForegroundColor Yellow
}

if ($before -eq 0 -and $after -eq 0) {
    Write-Host "the binary still names its features in the clear" -ForegroundColor Yellow
    exit 1
}
Write-Host "done" -ForegroundColor Green
exit 0

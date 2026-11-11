# Builds a production release inventory: hashes every artifact, signs the
# release manifest, and refuses to call the output a production release when
# the Authenticode step did not fully succeed.
#
# A compilation that succeeded while signing failed is NOT a production
# release; this script is the gate that says so in one place.
#
# Prerequisites:
#   - the release build present (build-vs\x64\Release\Zephyr.exe by default;
#     pass -Exe for the protected build in build-vs\x64\ReleaseXollvm)
#   - ARVC_PFX_PASSWORD set, tools\Arvc.pfx present (Authenticode)
#   - ARVC_RELEASE_KEY set to the release private key PEM (manifest signing);
#     the license server's license_private.pem is the current keypair
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\make-release.ps1 [-OutDir dist\release] [-Exe <path>]

param(
    [string]$OutDir = "",
    [string]$Exe = ""
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot | Split-Path -Parent
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $root "dist\release"
}

if ([string]::IsNullOrWhiteSpace($Exe)) {
    $Exe = Join-Path $root "build-vs\x64\Release\Zephyr.exe"
}
if (-not (Test-Path -LiteralPath $Exe)) {
    throw "not found: $Exe - build the release first"
}
$exe = (Resolve-Path -LiteralPath $Exe).Path

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

# ---- 1. Authenticode: sign, then verify (verify is built into the script;
#         a signature that does not verify fails the script). ----------------
$signScript = Join-Path $PSScriptRoot "sign-zephyr.ps1"
& powershell -ExecutionPolicy Bypass -File $signScript -Exe $exe
if ($LASTEXITCODE -ne 0) {
    throw "Authenticode signing failed ($LASTEXITCODE). This is NOT a production release."
}
Write-Host "Authenticode: signed and verified."

# ---- 2. Version: read from the binary's own version constant source. ------
$versionHeader = Join-Path $root "src\Core\Version.hpp"
$version = "0.0.0"
if (Test-Path -LiteralPath $versionHeader) {
    $define = Select-String -Path $versionHeader -Pattern 'ZEPHYR_VERSION_STRING\s+"([^"]+)"' |
        Select-Object -First 1
    if ($define) { $version = $define.Matches[0].Groups[1].Value }
}

# ---- 3. Signed manifest. ---------------------------------------------------
$manifestOut = Join-Path $OutDir "release-manifest.json"
$node = "node"
if (-not (Get-Command $node -ErrorAction SilentlyContinue)) {
    throw "node is required to sign the release manifest"
}
$assetUrl = $env:ARVC_RELEASE_ASSET_URL
$assetArgs = @("--asset", "windows=$exe")
if (-not [string]::IsNullOrWhiteSpace($assetUrl)) {
    $assetArgs += @("--asset-url", "windows=$assetUrl")
}
& $node (Join-Path $PSScriptRoot "sign-release-manifest.mjs") `
    --version $version @assetArgs --out $manifestOut
if ($LASTEXITCODE -ne 0) {
    throw "manifest signing failed ($LASTEXITCODE). This is NOT a production release."
}

# ---- 4. Inventory: one sha256 line per shipped artifact. -------------------
$inventory = Join-Path $OutDir "RELEASE-INVENTORY.txt"
$items = @($exe, $manifestOut)
$lines = @("Zephyr release inventory - $version - $(Get-Date -AsUTC -Format 'yyyy-MM-ddTHH:mm:ssZ')")
foreach ($item in $items) {
    $hash = (Get-FileHash -LiteralPath $item -Algorithm SHA256).Hash.ToLowerInvariant()
    $lines += "$hash  $(Split-Path -Leaf $item)  ($((Get-Item -LiteralPath $item).Length) bytes)"
}
$lines | Set-Content -Encoding utf8 $inventory

Write-Host ""
Write-Host "production release staged: $OutDir"
Get-Content $inventory | ForEach-Object { Write-Host "  $_" }

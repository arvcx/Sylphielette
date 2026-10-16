# Signs a Sylphie build so Windows shows the publisher as "Arvc".
#
# A self-signed certificate only shows "Arvc" on a machine where the matching
# public certificate is installed in Trusted Root + Trusted Publishers. On any
# other machine Windows shows "Unknown Publisher" (or a warning), because it
# cannot build a chain to a trust anchor it knows. Run setup-arvc-cert.ps1
# (as administrator, once per machine) to install the trust; then sign.
#
# Usage:
#   $env:ARVC_PFX_PASSWORD = "..."        # the pfx password, never stored here
#   powershell -ExecutionPolicy Bypass -File tools\sign-sylphie.ps1 [path\to\Sylphie.exe]
# Defaults to build-vs\x64\Release\Sylphie.exe.

param(
    [string]$Exe = "",
    [string]$PfxPassword = "",
    [switch]$Verify
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot | Split-Path -Parent

# The pfx password comes from the environment or the caller. The default used to
# be a literal, which put the password of a private key in a committed file.
if ([string]::IsNullOrWhiteSpace($PfxPassword)) {
    $PfxPassword = $env:ARVC_PFX_PASSWORD
}
if ([string]::IsNullOrWhiteSpace($PfxPassword)) {
    throw "set ARVC_PFX_PASSWORD (or pass -PfxPassword) - it is not stored in this repo"
}

if ([string]::IsNullOrWhiteSpace($Exe)) {
    $Exe = Join-Path $root "build-vs\x64\Release\Sylphie.exe"
}
if (-not (Test-Path -LiteralPath $Exe)) {
    throw "not found: $Exe (build Release first)"
}

$pfx = Join-Path $PSScriptRoot "Arvc.pfx"
if (-not (Test-Path -LiteralPath $pfx)) {
    throw "missing $pfx - run setup-arvc-cert.ps1 first"
}

# Locate signtool from the Windows SDK.
$signtool = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe"
if (-not (Test-Path -LiteralPath $signtool)) {
    $signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue |
        Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $signtool) {
    throw "signtool.exe not found - install the Windows SDK"
}

# Timestamp so the signature stays valid after the certificate expires. A
# signature without a timestamp is considered valid only while the cert lives.
& $signtool sign /fd SHA256 /f $pfx /p $PfxPassword /tr http://timestamp.digicert.com /td SHA256 $Exe
if ($LASTEXITCODE -ne 0) {
    # A timestamp server can be unreachable; sign without it rather than fail.
    Write-Warning "timestamped signing failed ($LASTEXITCODE); retrying without a timestamp"
    & $signtool sign /fd SHA256 /f $pfx /p $PfxPassword $Exe
    if ($LASTEXITCODE -ne 0) {
        throw "signtool failed with exit code $LASTEXITCODE"
    }
}

if ($Verify) {
    # verify writes to stderr, which MSBuild treats as an error and turns into a
    # spurious warning. It is informational only, so it is opt-in.
    & $signtool verify /pa /v $Exe 2>&1 | ForEach-Object { Write-Host $_ }
    if ($LASTEXITCODE -ne 0) {
        Write-Warning "verify reported an untrusted chain - run tools\setup-arvc-cert.ps1 (as admin) to make Windows show the publisher as Arvc"
    }
}
Write-Host "signed: $Exe"
exit 0

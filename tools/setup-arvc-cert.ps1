# One-time setup: creates the "Arvc" self-signed code-signing certificate and
# installs its trust so this machine shows the publisher as "Arvc" instead of
# "Unknown Publisher".
#
# MUST run as administrator: installing into the machine Trusted Root store
# needs elevation. Installing into the per-user Trusted Root store is enough to
# make the UAC publisher read "Arvc" on THIS account's machine, but the machine
# store is what makes it hold for every user on the PC.
#
# Usage (elevated prompt):
#   $env:ARVC_PFX_PASSWORD = "..."        # the pfx password, never stored here
#   powershell -ExecutionPolicy Bypass -File tools\setup-arvc-cert.ps1

$ErrorActionPreference = "Stop"

$isAdmin = (New-Object Security.Principal.WindowsPrincipal(
    [Security.Principal.WindowsIdentity]::GetCurrent())
).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    throw "run this from an elevated PowerShell (Run as administrator)"
}

$tools = $PSScriptRoot
$pfx = Join-Path $tools "Arvc.pfx"
$cer = Join-Path $tools "Arvc.cer"
# Read from the environment, never a literal: this file is committed and the pfx
# it protects is not.
$pfxPassword = $env:ARVC_PFX_PASSWORD

if (-not (Test-Path -LiteralPath $pfx)) {
    if ([string]::IsNullOrWhiteSpace($pfxPassword)) {
        throw "set ARVC_PFX_PASSWORD to the password the new .pfx should have (nothing is stored in this repo)"
    }
    Write-Host "creating a new CN=Arvc code-signing certificate..."
    $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject "CN=Arvc" `
        -FriendlyName "Arvc Code Signing" -CertStoreLocation "Cert:\CurrentUser\My" `
        -KeyUsage DigitalSignature -KeyAlgorithm RSA -KeyLength 4096 `
        -NotAfter (Get-Date).AddYears(5) -HashAlgorithm SHA256
    $secure = ConvertTo-SecureString $pfxPassword -AsPlainText -Force
    Export-PfxCertificate -Cert "Cert:\CurrentUser\My\$($cert.Thumbprint)" -FilePath $pfx -Password $secure -Force | Out-Null
    Export-Certificate -Cert $cert -FilePath $cer -Force | Out-Null
    $cert.Thumbprint | Out-File -Encoding ascii (Join-Path $tools "arvc-thumbprint.txt")
}

# Trust the certificate machine-wide so every user and the UAC prompt accept it.
Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\Root | Out-Null
Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher | Out-Null

Write-Host "Arvc certificate trusted on this machine (LocalMachine Root + TrustedPublisher)."
Write-Host "Sign a build with: powershell -ExecutionPolicy Bypass -File tools\sign-sylphie.ps1"

# Sends a Discord DM to the owner when an agent finishes a task.
# Reads DISCORD_BOT_TOKEN + ADMIN_IDS from the license server .env.
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$Message,
    [string]$EnvFile = "C:\Users\Oka\Desktop\Project\luminous-license-server\.env"
)

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

if (-not (Test-Path -LiteralPath $EnvFile)) {
    Write-Error "env file not found: $EnvFile"
    exit 1
}

$token = $null
$recipient = $null
foreach ($line in Get-Content -LiteralPath $EnvFile) {
    if ($line -match '^\s*DISCORD_BOT_TOKEN\s*=\s*(.+?)\s*$') { $token = $Matches[1] }
    if ($line -match '^\s*ADMIN_IDS\s*=\s*(.+?)\s*$') { $recipient = ($Matches[1] -split ',')[0].Trim() }
}

if (-not $token) { Write-Error "DISCORD_BOT_TOKEN missing in env"; exit 1 }
if (-not $recipient) { Write-Error "ADMIN_IDS missing in env"; exit 1 }

$headers = @{ Authorization = "Bot $token" }

# Open (or reuse) the DM channel with the recipient, then post the message.
$dmBody = @{ recipient_id = $recipient } | ConvertTo-Json -Compress
$dm = Invoke-RestMethod -Method Post -Uri "https://discord.com/api/v10/users/@me/channels" `
    -Headers $headers -ContentType "application/json" -Body $dmBody
$channelId = $dm.id

# Discord rejects messages over 2000 chars.
if ($Message.Length -gt 1900) { $Message = $Message.Substring(0, 1900) + "...(truncated)" }

$msgBody = @{ content = $Message } | ConvertTo-Json -Compress
Invoke-RestMethod -Method Post -Uri "https://discord.com/api/v10/channels/$channelId/messages" `
    -Headers $headers -ContentType "application/json" -Body $msgBody | Out-Null

Write-Output "sent to $recipient"

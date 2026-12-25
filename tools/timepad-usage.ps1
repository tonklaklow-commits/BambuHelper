# Sends Claude Code's 5-hour and weekly usage to a TimePad on your Wi-Fi.
#
# Set up once:  powershell -ExecutionPolicy Bypass -File timepad-usage.ps1 -Install 192.168.1.50
#               (use the IP shown on the TimePad's Claude page)
# Undo:         remove "statusLine" from .claude\settings.json in your user folder.
#
# It sends only two percentages and their reset times, only to that address.
param([string]$Install, [string]$Ip)

if ($Install) {
    $ErrorActionPreference = 'Stop'
    $parsed = $null
    if (-not [Net.IPAddress]::TryParse($Install, [ref]$parsed)) { Write-Host "Not an IP address: $Install"; exit 1 }
    $dir = Join-Path $env:USERPROFILE '.claude'
    $settingsPath = Join-Path $dir 'settings.json'
    $target = Join-Path $dir 'timepad-usage.ps1'
    New-Item -ItemType Directory -Force $dir | Out-Null

    $settings = New-Object PSObject
    if (Test-Path $settingsPath) {
        $raw = [IO.File]::ReadAllText($settingsPath)
        if ($raw.Trim()) { $settings = $raw | ConvertFrom-Json }
        if ($settings.statusLine -and "$($settings.statusLine.command)" -notlike '*timepad-usage.ps1*') {
            Write-Host 'You already have a custom Claude Code status line. Nothing was changed.'
            exit 1
        }
        Copy-Item $settingsPath "$settingsPath.timepad-backup" -Force
    }
    if ((Resolve-Path $PSCommandPath).Path -ne $target) { Copy-Item $PSCommandPath $target -Force }
    $cmd = 'powershell -NoProfile -ExecutionPolicy Bypass -File "' + $target.Replace('\', '/') + '" -Ip ' + $Install
    $line = New-Object PSObject -Property @{ type = 'command'; command = $cmd }
    $settings | Add-Member -NotePropertyName statusLine -NotePropertyValue $line -Force
    [IO.File]::WriteAllText($settingsPath, ($settings | ConvertTo-Json -Depth 100))
    Write-Host "Done. Restart Claude Code and send it a message; TimePad at $Install will update."
    exit 0
}

# Status line mode: Claude Code pipes session JSON in and shows what we print.
$data = $input | Out-String | ConvertFrom-Json
$five = $data.rate_limits.five_hour
$week = $data.rate_limits.seven_day
$body = @{}
$text = @()
if ($null -ne $five.used_percentage) {
    $body.h5 = [int][Math]::Round($five.used_percentage); $body.h5r = [string][long]$five.resets_at
    $text += "5h $($body.h5)%"
}
if ($null -ne $week.used_percentage) {
    $body.d7 = [int][Math]::Round($week.used_percentage); $body.d7r = [string][long]$week.resets_at
    $text += "week $($body.d7)%"
}
if ($text.Count) { Write-Output ($text -join ' | ') } else { Write-Output 'TimePad: waiting for usage' }
if ($body.Count -and $Ip) {
    try {
        $ProgressPreference = 'SilentlyContinue'
        Invoke-WebRequest -UseBasicParsing -Method Post -Uri "http://$Ip/claude" -Body $body -TimeoutSec 2 | Out-Null
    } catch { }   # TimePad off or away: never disturb Claude Code
}

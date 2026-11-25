[CmdletBinding()]
param([switch]$Run)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$program = Join-Path $projectRoot 'Saved\PixelStreamingTools\cloudflared.exe'
if (-not (Test-Path -LiteralPath $program -PathType Leaf)) {
    throw 'Install the official cloudflared Windows amd64 executable at Saved/PixelStreamingTools/cloudflared.exe first.'
}
Write-Output 'Temporary public HTTPS access to the player on port 8080. Anyone with the URL can try to control this demo.'
Write-Output 'No account/payment setup. This tunnel carries the webpage/signalling, not WebRTC video.'
if (-not $Run) { Write-Output 'Preview only. Add -Run after starting the demo with -EnableStun.'; return }
$response = Invoke-WebRequest 'http://127.0.0.1:8080/' -UseBasicParsing -TimeoutSec 5
if ($response.StatusCode -ne 200) { throw 'Local player is not ready.' }
$logDir = Join-Path $projectRoot 'Saved\PixelStreaming'
New-Item -ItemType Directory -Path $logDir -Force | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss_fff'
$stdout = Join-Path $logDir "tunnel_$stamp.stdout.log"
$stderr = Join-Path $logDir "tunnel_$stamp.stderr.log"
$process = Start-Process -FilePath $program -ArgumentList @('tunnel', '--url', 'http://127.0.0.1:8080', '--no-autoupdate') `
    -WorkingDirectory $projectRoot -WindowStyle Hidden -RedirectStandardOutput $stdout `
    -RedirectStandardError $stderr -PassThru
Write-Output "Tunnel PID=$($process.Id). Stop public access after testing: Stop-Process -Id $($process.Id)"
Write-Output "Tunnel log: $stderr"
$link = $null
for ($attempt = 0; $attempt -lt 40; $attempt++) {
    $process.Refresh()
    if ($process.HasExited) { throw "Tunnel exited. Inspect $stderr" }
    $log = Get-Content -LiteralPath $stderr -Raw -ErrorAction SilentlyContinue
    if ($log -match 'https://[a-z0-9-]+\.trycloudflare\.com') { $link = $Matches[0]; break }
    Start-Sleep -Milliseconds 500
}
if ($link) {
    Write-Output "Test URL: $link"
    Write-Output 'URL issued only; verify tunnel connection and phone cellular video separately.'
} else {
    Write-Warning "No URL yet; inspect $stderr. Stop PID $($process.Id) if abandoning this attempt."
}

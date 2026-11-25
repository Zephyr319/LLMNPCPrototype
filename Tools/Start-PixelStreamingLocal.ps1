[CmdletBinding()]
param([switch]$Run, [switch]$EnableStun)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$serverRoot = Join-Path $projectRoot 'Saved\PixelStreamingInfrastructure\SignallingWebServer'
$node = Join-Path $serverRoot 'platform_scripts\cmd\node\node.exe'
$entry = Join-Path $serverRoot 'dist\index.js'
# Launch the real executable so the reported PID owns the game, not its bootstrapper.
$game = Join-Path $projectRoot 'Windows\LLMNPCPrototype\Binaries\Win64\LLMNPCPrototype.exe'
foreach ($file in @($node, $entry, $game, (Join-Path $serverRoot 'www\player.html'))) {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "Required file missing: $file" }
}
Write-Output 'Browser: http://127.0.0.1:8080'
Write-Output 'Local test only. No firewall/router changes. The reference HTTP server may listen on LAN interfaces.'
if ($EnableStun) { Write-Output 'STUN discovery enabled for external-network testing; this does not provide a media relay.' }
if (-not $Run) {
    Write-Output 'Preview only. Add -Run to start the signalling server and packaged game.'
    return
}

foreach ($port in @(8080, 8888, 8889)) {
    if (Get-NetTCPConnection -State Listen -LocalPort $port -ErrorAction SilentlyContinue) {
        throw "Port $port is already in use. Stop the previous test before starting another."
    }
}
$logDir = Join-Path $projectRoot 'Saved\PixelStreaming'
New-Item -ItemType Directory -Path $logDir -Force | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss_fff'
$stdout = Join-Path $logDir "server_$stamp.stdout.log"
$stderr = Join-Path $logDir "server_$stamp.stderr.log"
$serverArgs = @('dist/index.js', '--no_config', '--serve', '--player_port', '8080',
    '--streamer_port', '8888', '--streamer_host', '127.0.0.1',
    '--sfu_host', '127.0.0.1', '--max_players', '1', '--console_messages', 'basic')
if ($EnableStun) {
    $peerFile = Join-Path $logDir 'stun-peer-options.json'
    '{"iceServers":[{"urls":["stun:stun.l.google.com:19302"]}]}' |
        Set-Content -LiteralPath $peerFile -Encoding ascii
    $serverArgs += @('--peer_options_file', ('"{0}"' -f $peerFile))
}
$server = Start-Process -FilePath $node -ArgumentList $serverArgs -WorkingDirectory $serverRoot `
    -WindowStyle Hidden -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru
Write-Output "Signalling PID=$($server.Id). Logs: $stdout / $stderr"
try {
    $ready = $false
    for ($attempt = 0; $attempt -lt 30; $attempt++) {
        $server.Refresh()
        if ($server.HasExited) { throw "Signalling exited. Inspect $stderr" }
        try {
            $response = Invoke-WebRequest 'http://127.0.0.1:8080/' -UseBasicParsing -TimeoutSec 2
            $ready = $response.StatusCode -eq 200
        } catch { $ready = $false }
        if ($ready) { break }
        Start-Sleep -Milliseconds 500
    }
    if (-not $ready) { throw 'Local player page did not become ready.' }
    & (Join-Path $PSScriptRoot 'Start-PixelStreamingDemo.ps1') -Executable $game -Run
} catch {
    $server.Refresh()
    if (-not $server.HasExited) { $server.Kill() }
    throw
}
Write-Output 'Open http://127.0.0.1:8080 and click to play. HTTP readiness is not a passed video/input test.'
Write-Output "After testing, stop the game PID printed above, then: Stop-Process -Id $($server.Id)"

[CmdletBinding()]
param(
    [string]$EngineRoot = 'F:\UE_5.7',
    [string]$Executable,
    [ValidateRange(1, 65535)][int]$StreamerPort = 8888,
    [switch]$Run
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$projectFile = Join-Path $projectRoot 'LLMNPCPrototype.uproject'
$map = '/Game/RestaurantDemo/Maps/Map_RestaurantDemo'
$launchArgs = @()
if ($Executable) {
    $program = (Resolve-Path -LiteralPath $Executable).Path
    $launchArgs += $map
} else {
    $program = Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor.exe'
    $launchArgs += ('"{0}"' -f $projectFile)
    $launchArgs += $map
    $launchArgs += '-game'
}
if (-not (Test-Path -LiteralPath $program -PathType Leaf)) {
    throw "Executable not found: $program"
}
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss_fff'
$logDir = Join-Path $projectRoot 'Saved\PixelStreaming'
$logFile = Join-Path $logDir "demo_$stamp.log"
$launchArgs += @(
    "-PixelStreamingConnectionURL=ws://127.0.0.1:$StreamerPort",
    '-RenderOffscreen', '-AudioMixer', '-ForceRes',
    # VRM4U's Windows drag/drop handler casts the offscreen FNullApplication to
    # FWindowsApplication and crashes. Disable file dropping for this launch only.
    '-ini:Engine:[/Script/VRM4U.VrmRuntimeSettings]:bDropVRMFileEnable=False',
    '-ResX=1280', '-ResY=720', '-Unattended',
    ('-abslog="{0}"' -f $logFile)
)

Write-Output "Program: $program"
Write-Output ('Arguments: ' + ($launchArgs -join ' '))
Write-Output "Log: $logFile"
if ([string]::IsNullOrWhiteSpace($env:OPENAI_API_KEY)) {
    Write-Warning 'OPENAI_API_KEY is absent in this process; live NPC requests will fail.'
}
if (-not $Run) {
    Write-Output 'Preview only. Start the UE5.7 signalling server first, then add -Run.'
    return
}

# Check the local signalling listener before starting a potentially costly game session.
$client = New-Object System.Net.Sockets.TcpClient
try {
    $attempt = $client.ConnectAsync('127.0.0.1', $StreamerPort)
    if (-not $attempt.Wait(2000) -or -not $client.Connected) {
        throw 'Signalling connection unavailable.'
    }
} catch {
    throw "Start the signalling server on localhost:$StreamerPort first. $($_.Exception.Message)"
} finally {
    $client.Dispose()
}

New-Item -ItemType Directory -Path $logDir -Force | Out-Null
$process = Start-Process -FilePath $program -ArgumentList $launchArgs `
    -WorkingDirectory $projectRoot -WindowStyle Hidden -PassThru
# Catch early initialization failures before reporting a usable session.
if ($process.WaitForExit(12000)) {
    throw "UE exited during startup (code $($process.ExitCode)). Inspect $logFile"
}
Write-Output "Started UE process PID=$($process.Id). Close this demo with Stop-Process -Id $($process.Id)."
Write-Output 'Process startup is not proof of streaming success; inspect the browser and log.'

[CmdletBinding()]
param(
    # Text file that contains only the demo OpenAI API key. Keep it outside the repository.
    [string]$KeyFile,
    # Use the existing OPENAI_API_KEY environment variable (process, then user, then machine scope).
    [switch]$KeyFromEnv,
    [switch]$KeepPdb,
    [switch]$Run
)

# Builds a clean upload copy of the packaged Windows build for Arcware.
# The original Windows folder is never modified. Output goes to the ignored Deploy folder.
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$source = Join-Path $projectRoot 'Windows'
$deploy = Join-Path $projectRoot 'Deploy'
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$stage = Join-Path $deploy "ArcwareStage_$stamp"
$zip = Join-Path $deploy "LLMNPCPrototype_Arcware_$stamp.zip"

$entry = Join-Path $source 'LLMNPCPrototype.exe'
$game = Join-Path $source 'LLMNPCPrototype\Binaries\Win64\LLMNPCPrototype.exe'
foreach ($file in @($entry, $game)) {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing packaged file: $file" }
}
$paks = @(Get-ChildItem -LiteralPath (Join-Path $source 'LLMNPCPrototype\Content\Paks') -File -ErrorAction SilentlyContinue)
if ($paks.Count -eq 0) { throw 'No pak files found in Windows\LLMNPCPrototype\Content\Paks.' }

# Local test data that must not reach a public demo: memories, research logs, logs, crash reports.
$excludedDirs = @(
    'LLMNPCPrototype\Saved',
    'Engine\Saved'
)
$excludedPattern = if ($KeepPdb) { @() } else { @('*.pdb') }

Write-Output "Source package : $source"
Write-Output ("Game exe       : {0:yyyy-MM-dd HH:mm}" -f (Get-Item -LiteralPath $game).LastWriteTime)
Write-Output ("Paks           : {0} file(s), {1:N0} MB" -f $paks.Count, (($paks | Measure-Object Length -Sum).Sum / 1MB))
Write-Output "Excluded dirs  : $($excludedDirs -join ', ')"
Write-Output "Excluded files : $(if ($excludedPattern) { $excludedPattern -join ', ' } else { 'none' })"
$keyFromEnvText = $null
if ($KeyFromEnv) {
    if ($KeyFile) { throw 'Use either -KeyFile or -KeyFromEnv, not both.' }
    foreach ($scope in @('Process', 'User', 'Machine')) {
        $value = [Environment]::GetEnvironmentVariable('OPENAI_API_KEY', $scope)
        if ($value -and $value.Trim()) { $keyFromEnvText = $value.Trim(); $keyScope = $scope; break }
    }
    if (-not $keyFromEnvText) { throw 'OPENAI_API_KEY is not set in Process, User or Machine scope.' }
    Write-Output "API key       : from OPENAI_API_KEY ($keyScope scope) -> LLMNPCPrototype\Secrets\openai_api_key.txt (content not shown)"
} elseif ($KeyFile) {
    if (-not (Test-Path -LiteralPath $KeyFile -PathType Leaf)) { throw "Key file not found: $KeyFile" }
    $keyFull = (Resolve-Path -LiteralPath $KeyFile).Path
    if ($keyFull.StartsWith($projectRoot, [StringComparison]::OrdinalIgnoreCase) -and
        -not $keyFull.StartsWith($deploy, [StringComparison]::OrdinalIgnoreCase)) {
        Write-Warning 'Key file is inside the project. Prefer a location outside the repository.'
    }
    Write-Output 'API key       : will be copied to LLMNPCPrototype\Secrets\openai_api_key.txt (content not shown)'
} else {
    Write-Output 'API key       : NONE (dialogue will fail on the host). Pass -KeyFromEnv or -KeyFile <path>.'
}
Write-Output "Stage          : $stage"
Write-Output "Zip            : $zip"
if (-not $Run) { Write-Output 'Preview only. Add -Run to create the stage folder and zip.'; return }

New-Item -ItemType Directory -Path $stage -Force | Out-Null
$robocopyArgs = @($source, $stage, '/E', '/NFL', '/NDL', '/NJH', '/NJS', '/NP', '/R:1', '/W:1',
    '/XD') + ($excludedDirs | ForEach-Object { Join-Path $source $_ })
if ($excludedPattern) { $robocopyArgs += @('/XF') + $excludedPattern }
& robocopy @robocopyArgs | Out-Null
if ($LASTEXITCODE -ge 8) { throw "robocopy failed with exit code $LASTEXITCODE" }

if ($KeyFile -or $keyFromEnvText) {
    $keyText = if ($keyFromEnvText) { $keyFromEnvText } else { (Get-Content -LiteralPath $keyFull -Raw).Trim() }
    if (-not $keyText.StartsWith('sk-')) { Write-Warning 'Key text does not start with "sk-". Check the file.' }
    $secretDir = Join-Path $stage 'LLMNPCPrototype\Secrets'
    New-Item -ItemType Directory -Path $secretDir -Force | Out-Null
    [IO.File]::WriteAllText((Join-Path $secretDir 'openai_api_key.txt'), $keyText, (New-Object Text.UTF8Encoding($false)))
    Remove-Variable keyText
    $keyFromEnvText = $null
}

$leaks = @(Get-ChildItem -LiteralPath $stage -Recurse -File |
    Where-Object { $_.FullName -match '\\Saved\\|\.jsonl$|sumiha_memories|\.dmp$' })
if ($leaks.Count -gt 0) { throw "Stage still contains local data: $($leaks[0].FullName)" }

Add-Type -AssemblyName System.IO.Compression.FileSystem
if (Test-Path -LiteralPath $zip) { throw "Zip already exists: $zip" }
# Package contents at the zip root (LLMNPCPrototype.exe, Engine/, LLMNPCPrototype/).
# Entries are written one by one with "/" separators: Windows PowerShell 5.1 CreateFromDirectory writes "\",
# which non-Windows extractors treat as part of a flat file name.
Add-Type -AssemblyName System.IO.Compression
$stageRoot = (Resolve-Path -LiteralPath $stage).Path.TrimEnd([char]92) + [char]92
$archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($file in Get-ChildItem -LiteralPath $stage -Recurse -File) {
        $name = $file.FullName.Substring($stageRoot.Length).Replace([char]92, [char]47)
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $name,
            [IO.Compression.CompressionLevel]::Optimal) | Out-Null
    }
} finally { $archive.Dispose() }
$check = [IO.Compression.ZipFile]::OpenRead($zip)
try {
    if (@($check.Entries | Where-Object { $_.FullName.Contains([string][char]92) }).Count -gt 0) { throw 'Zip has backslash entries.' }
    if (-not ($check.Entries | Where-Object { $_.FullName -eq 'LLMNPCPrototype.exe' })) { throw 'Exe missing at zip root.' }
    Write-Output ("Zip entries: {0}, separators OK, exe at root." -f $check.Entries.Count)
} finally { $check.Dispose() }
$size = (Get-Item -LiteralPath $zip).Length
Write-Output ("Created {0} ({1:N0} MB). Upload this zip only; it contains the key if -KeyFile was used." -f $zip, ($size / 1MB))
if ($size -gt 10GB) { Write-Warning 'Zip exceeds the 10 GB trial package limit.' }

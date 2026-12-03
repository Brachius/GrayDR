param(
    [int]$DurationSeconds = 300,
    [int]$TargetPid = 0,
    [string]$OutputDirectory = "C:\LUAScriptEngine\Codex\Work\graydr-engine-lab-tooling\audit\cpu-captures"
)

$ErrorActionPreference = 'Stop'

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'This capture must run elevated so WPR can enable sampled CPU stacks.'
}

if ($TargetPid -le 0) {
    $candidates = @(Get-Process -Name GrayDR -ErrorAction SilentlyContinue)
    if ($candidates.Count -ne 1) {
        throw "Expected exactly one GrayDR process; found $($candidates.Count). Pass -TargetPid explicitly."
    }
    $TargetPid = $candidates[0].Id
}

$process = Get-Process -Id $TargetPid -ErrorAction Stop
if ($process.ProcessName -ne 'GrayDR') {
    throw "PID $TargetPid is $($process.ProcessName), not GrayDR."
}

New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$etlPath = Join-Path $OutputDirectory "graydr-cpu-$stamp-pid$TargetPid.etl"
$csvPath = Join-Path $OutputDirectory "graydr-process-$stamp-pid$TargetPid.csv"
$metadataPath = Join-Path $OutputDirectory "graydr-cpu-$stamp-pid$TargetPid.txt"

@(
    "pid=$TargetPid"
    "process=$($process.ProcessName)"
    "path=$($process.Path)"
    "process_start=$($process.StartTime.ToString('o'))"
    "capture_start=$((Get-Date).ToString('o'))"
    "duration_seconds=$DurationSeconds"
    "logical_processors=$([Environment]::ProcessorCount)"
) | Set-Content -LiteralPath $metadataPath -Encoding ASCII

$started = $false
try {
    & wpr.exe -start CPU -filemode
    if ($LASTEXITCODE -ne 0) { throw "WPR start failed with exit code $LASTEXITCODE" }
    $started = $true

    $samples = [Collections.Generic.List[object]]::new()
    $stopAt = (Get-Date).AddSeconds($DurationSeconds)
    while ((Get-Date) -lt $stopAt) {
        $current = Get-Process -Id $TargetPid -ErrorAction Stop
        $samples.Add([pscustomobject]@{
            Timestamp = (Get-Date).ToString('o')
            Id = $current.Id
            TotalProcessorTimeSeconds = $current.TotalProcessorTime.TotalSeconds
            WorkingSetBytes = $current.WorkingSet64
            PrivateBytes = $current.PrivateMemorySize64
            Threads = $current.Threads.Count
            Handles = $current.HandleCount
        })
        Start-Sleep -Seconds 5
    }
    $samples | Export-Csv -LiteralPath $csvPath -NoTypeInformation
}
finally {
    if ($started) {
        & wpr.exe -stop $etlPath "GrayDR PID $TargetPid CPU sampling"
        "capture_stop=$((Get-Date).ToString('o'))" | Add-Content -LiteralPath $metadataPath -Encoding ASCII
        "etl=$etlPath" | Add-Content -LiteralPath $metadataPath -Encoding ASCII
        "process_samples=$csvPath" | Add-Content -LiteralPath $metadataPath -Encoding ASCII
    }
}

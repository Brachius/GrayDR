# process-watcher.ps1 - external live-measurement tool (efficiency audit L1).
#
# Samples every running GrayDR / EngineHost / EngineCtl process at a fixed
# interval and appends one CSV row per process per sample: timestamp, name,
# pid, private bytes, working set, and cumulative CPU seconds. Reads the same
# public counters Task Manager shows; it never touches the game, the engine,
# or any session. Stop it with Ctrl+C or by deleting the stop file it names
# at startup.
#
# Usage:
#   powershell -File process-watcher.ps1 [-IntervalSeconds 5]
#       [-MaxHours 12] [-OutDir <dir>]
param(
    [int]$IntervalSeconds = 5,
    [double]$MaxHours = 12,
    [string]$OutDir = (Join-Path $PSScriptRoot "watch")
)

$names = @("GrayDR", "EngineHost", "EngineCtl")

if (-not (Test-Path $OutDir)) {
    New-Item -ItemType Directory -Force $OutDir | Out-Null
}
$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$csv = Join-Path $OutDir "process-watch-$stamp.csv"
$stopFile = Join-Path $OutDir "process-watch-$stamp.stop"

"timestamp,process,pid,private_bytes,working_set_bytes,cpu_seconds" |
    Out-File -Encoding utf8 $csv

Write-Host "Watching: $($names -join ', ') every $IntervalSeconds s"
Write-Host "CSV:      $csv"
Write-Host "Stop:     Ctrl+C, or create file $stopFile"

$deadline = (Get-Date).AddHours($MaxHours)
while ((Get-Date) -lt $deadline) {
    if (Test-Path $stopFile) {
        Write-Host "Stop file found; exiting."
        break
    }
    $now = Get-Date -Format "yyyy-MM-dd HH:mm:ss"
    foreach ($name in $names) {
        $procs = @(Get-Process -Name $name -ErrorAction SilentlyContinue)
        foreach ($p in $procs) {
            try {
                $cpu = [math]::Round($p.TotalProcessorTime.TotalSeconds, 2)
                $line = "{0},{1},{2},{3},{4},{5}" -f $now, $p.ProcessName,
                    $p.Id, $p.PrivateMemorySize64, $p.WorkingSet64, $cpu
                Add-Content -Encoding utf8 $csv $line
            } catch {}
        }
    }
    Start-Sleep -Seconds $IntervalSeconds
}
Write-Host "Watcher finished. CSV: $csv"

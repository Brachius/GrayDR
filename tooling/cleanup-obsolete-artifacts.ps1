[CmdletBinding()]
param(
    [switch]$Apply
)

$ErrorActionPreference = 'Stop'

$projectRoot = 'C:\LUAScriptEngine'
$workRoot = Join-Path $projectRoot 'Codex\Work'
$buildRoot = Join-Path $workRoot 'graydr-engine-lab-build'
$packageRoot = Join-Path $workRoot 'graydr-engine-lab-package'
$stagingRoot = Join-Path $projectRoot 'Codex\staging'
$sourceRoot = Join-Path $workRoot 'graydr-engine-lab-source'
$toolingRoot = Join-Path $workRoot 'graydr-engine-lab-tooling'

$activeBuild = 'rebuild-0.1.64-devlab-release'
$activePackage = 'engine-lab-0.5.55-dr-state-serializer-20260825'
$keptBuildDirectories = @('dependencies', 'lua-tools', $activeBuild)

foreach ($root in @($workRoot, $buildRoot, $packageRoot, $stagingRoot,
                     $sourceRoot, $toolingRoot)) {
    if (-not (Test-Path -LiteralPath $root -PathType Container)) {
        throw "Required cleanup root is missing: $root"
    }
}

$targets = [System.Collections.Generic.List[System.IO.FileSystemInfo]]::new()

Get-ChildItem -LiteralPath $buildRoot -Directory |
    Where-Object { $keptBuildDirectories -notcontains $_.Name } |
    ForEach-Object { $targets.Add($_) }

Get-ChildItem -LiteralPath $packageRoot -Directory |
    Where-Object {
        $_.Name -like 'engine-lab-*' -and $_.Name -ne $activePackage
    } |
    ForEach-Object { $targets.Add($_) }

Get-ChildItem -LiteralPath $stagingRoot -Directory |
    ForEach-Object { $targets.Add($_) }

$localArtifacts = @(
    (Join-Path $toolingRoot 'audit\cpu-captures'),
    (Join-Path $toolingRoot 'audit\watch'),
    (Join-Path $toolingRoot 'migration-output'),
    (Join-Path $sourceRoot 'deploy\common\logs'),
    (Join-Path $toolingRoot 'engine-cleaned-preview.yaml'),
    (Join-Path $workRoot 'graydr-pack-test.sqlite3')
)
foreach ($path in $localArtifacts) {
    if (Test-Path -LiteralPath $path) {
        $targets.Add((Get-Item -LiteralPath $path -Force))
    }
}

Get-ChildItem -LiteralPath $sourceRoot -Recurse -Force -File `
    -Filter '*.pro.user*' -ErrorAction SilentlyContinue |
    ForEach-Object { $targets.Add($_) }

$allowedRoots = @($buildRoot, $packageRoot, $stagingRoot, $workRoot) |
    ForEach-Object { [System.IO.Path]::GetFullPath($_) }
$resolvedTargets = $targets |
    ForEach-Object { [System.IO.Path]::GetFullPath($_.FullName) } |
    Sort-Object -Unique

foreach ($target in $resolvedTargets) {
    $insideAllowedRoot = $false
    foreach ($root in $allowedRoots) {
        if ($target.StartsWith($root + '\',
                [System.StringComparison]::OrdinalIgnoreCase)) {
            $insideAllowedRoot = $true
            break
        }
    }
    if (-not $insideAllowedRoot) {
        throw "Refusing cleanup target outside verified roots: $target"
    }
    if ($allowedRoots -contains $target) {
        throw "Refusing cleanup root target: $target"
    }
    if ($target -eq (Join-Path $buildRoot $activeBuild) -or
        $target -eq (Join-Path $packageRoot $activePackage)) {
        throw "Refusing active target: $target"
    }
}

$bytes = 0L
foreach ($target in $resolvedTargets) {
    if (Test-Path -LiteralPath $target -PathType Container) {
        $sum = Get-ChildItem -LiteralPath $target -Recurse -File `
            -ErrorAction SilentlyContinue | Measure-Object Length -Sum
        $bytes += [long]($sum.Sum ?? 0)
    } elseif (Test-Path -LiteralPath $target -PathType Leaf) {
        $bytes += (Get-Item -LiteralPath $target -Force).Length
    }
}

$mode = if ($Apply) { 'apply' } else { 'dry-run' }
Write-Output ("cleanup-obsolete|mode={0}|targets={1}|bytes={2}" -f `
    $mode, $resolvedTargets.Count, $bytes)
foreach ($target in $resolvedTargets) {
    Write-Output "cleanup-target|$target"
}

if (-not $Apply) {
    Write-Output 'cleanup-obsolete|status=dry-run-complete'
    exit 0
}

foreach ($target in $resolvedTargets) {
    Remove-Item -LiteralPath $target -Recurse -Force
}
Write-Output ("cleanup-obsolete|status=complete|removed={0}|bytes={1}" -f `
    $resolvedTargets.Count, $bytes)

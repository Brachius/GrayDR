# Builds the player release zip from a finished Engine Lab package.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File make_release.ps1 [-Package engine-lab-YYYYMMDD-HHMMSS]
#
# No -Package = the package the "Launch Engine Lab.cmd" launcher points at.
# Output (one reusable folder, rebuilt every run): C:\GrayDR-release\GrayDR\
# and C:\GrayDR-release\GrayDR-<yyyy.MM.dd>.zip. Nothing from profiles\ or
# logs\ is ever copied: the package folder holds neither.
param(
    [string]$Package = "",
    [string]$OutRoot = "C:\GrayDR-release"
)
$ErrorActionPreference = "Stop"

$here = $PSScriptRoot
$packageRoot = "C:\LUAScriptEngine\Codex\Work\graydr-engine-lab-package"
$sourceRoot = "C:\LUAScriptEngine\Codex\Work\graydr-engine-lab-source"
$gccLicenses = "C:\LUAScriptEngine\Codex\Work\frostbite-tooling\Qt\Tools\mingw730_64\licenses"

if ($Package -eq "") {
    $launcher = Get-Content -LiteralPath (Join-Path $packageRoot "Launch Engine Lab.cmd") -Raw
    if ($launcher -notmatch 'engine-lab-\d{8}-\d{6}') { throw "Could not read the package name from Launch Engine Lab.cmd" }
    $Package = $Matches[0]
}
$packageDir = Join-Path $packageRoot $Package
if (-not (Test-Path -LiteralPath (Join-Path $packageDir "GrayDR.exe"))) { throw "Package not found: $packageDir" }
if ($Package -notmatch 'engine-lab-(\d{4})(\d{2})(\d{2})-\d{6}') { throw "Package name has no date: $Package" }
$version = "$($Matches[1]).$($Matches[2]).$($Matches[3])"

# The zip's programs are built from the PUBLIC (stripped) source, so the zip
# matches the GitHub code and private-only features (wrayth-prime) are not
# in it. Brachius's own source, build tree and packages are never touched.
$bash = "C:\Program Files\Git\bin\bash.exe"
& $bash (Join-Path $here "make_public_source.sh")
if ($LASTEXITCODE -ne 0) { throw "make_public_source.sh failed" }
$publicBuildSource = "C:\LUAScriptEngine\Codex\Work\graydr-public-source"   # git-ignored; same depth as the real source so its relative paths resolve
& robocopy "C:\GrayDR-public\source" $publicBuildSource /MIR /NFL /NDL /NJH /NJS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { throw "robocopy of the public source failed ($LASTEXITCODE)" }
$global:LASTEXITCODE = 0
$tool = "C:\LUAScriptEngine\Codex\Work\graydr-engine-lab-tooling\Engine Lab Tool.cmd"
$previousSource = $env:GRAYDR_SOURCE_ROOT
$env:GRAYDR_SOURCE_ROOT = $publicBuildSource
try {
    foreach ($step in @("build-engine", "build-gui")) {
        & $tool $step --tree public-release --dedicated | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "$step of the public source failed" }
    }
    & $tool gui-smoke --tree public-release | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "gui-smoke of the public build failed" }
} finally {
    $env:GRAYDR_SOURCE_ROOT = $previousSource
}
$publicBuild = "C:\LUAScriptEngine\Codex\Work\graydr-engine-lab-build\public-release"
$publicExes = [ordered]@{
    "GrayDR.exe"       = "gui\GrayDR.exe"
    "AccountBoard.exe" = "account-board-app\AccountBoard.exe"
    "DataEditor.exe"   = "data-editor-app\DataEditor.exe"
    "EngineHost.exe"   = "engine-host-app\EngineHost.exe"
    "EngineCtl.exe"    = "engine-control-app\EngineCtl.exe"
}

$stage = Join-Path $OutRoot "GrayDR"
$app = Join-Path $stage "app"
$zip = Join-Path $OutRoot "GrayDR-$version.zip"
New-Item -ItemType Directory -Force -Path $OutRoot | Out-Null
if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }

# Everything in the package except developer-only files.
$excludeFiles = @(
    "_*.exe", "EngineDevLab.exe",
    "AGENTS.md", "ENGINE_*.md", "ENGINE_*.jsonl", "ENGINE_LAB_PACKAGE_MANIFEST.txt",
    "*_CORPUS.json", "*_INVENTORY.json", "SCRIPT_API_CENSUS.json", "map-report.txt",
    "*.cmd", "*.ps1", "*.log", "README-GrayDR.txt"
)
& robocopy $packageDir $app /E /NFL /NDL /NJH /NJS /NP /XF $excludeFiles /XD logs profiles | Out-Null
if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE)" }
$global:LASTEXITCODE = 0
foreach ($bad in @("profiles", "logs")) {
    if (Test-Path -LiteralPath (Join-Path $app $bad)) { throw "app\$bad must not ship" }
}

# Swap in the public-build programs and drop private-only scripts.
foreach ($entry in $publicExes.GetEnumerator()) {
    Copy-Item -LiteralPath (Join-Path $publicBuild $entry.Value) -Destination (Join-Path $app $entry.Key) -Force
}
Remove-Item -LiteralPath (Join-Path $app "scripts\wrayth-prime.lua") -Force -ErrorAction SilentlyContinue
foreach ($check in @("scripts\wrayth-prime.lua")) {
    if (Test-Path -LiteralPath (Join-Path $app $check)) { throw "app\$check must not ship" }
}
foreach ($exe in $publicExes.Keys) {
    $bytes = [IO.File]::ReadAllBytes((Join-Path $app $exe))
    $ascii = [Text.Encoding]::ASCII.GetString($bytes)
    $wide = [Text.Encoding]::Unicode.GetString($bytes)
    $wideOdd = [Text.Encoding]::Unicode.GetString($bytes, 1, $bytes.Length - 1)
    foreach ($marker in @("wrayth_prime_enabled", "send_client_control")) {
        if ($ascii.Contains($marker) -or $wide.Contains($marker) -or $wideOdd.Contains($marker)) { throw "$exe still contains $marker" }
    }
}

# The public zip uses the GitHub name, never the owner's first name (notes
# and messages only).
$utf8 = New-Object Text.UTF8Encoding $false
Get-ChildItem -LiteralPath $app -Recurse -File -Include *.lua, *.yaml, *.json, *.txt, *.md, *.ini |
    ForEach-Object {
        $text = [IO.File]::ReadAllText($_.FullName, $utf8)
        $swapped = [regex]::Replace($text, '\bJosh\b', 'Brachius')
        if ($swapped -ne $text) { [IO.File]::WriteAllText($_.FullName, $swapped, $utf8) }
    }

# Top-level launchers: the program lives in app\, settings in profiles\.
function Write-Launcher([string]$name, [string]$exe, [string]$arguments) {
    $text = "@echo off`r`n" +
            "cd /d `"%~dp0`"`r`n" +
            "if not exist `"%~dp0app\$exe`" (`r`n" +
            "    echo $exe was not found in the app folder. Unzip the whole GrayDR folder again.`r`n" +
            "    pause`r`n" +
            "    exit /b 1`r`n" +
            ")`r`n" +
            "start `"`" `"%~dp0app\$exe`" $arguments`r`n"
    [IO.File]::WriteAllText((Join-Path $stage $name), $text, [Text.Encoding]::ASCII)
}
$profileArgs = '--profile default --profile-root "%~dp0profiles"'
Write-Launcher "Launch GrayDR.cmd" "GrayDR.exe" $profileArgs
Write-Launcher "Launch Configuration Studio.cmd" "GrayDR.exe" "--configuration-studio $profileArgs"
Write-Launcher "Launch Account Board.cmd" "AccountBoard.exe" $profileArgs
Write-Launcher "Launch Data Editor.cmd" "DataEditor.exe" '--data "%~dp0app\game-data"'

# Readme, licenses, notices.
$readme = (Get-Content -LiteralPath (Join-Path $here "README.txt") -Raw).Replace("{{RELEASE}}", "$version ($Package)")
[IO.File]::WriteAllText((Join-Path $stage "README.txt"), $readme, (New-Object Text.UTF8Encoding $false))
Copy-Item -LiteralPath (Join-Path $here "LICENSE.txt") -Destination $stage
Copy-Item -LiteralPath (Join-Path $here "THIRD-PARTY-NOTICES.txt") -Destination $stage
Copy-Item -LiteralPath (Join-Path $here "SCRIPTS-LICENSE.txt") -Destination (Join-Path $app "scripts\LICENSE.txt")

$licenses = Join-Path $stage "licenses"
New-Item -ItemType Directory -Force -Path $licenses | Out-Null
$licenseCopies = [ordered]@{
    "GPL-2.0.txt"                 = Join-Path $gccLicenses "gcc\COPYING"
    "GPL-3.0.txt"                 = Join-Path $gccLicenses "gcc\COPYING3"
    "LGPL-3.0.txt"                = Join-Path $gccLicenses "gcc\COPYING3.LIB"
    "GCC-RUNTIME-EXCEPTION.txt"   = Join-Path $gccLicenses "gcc\COPYING.RUNTIME"
    "winpthreads-COPYING.txt"     = Join-Path $gccLicenses "winpthreads\COPYING"
    "Apache-2.0.txt"              = Join-Path $sourceRoot "log4qt\LICENSE-2.0.txt"
    "Log4Qt-NOTICE.txt"           = Join-Path $sourceRoot "log4qt\NOTICE.txt"
    "Lich-BSD-3-Clause.txt"       = "C:\LUAScriptEngine\Lich reference\LICENSE"
}
foreach ($entry in $licenseCopies.GetEnumerator()) {
    if (-not (Test-Path -LiteralPath $entry.Value)) { throw "License text missing: $($entry.Value)" }
    Copy-Item -LiteralPath $entry.Value -Destination (Join-Path $licenses $entry.Key)
}

# Zip with the GrayDR folder at the top.
Compress-Archive -Path $stage -DestinationPath $zip -CompressionLevel Optimal
$hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
$size = [math]::Round((Get-Item -LiteralPath $zip).Length / 1MB, 1)
"release|version=$version|package=$Package|zip=$zip|mb=$size|sha256=$hash"

param(
    [Parameter(Position = 0)]
    [ValidatePattern('^[A-Za-z0-9_-]+$')]
    [string]$Profile = 'default',

    [string]$Ruby = 'C:\Ruby4Lich5\4.0.5\bin\ruby.exe',

    [string]$Lich = 'C:\Ruby4Lich5\Lich5\lich.rbw'
)

$grayDrExecutable = Join-Path $PSScriptRoot 'GrayDR.exe'
if (-not (Test-Path -LiteralPath $grayDrExecutable -PathType Leaf)) {
    throw "GrayDR.exe was not found beside this launcher: $grayDrExecutable"
}

$profileDirectory = Join-Path (Join-Path $PSScriptRoot 'profiles') $Profile
$clientSettings = Join-Path $profileDirectory 'client.ini'
if (-not (Test-Path -LiteralPath $clientSettings -PathType Leaf)) {
    New-Item -ItemType Directory -Path $profileDirectory -Force | Out-Null
    $iniRuby = $Ruby.Replace('\', '/')
    $iniLich = $Lich.Replace('\', '/')
    $initialSettings = @"
[Profile]
name=$Profile
type=L

[Script]
lichArguments=--no-gtk --dragonrealms --stormfront -g `$host:`$port
lichLocation=$iniLich
lichRuby=$iniRuby
"@
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [IO.File]::WriteAllText($clientSettings, $initialSettings, $utf8NoBom)
}

Start-Process -FilePath $grayDrExecutable `
    -ArgumentList "--profile=$Profile" `
    -WorkingDirectory $PSScriptRoot

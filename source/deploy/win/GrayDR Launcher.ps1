Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

[System.Windows.Forms.Application]::EnableVisualStyles()

$rubyConsole = 'C:\Ruby4Lich5\4.0.5\bin\ruby.exe'
$rubyWindowless = 'C:\Ruby4Lich5\4.0.5\bin\rubyw.exe'
$lichScript = 'C:\Ruby4Lich5\Lich5\lich.rbw'
$entryFile = 'C:\Ruby4Lich5\Lich5\data\entry.yaml'
$grayDrExecutable = Join-Path $PSScriptRoot 'GrayDR.exe'
$profileDefaultsDirectory = Join-Path $PSScriptRoot 'profile-defaults'
$sessionDirectory = Join-Path ([IO.Path]::GetTempPath()) 'simutronics\sessions'
$script:pendingLaunch = $null

function Show-LauncherError([string]$message) {
    [System.Windows.Forms.MessageBox]::Show(
        $message,
        'GrayDR Launcher',
        [System.Windows.Forms.MessageBoxButtons]::OK,
        [System.Windows.Forms.MessageBoxIcon]::Error
    ) | Out-Null
}

function Get-SavedCharacters {
    if (-not (Test-Path -LiteralPath $rubyConsole -PathType Leaf)) {
        throw "Ruby was not found: $rubyConsole"
    }
    if (-not (Test-Path -LiteralPath $entryFile -PathType Leaf)) {
        throw "Lich saved entries were not found: $entryFile"
    }

    $reader = @'
require 'yaml'
require 'json'
data = YAML.load_file(ARGV.fetch(0)) || {}
rows = []
(data['accounts'] || {}).each do |account, account_data|
  (account_data['characters'] || []).each do |character|
    next unless character['game_code'].to_s.upcase.start_with?('DR')
    name = character['char_name'].to_s.strip
    next if name.empty?
    rows << {
      name: name,
      game: character['game_name'].to_s,
      frontend: character['frontend'].to_s,
      account: account.to_s
    }
  end
end
puts JSON.generate(rows.uniq { |row| row[:name].downcase }.sort_by { |row| row[:name].downcase })
'@

    $json = & $rubyConsole '-e' $reader $entryFile 2>&1
    if ($LASTEXITCODE -ne 0) {
        throw "Lich saved entries could not be read.`r`n$json"
    }
    if ([string]::IsNullOrWhiteSpace(($json -join ''))) { return }
    $parsedCharacters = (($json -join "`n") | ConvertFrom-Json)
    foreach ($character in @($parsedCharacters)) {
        Write-Output $character
    }
}

function Get-GrayDrProcesses {
    $sessions = @()
    try {
        $processes = Get-CimInstance Win32_Process -Filter "Name = 'GrayDR.exe'" -ErrorAction Stop
        foreach ($process in $processes) {
            $profile = $null
            if ($process.CommandLine -match '(?i)--profile=(?:"([^"]+)"|([^\s"]+))') {
                $profile = if ($matches[1]) { $matches[1] } else { $matches[2] }
            }
            if (-not $profile) { $profile = 'default' }
            $sessions += [pscustomobject]@{
                Profile = $profile
                ProcessId = [int]$process.ProcessId
                Display = "$profile  (PID $($process.ProcessId))"
            }
        }
    } catch {
        foreach ($process in @(Get-Process -Name GrayDR -ErrorAction SilentlyContinue)) {
            $sessions += [pscustomobject]@{
                Profile = 'GrayDR'
                ProcessId = [int]$process.Id
                Display = "GrayDR  (PID $($process.Id))"
            }
        }
    }
    return @($sessions | Sort-Object Profile, ProcessId)
}

function Get-SessionPath([string]$character) {
    return Join-Path $sessionDirectory ((Get-Culture).TextInfo.ToTitleCase($character.ToLowerInvariant()) + '.session')
}

function Read-SessionDescriptor([string]$path) {
    try {
        $descriptor = Get-Content -LiteralPath $path -Raw -ErrorAction Stop | ConvertFrom-Json
        $port = [int]$descriptor.port
        if ($port -lt 1 -or $port -gt 65535) { return $null }
        return $descriptor
    } catch {
        return $null
    }
}

function Test-LocalListener([int]$port) {
    return [bool]([Net.NetworkInformation.IPGlobalProperties]::GetIPGlobalProperties().GetActiveTcpListeners() |
        Where-Object { $_.Port -eq $port } |
        Select-Object -First 1)
}

function Test-MatchingLichProcess([string]$character) {
    try {
        foreach ($process in @(Get-CimInstance Win32_Process -Filter "Name='ruby.exe' OR Name='rubyw.exe'" -ErrorAction Stop)) {
            $commandLine = [string]$process.CommandLine
            if ($commandLine -notmatch '(?i)lich\.rbw') { continue }

            $loginMatch = [regex]::Match($commandLine, '(?i)--login(?:=|\s+)(?:"([^"]+)"|(\S+))')
            if (-not $loginMatch.Success) { continue }
            $loginName = if ($loginMatch.Groups[1].Success) { $loginMatch.Groups[1].Value } else { $loginMatch.Groups[2].Value }
            if ($loginName -eq $character) { return $true }
        }
        return $false
    } catch {
        # If process inspection fails, preserve the descriptor rather than risk
        # starting a second Lich session for the same character.
        return $true
    }
}

function Start-GrayDrAttachment([string]$character, [int]$port) {
    if (-not (Test-Path -LiteralPath $grayDrExecutable -PathType Leaf)) {
        throw "GrayDR.exe was not found beside the launcher: $grayDrExecutable"
    }
    Start-Process -FilePath $grayDrExecutable `
        -ArgumentList @("--profile=$character", "--port=$port") `
        -WorkingDirectory $PSScriptRoot | Out-Null
}

function Test-GrayDrProfileRunning([string]$character) {
    return [bool](Get-GrayDrProcesses | Where-Object { $_.Profile -ieq $character } | Select-Object -First 1)
}

function Initialize-ProfileFromDefaults([string]$character) {
    $profilesDirectory = Join-Path $PSScriptRoot 'profiles'
    $profileDirectory = Join-Path $profilesDirectory $character
    if ((Test-Path -LiteralPath $profileDirectory -PathType Container) -or
        -not (Test-Path -LiteralPath $profileDefaultsDirectory -PathType Container)) { return }

    [IO.Directory]::CreateDirectory($profilesDirectory) | Out-Null
    $stagingDirectory = $profileDirectory + '.initializing-' + [Guid]::NewGuid().ToString('N')
    [IO.Directory]::CreateDirectory($stagingDirectory) | Out-Null
    try {
        foreach ($sourcePath in @(Get-ChildItem -LiteralPath $profileDefaultsDirectory -Filter '*.ini' -File)) {
            Copy-Item -LiteralPath $sourcePath.FullName -Destination (Join-Path $stagingDirectory $sourcePath.Name) -ErrorAction Stop
        }

        $clientPath = Join-Path $stagingDirectory 'client.ini'
        if (Test-Path -LiteralPath $clientPath -PathType Leaf) {
            $contents = [IO.File]::ReadAllText($clientPath)
            $namePattern = New-Object regex '(?im)^name=.*$'
            $contents = $namePattern.Replace($contents, "name=$character", 1)
            [IO.File]::WriteAllText($clientPath, $contents, (New-Object Text.UTF8Encoding($false)))
        }

        [IO.Directory]::Move($stagingDirectory, $profileDirectory)
    } catch {
        if (Test-Path -LiteralPath $stagingDirectory -PathType Container) {
            [IO.Directory]::Delete($stagingDirectory, $true)
        }
        throw
    }
}

$form = New-Object System.Windows.Forms.Form
$form.Text = 'GrayDR Launcher'
$form.StartPosition = 'CenterScreen'
$form.ClientSize = New-Object System.Drawing.Size(470, 520)
$form.MinimumSize = New-Object System.Drawing.Size(486, 559)
$form.Font = New-Object System.Drawing.Font('Segoe UI', 9)
try {
    $launcherExecutable = Join-Path $PSScriptRoot 'GrayDR Launcher.exe'
    if (Test-Path -LiteralPath $launcherExecutable -PathType Leaf) {
        $form.Icon = [Drawing.Icon]::ExtractAssociatedIcon($launcherExecutable)
    }
} catch { }

$savedLabel = New-Object System.Windows.Forms.Label
$savedLabel.Text = 'Saved DragonRealms characters'
$savedLabel.AutoSize = $true
$savedLabel.Location = New-Object System.Drawing.Point(16, 15)
$form.Controls.Add($savedLabel)

$characterList = New-Object System.Windows.Forms.ListBox
$characterList.Location = New-Object System.Drawing.Point(16, 39)
$characterList.Size = New-Object System.Drawing.Size(438, 238)
$characterList.Anchor = 'Top, Left, Right'
$form.Controls.Add($characterList)

$hintLabel = New-Object System.Windows.Forms.Label
$hintLabel.Text = 'Choose a character, then click Launch.'
$hintLabel.AutoSize = $true
$hintLabel.Location = New-Object System.Drawing.Point(16, 290)
$form.Controls.Add($hintLabel)

$launchButton = New-Object System.Windows.Forms.Button
$launchButton.Text = 'Launch'
$launchButton.Size = New-Object System.Drawing.Size(92, 32)
$launchButton.Location = New-Object System.Drawing.Point(261, 282)
$launchButton.Anchor = 'Top, Right'
$form.Controls.Add($launchButton)

$refreshButton = New-Object System.Windows.Forms.Button
$refreshButton.Text = 'Refresh'
$refreshButton.Size = New-Object System.Drawing.Size(92, 32)
$refreshButton.Location = New-Object System.Drawing.Point(362, 282)
$refreshButton.Anchor = 'Top, Right'
$form.Controls.Add($refreshButton)

$activeLabel = New-Object System.Windows.Forms.Label
$activeLabel.Text = 'Active GrayDR sessions'
$activeLabel.AutoSize = $true
$activeLabel.Location = New-Object System.Drawing.Point(16, 329)
$form.Controls.Add($activeLabel)

$activeList = New-Object System.Windows.Forms.ListBox
$activeList.Location = New-Object System.Drawing.Point(16, 353)
$activeList.Size = New-Object System.Drawing.Size(438, 121)
$activeList.Anchor = 'Top, Bottom, Left, Right'
$activeList.DisplayMember = 'Display'
$form.Controls.Add($activeList)

$statusLabel = New-Object System.Windows.Forms.Label
$statusLabel.Text = 'Ready.'
$statusLabel.AutoEllipsis = $true
$statusLabel.Location = New-Object System.Drawing.Point(16, 489)
$statusLabel.Size = New-Object System.Drawing.Size(438, 20)
$statusLabel.Anchor = 'Bottom, Left, Right'
$form.Controls.Add($statusLabel)

function Refresh-Launcher {
    $selected = [string]$characterList.SelectedItem
    $characterList.BeginUpdate()
    try {
        $characterList.Items.Clear()
        foreach ($entry in @(Get-SavedCharacters)) {
            [void]$characterList.Items.Add([string]$entry.name)
        }
        if ($selected) {
            $index = $characterList.FindStringExact($selected)
            if ($index -ge 0) { $characterList.SelectedIndex = $index }
        }
        if ($characterList.SelectedIndex -lt 0 -and $characterList.Items.Count -gt 0) {
            $characterList.SelectedIndex = 0
        }
    } finally {
        $characterList.EndUpdate()
    }

    $activeList.Items.Clear()
    foreach ($session in @(Get-GrayDrProcesses)) {
        [void]$activeList.Items.Add($session)
    }
}

function Begin-CharacterLaunch {
    if ($script:pendingLaunch) {
        $statusLabel.Text = "Already waiting for $($script:pendingLaunch.Character)."
        return
    }

    $character = [string]$characterList.SelectedItem
    if ([string]::IsNullOrWhiteSpace($character)) {
        Show-LauncherError 'Select a character first.'
        return
    }
    if ($character -notmatch '^[A-Za-z0-9_-]+$') {
        Show-LauncherError "GrayDR profile names may contain only letters, numbers, underscores, and hyphens."
        return
    }
    try {
        Initialize-ProfileFromDefaults $character
    } catch {
        Show-LauncherError "Could not initialize the $character profile from the GrayDR defaults.`r`n$($_.Exception.Message)"
        return
    }
    if (Test-GrayDrProfileRunning $character) {
        $statusLabel.Text = "$character already has an active GrayDR window."
        return
    }

    $sessionPath = Get-SessionPath $character
    $existingDescriptor = if (Test-Path -LiteralPath $sessionPath) { Read-SessionDescriptor $sessionPath } else { $null }
    if ($existingDescriptor) {
        if (-not (Test-LocalListener ([int]$existingDescriptor.port))) {
            if (Test-MatchingLichProcess $character) {
                $statusLabel.Text = "$character has a Lich session that is still starting or unavailable."
                Show-LauncherError "$character has a running Lich process that is not yet available for attachment. Wait a moment or close that session before launching another copy."
                return
            }
            try {
                Remove-Item -LiteralPath $sessionPath -Force -ErrorAction Stop
                $statusLabel.Text = "Removed a stale $character Lich session record."
            } catch {
                Show-LauncherError "Could not remove the stale $character Lich session record.`r`n$($_.Exception.Message)"
                return
            }
        } else {
            try {
                Start-GrayDrAttachment $character ([int]$existingDescriptor.port)
                $statusLabel.Text = "Attached GrayDR to the existing $character Lich session."
                Start-Sleep -Milliseconds 200
                Refresh-Launcher
            } catch {
                Show-LauncherError $_.Exception.Message
            }
            return
        }
    }

    if (-not (Test-Path -LiteralPath $rubyWindowless -PathType Leaf)) {
        Show-LauncherError "Ruby was not found: $rubyWindowless"
        return
    }
    if (-not (Test-Path -LiteralPath $lichScript -PathType Leaf)) {
        Show-LauncherError "Lich was not found: $lichScript"
        return
    }

    try {
        $startInfo = New-Object System.Diagnostics.ProcessStartInfo
        $startInfo.FileName = $rubyWindowless
        $startInfo.Arguments = ('"{0}" --login "{1}" --headless auto --stormfront' -f $lichScript, $character)
        $startInfo.WorkingDirectory = Split-Path -Parent $lichScript
        $startInfo.UseShellExecute = $false
        $startInfo.CreateNoWindow = $true
        $lichProcess = [System.Diagnostics.Process]::Start($startInfo)
        $script:pendingLaunch = [pscustomobject]@{
            Character = $character
            SessionPath = $sessionPath
            Process = $lichProcess
            Deadline = [DateTime]::UtcNow.AddSeconds(120)
        }
        $launchButton.Enabled = $false
        $statusLabel.Text = "Logging in $character through Lich..."
    } catch {
        Show-LauncherError "Could not start Lich.`r`n$($_.Exception.Message)"
    }
}

$launchButton.Add_Click({ Begin-CharacterLaunch })
$characterList.Add_DoubleClick({ Begin-CharacterLaunch })
$refreshButton.Add_Click({
    try {
        Refresh-Launcher
        $statusLabel.Text = 'Saved characters and active sessions refreshed.'
    } catch {
        Show-LauncherError $_.Exception.Message
    }
})

$pollTimer = New-Object System.Windows.Forms.Timer
$pollTimer.Interval = 300
$pollTimer.Add_Tick({
    if (-not $script:pendingLaunch) { return }
    $pending = $script:pendingLaunch

    if (Test-Path -LiteralPath $pending.SessionPath) {
        $descriptor = Read-SessionDescriptor $pending.SessionPath
        if ($descriptor) {
            try {
                Start-GrayDrAttachment $pending.Character ([int]$descriptor.port)
                $statusLabel.Text = "Launched $($pending.Character)."
                $script:pendingLaunch = $null
                $launchButton.Enabled = $true
                Start-Sleep -Milliseconds 200
                Refresh-Launcher
            } catch {
                $script:pendingLaunch = $null
                $launchButton.Enabled = $true
                Show-LauncherError $_.Exception.Message
            }
            return
        }
    }

    if ($pending.Process.HasExited) {
        $script:pendingLaunch = $null
        $launchButton.Enabled = $true
        Show-LauncherError "Lich exited before $($pending.Character) became available."
    } elseif ([DateTime]::UtcNow -gt $pending.Deadline) {
        $script:pendingLaunch = $null
        $launchButton.Enabled = $true
        Show-LauncherError "Timed out waiting for Lich to log in $($pending.Character)."
    }
})
$pollTimer.Start()

$sessionRefreshTimer = New-Object System.Windows.Forms.Timer
$sessionRefreshTimer.Interval = 3000
$sessionRefreshTimer.Add_Tick({
    if (-not $script:pendingLaunch) {
        $activeList.Items.Clear()
        foreach ($session in @(Get-GrayDrProcesses)) {
            [void]$activeList.Items.Add($session)
        }
    }
})
$sessionRefreshTimer.Start()

$form.Add_Shown({
    try {
        Refresh-Launcher
    } catch {
        Show-LauncherError $_.Exception.Message
    }
})

[void]$form.ShowDialog()

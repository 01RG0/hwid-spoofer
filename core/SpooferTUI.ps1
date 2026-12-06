#Requires -Version 5.1
# SpooferTUI.ps1 — Interactive terminal UI for HWID Spoofer

# ── Layout ────────────────────────────────────────────────────────────────────
$script:TUI_W       = 100
$script:TUI_H       = 40
$script:TUI_VERSION = '1.0'
# Row map:  0=title  1=══sep  2=╔box  3..35=content  36=╚box  37=══sep  38=status  39=hints

# ── Settings — in-memory toggles for which steps Full Spoof runs ──────────────
$script:TuiSettings = [ordered]@{
    'Registry Identity' = $true
    'MAC Addresses'     = $true
    'IPv6 Temporary'    = $true
    'ARP Cache'         = $true
    'Filesystem Traces' = $true
    'Event Logs'        = $true
    'Execution History' = $true
    'Device Enum'       = $true
    'Account Tokens'    = $true
    'HWID File Scan'    = $true
    'Shadow Copies'     = $true
    'Router MAC / UPnP' = $true
}

$script:TuiSettingFns = [ordered]@{
    'Registry Identity' = { Set-RegistryIdentity }
    'MAC Addresses'     = { Set-MacAddresses }
    'IPv6 Temporary'    = { Set-IPv6Temporary }
    'ARP Cache'         = { Clear-ArpCache }
    'Filesystem Traces' = { Clear-Traces }
    'Event Logs'        = { Clear-EventLogs }
    'Execution History' = { Clear-ExecutionHistory }
    'Device Enum'       = { Clear-DeviceEnum }
    'Account Tokens'    = { Clear-AccountTokens }
    'HWID File Scan'    = { Clear-HwidFiles }
    'Shadow Copies'     = { Remove-AllShadowCopies }
    'Router MAC / UPnP' = { Set-NetworkNeighborSpoof }
}

# ── Console primitives ────────────────────────────────────────────────────────

function script:Set-TuiSize {
    try {
        # Buffer must be at least as large as the window
        if ([Console]::BufferWidth  -lt $script:TUI_W)     { [Console]::BufferWidth  = $script:TUI_W }
        if ([Console]::BufferHeight -lt $script:TUI_H + 1) { [Console]::BufferHeight = $script:TUI_H + 1 }
        [Console]::SetWindowSize($script:TUI_W, $script:TUI_H)
    } catch {
        # Terminal may not support resize — proceed with whatever size we have
    }
}

function script:Write-At {
    param(
        [int]$X, [int]$Y, [string]$Text,
        [ConsoleColor]$Fg = [ConsoleColor]::White,
        [ConsoleColor]$Bg = [ConsoleColor]::DarkBlue
    )
    if ($Y -lt 0 -or $Y -ge $script:TUI_H) { return }
    [Console]::SetCursorPosition($X, $Y)
    [Console]::ForegroundColor = $Fg
    [Console]::BackgroundColor = $Bg
    [Console]::Write($Text)
}

function script:Clear-TuiBackground {
    [Console]::BackgroundColor = [ConsoleColor]::DarkBlue
    [Console]::ForegroundColor = [ConsoleColor]::White
    [Console]::Clear()
}

function script:Draw-Header {
    $now    = Get-Date -Format 'yyyy-MM-dd  HH:mm:ss'
    $title  = "  [H] HWID SPOOFER  v$($script:TUI_VERSION)"
    $dateR  = "$now  "
    $pad    = $script:TUI_W - $title.Length - $dateR.Length
    if ($pad -lt 0) { $pad = 0 }

    # Row 0 — title bar
    script:Write-At 0 0 (" " * $script:TUI_W) ([ConsoleColor]::Cyan) ([ConsoleColor]::DarkBlue)
    script:Write-At 0 0 $title ([ConsoleColor]::Cyan) ([ConsoleColor]::DarkBlue)
    script:Write-At ($title.Length + $pad) 0 $dateR ([ConsoleColor]::White) ([ConsoleColor]::DarkBlue)

    # Row 1 — double-line separator
    script:Write-At 0 1 ([string][char]0x2550 * $script:TUI_W) ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
}

function script:Get-SessionState {
    $f = "$env:ProgramData\HwidSpoofer\session.json"
    if (Test-Path $f) {
        try { return (Get-Content $f -Raw | ConvertFrom-Json) } catch {}
    }
    return $null
}

function script:Draw-StatusBar {
    $state = script:Get-SessionState

    if ($state -and $state.active) {
        $elapsed     = (Get-Date) - [datetime]$state.startTime
        $sessionText = "  SESSION: ACTIVE  |  Started: $($state.startTime)  |  Elapsed: $([int]$elapsed.TotalMinutes)m $($elapsed.Seconds)s  "
        $stateFg     = [ConsoleColor]::Green
    } elseif ($state) {
        $sessionText = "  SESSION: INACTIVE  |  Last started: $($state.startTime)  "
        $stateFg     = [ConsoleColor]::Yellow
    } else {
        $sessionText = "  SESSION: INACTIVE  |  No session on record  "
        $stateFg     = [ConsoleColor]::Gray
    }

    # Row 37 — separator
    script:Write-At 0 37 ([string][char]0x2550 * $script:TUI_W) ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)

    # Row 38 — session state
    $pad38 = $script:TUI_W - $sessionText.Length
    if ($pad38 -lt 0) { $pad38 = 0 }
    script:Write-At 0 38 ($sessionText + " " * $pad38) $stateFg ([ConsoleColor]::DarkBlue)

    # Row 39 — key hints
    $hint  = "  Arrow Keys / Numbers: Navigate     Enter: Select     Esc: Back  "
    $pad39 = $script:TUI_W - $hint.Length
    if ($pad39 -lt 0) { $pad39 = 0 }
    script:Write-At 0 39 ($hint + " " * $pad39) ([ConsoleColor]::DarkGray) ([ConsoleColor]::DarkBlue)
}

function script:Draw-ContentBox {
    # Rows 2-36 form the outer panel
    $hBar = [string][char]0x2550 * ($script:TUI_W - 2)
    script:Write-At 0 2  ("╔" + $hBar + "╗") ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
    for ($r = 3; $r -le 35; $r++) {
        script:Write-At 0                ($r) "║" ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
        script:Write-At ($script:TUI_W-1)($r) "║" ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
    }
    script:Write-At 0 36 ("╚" + $hBar + "╝") ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
}

function script:Clear-ContentArea {
    $blank = " " * ($script:TUI_W - 2)
    for ($r = 3; $r -le 35; $r++) {
        script:Write-At 1 $r $blank ([ConsoleColor]::White) ([ConsoleColor]::DarkBlue)
    }
}

function script:Draw-SectionTitle {
    param([string]$Title, [int]$Row = 4)
    $x = [int](($script:TUI_W - $Title.Length - 4) / 2)
    if ($x -lt 2) { $x = 2 }
    script:Write-At $x $Row       ("  " + $Title + "  ") ([ConsoleColor]::Cyan)    ([ConsoleColor]::DarkBlue)
    script:Write-At $x ($Row + 1) ([string][char]0x2500 * ($Title.Length + 4))     ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
}

function script:Draw-ProgressBar {
    param([int]$Y, [int]$Done, [int]$Total, [string]$Label = '')
    $barW   = 40
    $filled = if ($Total -gt 0) { [int]([Math]::Min($Done / $Total * $barW, $barW)) } else { 0 }
    $bar    = "[" + ([string][char]0x25A0 * $filled) + ([string][char]0x25A1 * ($barW - $filled)) + "]"
    $pct    = if ($Total -gt 0) { [int]($Done / $Total * 100) } else { 0 }
    $text   = "$bar $pct%  $Label"
    $x      = [int](($script:TUI_W - $text.Length) / 2)
    if ($x -lt 2) { $x = 2 }
    script:Write-At $x $Y $text ([ConsoleColor]::Cyan) ([ConsoleColor]::DarkBlue)
}

# ── Color a captured output line ──────────────────────────────────────────────
function script:Get-LineFg {
    param([string]$Line)
    if ($Line -match '^\[+\]')  { return [ConsoleColor]::Green  }
    if ($Line -match '^\[!\]')  { return [ConsoleColor]::Red    }
    if ($Line -match '^\[\*\]') { return [ConsoleColor]::Cyan   }
    if ($Line -match '^={3,}')  { return [ConsoleColor]::Magenta}
    return [ConsoleColor]::White
}

# ── Operation runner ──────────────────────────────────────────────────────────
function script:Invoke-TuiOperation {
    param([string]$OpName, [scriptblock]$Fn)

    script:Clear-ContentArea
    script:Draw-SectionTitle $OpName
    script:Write-At 4 7 "Executing, please wait..." ([ConsoleColor]::Yellow) ([ConsoleColor]::DarkBlue)
    [Console]::CursorVisible = $false

    # Capture Write-Host via information stream (PS 5+: stream 6)
    $lines = @()
    $ok    = $true
    try {
        $lines = @((& { & $Fn } 6>&1) | ForEach-Object { $_.ToString() })
    } catch {
        $lines = @("[!] Operation failed: $_")
        $ok    = $false
    }

    # Count result tokens for the progress bar
    $okCount   = @($lines | Where-Object { $_ -match '^\[+\]' }).Count
    $failCount = @($lines | Where-Object { $_ -match '^\[!\]' }).Count
    $total     = [Math]::Max($okCount + $failCount, 1)

    # Render output
    script:Clear-ContentArea
    script:Draw-SectionTitle $OpName
    $maxRows = 35 - 7 - 4   # leave room for progress bar + press-any-key
    $row     = 7
    foreach ($line in $lines) {
        if ($row - 7 -ge $maxRows) { break }
        $clipped = if ($line.Length -gt $script:TUI_W - 6) { $line.Substring(0, $script:TUI_W - 6) } else { $line }
        script:Write-At 4 $row $clipped (script:Get-LineFg $line) ([ConsoleColor]::DarkBlue)
        $row++
    }

    $resultLabel = if ($ok) { "Complete" } else { "Failed" }
    script:Draw-ProgressBar 32 $okCount $total $resultLabel

    script:Write-At 4 34 "Press any key to continue..." ([ConsoleColor]::DarkGray) ([ConsoleColor]::DarkBlue)
    [Console]::ReadKey($true) | Out-Null
}

# ── Full Spoof (TUI-aware, respects Settings toggles) ─────────────────────────
function script:Invoke-FullSpoofTui {
    $keys  = @($script:TuiSettings.Keys | Where-Object { $script:TuiSettings[$_] })
    $total = $keys.Count
    if ($total -eq 0) {
        script:Clear-ContentArea
        script:Draw-SectionTitle "Full Spoof"
        script:Write-At 4 7 "[!] All steps are disabled in Settings. Nothing to do." ([ConsoleColor]::Red) ([ConsoleColor]::DarkBlue)
        script:Write-At 4 34 "Press any key..." ([ConsoleColor]::DarkGray) ([ConsoleColor]::DarkBlue)
        [Console]::ReadKey($true) | Out-Null
        return
    }

    $allLines = @()
    $done     = 0

    foreach ($stepName in $keys) {
        $fn = $script:TuiSettingFns[$stepName]

        script:Clear-ContentArea
        script:Draw-SectionTitle "Full Spoof"
        script:Write-At 4 7 "Running: $stepName..." ([ConsoleColor]::Yellow) ([ConsoleColor]::DarkBlue)
        script:Draw-ProgressBar 9 $done $total $stepName
        [Console]::CursorVisible = $false

        try {
            $stepLines = @((& { & $fn } 6>&1) | ForEach-Object { $_.ToString() })
            $allLines += $stepLines
            $done++
        } catch {
            $allLines += "[!] $stepName failed: $_"
        }
    }

    # Final result screen
    script:Clear-ContentArea
    script:Draw-SectionTitle "Full Spoof — Complete"

    $maxRows = 22
    $row     = 7
    foreach ($line in $allLines) {
        if ($row - 7 -ge $maxRows) { break }
        $clipped = if ($line.Length -gt $script:TUI_W - 6) { $line.Substring(0, $script:TUI_W - 6) } else { $line }
        script:Write-At 4 $row $clipped (script:Get-LineFg $line) ([ConsoleColor]::DarkBlue)
        $row++
    }

    $okCnt   = @($allLines | Where-Object { $_ -match '^\[+\]' }).Count
    $failCnt = @($allLines | Where-Object { $_ -match '^\[!\]' }).Count
    script:Draw-ProgressBar 30 $done $total "Done — $done/$total steps"

    $summary  = "$okCnt tasks OK   $failCnt failed   Reboot recommended"
    $summaryFg = if ($failCnt -eq 0) { [ConsoleColor]::Green } else { [ConsoleColor]::Yellow }
    $sx = [int](($script:TUI_W - $summary.Length) / 2)
    script:Write-At $sx 32 $summary $summaryFg ([ConsoleColor]::DarkBlue)

    script:Write-At 4 34 "Press any key to continue..." ([ConsoleColor]::DarkGray) ([ConsoleColor]::DarkBlue)
    [Console]::ReadKey($true) | Out-Null
}

# ── Menu renderer + navigator ─────────────────────────────────────────────────
# Returns 1-based index of chosen item, or 0 for Escape.
function script:Show-Menu {
    param([string]$Title, [string[]]$Items)

    $count = $Items.Count
    $sel   = 0

    while ($true) {
        script:Clear-ContentArea
        script:Draw-SectionTitle $Title

        $maxLen = ($Items | Measure-Object Length -Maximum).Maximum + 10
        $menuX  = [int](($script:TUI_W - $maxLen) / 2)
        if ($menuX -lt 2) { $menuX = 2 }

        for ($i = 0; $i -lt $count; $i++) {
            $row  = 7 + $i * 2
            $text = "  [$($i+1)] $($Items[$i])"
            $pad  = $maxLen - $text.Length
            if ($pad -lt 0) { $pad = 0 }
            $text += " " * $pad

            if ($i -eq $sel) {
                script:Write-At $menuX $row $text ([ConsoleColor]::White) ([ConsoleColor]::DarkCyan)
            } else {
                script:Write-At $menuX $row $text ([ConsoleColor]::Cyan) ([ConsoleColor]::DarkBlue)
            }
        }

        script:Draw-StatusBar
        [Console]::CursorVisible = $false

        $key = [Console]::ReadKey($true)
        switch ($key.Key) {
            'UpArrow'   { $sel = ($sel - 1 + $count) % $count }
            'DownArrow' { $sel = ($sel + 1) % $count }
            'Enter'     { return ($sel + 1) }
            'Escape'    { return 0 }
            default {
                if ($key.KeyChar -ge '1' -and $key.KeyChar -le '9') {
                    $n = [int]($key.KeyChar.ToString())
                    if ($n -ge 1 -and $n -le $count) { return $n }
                }
            }
        }
    }
}

# ── Status & Info screen ──────────────────────────────────────────────────────
function script:Show-StatusInfo {
    script:Clear-ContentArea
    script:Draw-SectionTitle "Status & Current Identifiers"

    $row = 7
    function script:InfoRow($lbl, $val, [ConsoleColor]$valFg = [ConsoleColor]::White) {
        script:Write-At 4  $script:_infoR ($lbl.PadRight(22)) ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
        script:Write-At 26 $script:_infoR (": $val")            $valFg               ([ConsoleColor]::DarkBlue)
        $script:_infoR++
    }
    $script:_infoR = $row

    $machineGuid   = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Cryptography'                                         -Name MachineGuid   -EA SilentlyContinue).MachineGuid
    $hwProfileGuid = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\IDConfigDB\Hardware Profiles\0001'      -Name HwProfileGuid -EA SilentlyContinue).HwProfileGuid
    $productId     = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'                            -Name ProductId     -EA SilentlyContinue).ProductId

    script:InfoRow 'MachineGuid'   ($machineGuid   ?? '(not set)')
    script:InfoRow 'HwProfileGuid' ($hwProfileGuid ?? '(not set)')
    script:InfoRow 'ProductId'     ($productId     ?? '(not set)')
    $script:_infoR++

    # Network adapters header
    script:Write-At 4 $script:_infoR "Network Adapters" ([ConsoleColor]::Cyan) ([ConsoleColor]::DarkBlue)
    $script:_infoR++
    script:Write-At 4 $script:_infoR ([string][char]0x2500 * 70) ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
    $script:_infoR++

    $adapters = Get-NetAdapter -Physical -EA SilentlyContinue | Where-Object { $_.Status -ne 'Not Present' }
    foreach ($a in $adapters) {
        if ($script:_infoR -gt 29) { break }
        $macLine = "$($a.Name.PadRight(22))  $($a.MacAddress)  [$($a.Status)]"
        $macFg   = if ($a.Status -eq 'Up') { [ConsoleColor]::Green } else { [ConsoleColor]::Gray }
        script:Write-At 4 $script:_infoR $macLine $macFg ([ConsoleColor]::DarkBlue)
        $script:_infoR++
    }
    $script:_infoR++

    # Session state
    $state = script:Get-SessionState
    if ($state -and $state.active) {
        $elapsed   = (Get-Date) - [datetime]$state.startTime
        script:InfoRow 'Session' "ACTIVE  |  started $($state.startTime)  |  elapsed $([int]$elapsed.TotalMinutes)m $($elapsed.Seconds)s" ([ConsoleColor]::Green)
    } elseif ($state) {
        script:InfoRow 'Session' "INACTIVE  |  last started $($state.startTime)" ([ConsoleColor]::Yellow)
    } else {
        script:InfoRow 'Session' 'INACTIVE  |  no session recorded' ([ConsoleColor]::Gray)
    }

    script:Write-At 4 34 "Press any key to return..." ([ConsoleColor]::DarkGray) ([ConsoleColor]::DarkBlue)
    [Console]::ReadKey($true) | Out-Null
}

# ── Quick Actions submenu ─────────────────────────────────────────────────────
function script:Show-QuickActions {
    $items = @(
        'Registry Only       — Set-RegistryIdentity'
        'MAC Addresses       — Set-MacAddresses'
        'Clear Traces        — Clear-Traces'
        'Clear Event Logs    — Clear-EventLogs'
        'Clear USB Cache     — (handled by driver layer)'
        'Shadow Copies       — Remove-AllShadowCopies'
        'HWID File Scan      — Clear-HwidFiles'
        'UPnP/Router MACs    — Set-NetworkNeighborSpoof'
        'Back'
    )

    while ($true) {
        script:Draw-Header
        script:Draw-ContentBox
        $choice = script:Show-Menu 'Quick Actions' $items

        switch ($choice) {
            1 { script:Invoke-TuiOperation 'Registry Only'    { Set-RegistryIdentity     } }
            2 { script:Invoke-TuiOperation 'MAC Addresses'    { Set-MacAddresses         } }
            3 { script:Invoke-TuiOperation 'Clear Traces'     { Clear-Traces             } }
            4 { script:Invoke-TuiOperation 'Clear Event Logs' { Clear-EventLogs          } }
            5 {
                script:Clear-ContentArea
                script:Draw-SectionTitle 'USB Cache'
                script:Write-At 4 7 "[*] USB cache clearing is handled by the driver layer." ([ConsoleColor]::Yellow) ([ConsoleColor]::DarkBlue)
                script:Write-At 4 8 "    No action taken from the TUI."                     ([ConsoleColor]::Yellow) ([ConsoleColor]::DarkBlue)
                script:Write-At 4 34 "Press any key..." ([ConsoleColor]::DarkGray) ([ConsoleColor]::DarkBlue)
                [Console]::ReadKey($true) | Out-Null
            }
            6 { script:Invoke-TuiOperation 'Shadow Copies'    { Remove-AllShadowCopies   } }
            7 { script:Invoke-TuiOperation 'HWID File Scan'   { Clear-HwidFiles          } }
            8 { script:Invoke-TuiOperation 'UPnP/Router MACs' { Set-NetworkNeighborSpoof } }
            { $_ -eq 9 -or $_ -eq 0 } { return }
        }

        script:Draw-Header
        script:Draw-ContentBox
    }
}

# ── Backup & Restore submenu ──────────────────────────────────────────────────
function script:Show-BackupMenu {
    $backupDir = "$env:ProgramData\HwidSpoofer"

    $items = @(
        'Create Backup       — Export-IdentitySnapshot'
        'Restore Backup      — pick from list'
        'View Backups        — list JSON files'
        'Back'
    )

    while ($true) {
        script:Draw-Header
        script:Draw-ContentBox
        $choice = script:Show-Menu 'Backup & Restore' $items

        switch ($choice) {
            1 {
                # Capture $path in closure so it's visible inside the scriptblock
                $ts   = Get-Date -Format 'yyyyMMdd-HHmmss'
                $path = "$backupDir\backup-$ts.json"
                $fn   = { Export-IdentitySnapshot -Path $path }.GetNewClosure()
                script:Invoke-TuiOperation "Create Backup" $fn
            }
            2 {
                $files = @(Get-ChildItem -Path $backupDir -Filter '*.json' -EA SilentlyContinue |
                    Where-Object  { $_.Name -ne 'session.json' } |
                    Sort-Object LastWriteTime -Descending)

                if ($files.Count -eq 0) {
                    script:Clear-ContentArea
                    script:Draw-SectionTitle 'No Backups'
                    script:Write-At 4 7 "[!] No backup files found in $backupDir" ([ConsoleColor]::Yellow) ([ConsoleColor]::DarkBlue)
                    script:Write-At 4 34 "Press any key..." ([ConsoleColor]::DarkGray) ([ConsoleColor]::DarkBlue)
                    [Console]::ReadKey($true) | Out-Null
                } else {
                    $fileItems = @($files | ForEach-Object { $_.Name }) + 'Cancel'
                    script:Draw-Header; script:Draw-ContentBox
                    $pick = script:Show-Menu 'Select Backup to Restore' $fileItems
                    if ($pick -ge 1 -and $pick -le $files.Count) {
                        $selectedFile = $files[$pick - 1].FullName
                        $fn = { Import-IdentitySnapshot -Path $selectedFile }.GetNewClosure()
                        script:Invoke-TuiOperation "Restore: $($files[$pick-1].Name)" $fn
                    }
                }
            }
            3 {
                script:Clear-ContentArea
                script:Draw-SectionTitle "Backups in $backupDir"

                $files = @(Get-ChildItem -Path $backupDir -Filter '*.json' -EA SilentlyContinue |
                    Sort-Object LastWriteTime -Descending)
                $row = 7
                if ($files.Count -eq 0) {
                    script:Write-At 4 $row "No backup files found." ([ConsoleColor]::Gray) ([ConsoleColor]::DarkBlue)
                } else {
                    script:Write-At 4 $row ("Name".PadRight(42) + "Modified              Size") ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
                    $row++
                    script:Write-At 4 $row ([string][char]0x2500 * 70) ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
                    $row++
                    foreach ($f in $files) {
                        if ($row -gt 33) { break }
                        $size = "$([int]($f.Length / 1KB)) KB"
                        $line = $f.Name.PadRight(42) + $f.LastWriteTime.ToString('yyyy-MM-dd HH:mm').PadRight(22) + $size
                        script:Write-At 4 $row $line ([ConsoleColor]::White) ([ConsoleColor]::DarkBlue)
                        $row++
                    }
                }
                script:Write-At 4 34 "Press any key to return..." ([ConsoleColor]::DarkGray) ([ConsoleColor]::DarkBlue)
                [Console]::ReadKey($true) | Out-Null
            }
            { $_ -eq 4 -or $_ -eq 0 } { return }
        }

        script:Draw-Header
        script:Draw-ContentBox
    }
}

# ── Settings screen ───────────────────────────────────────────────────────────
function script:Show-Settings {
    $keys  = @($script:TuiSettings.Keys)
    $count = $keys.Count
    $sel   = 0

    while ($true) {
        script:Clear-ContentArea
        script:Draw-SectionTitle "Settings — Toggle Spoof Components"
        script:Write-At 4 6 "Space / Enter: toggle     Esc: save & return" ([ConsoleColor]::DarkGray) ([ConsoleColor]::DarkBlue)

        for ($i = 0; $i -lt $count; $i++) {
            $k      = $keys[$i]
            $on     = $script:TuiSettings[$k]
            $check  = if ($on) { "[X]" } else { "[ ]" }
            $checkFg = if ($on) { [ConsoleColor]::Green } else { [ConsoleColor]::Gray }
            $row    = 8 + $i

            if ($i -eq $sel) {
                $blank = " " * 52
                script:Write-At 4 $row $blank                   ([ConsoleColor]::White) ([ConsoleColor]::DarkCyan)
                script:Write-At 4 $row (" $check $k")           ([ConsoleColor]::White) ([ConsoleColor]::DarkCyan)
            } else {
                $blank = " " * 52
                script:Write-At 4 $row $blank                   ([ConsoleColor]::White) ([ConsoleColor]::DarkBlue)
                script:Write-At 4 $row " "                      ([ConsoleColor]::White) ([ConsoleColor]::DarkBlue)
                script:Write-At 5 $row $check                   $checkFg               ([ConsoleColor]::DarkBlue)
                script:Write-At 9 $row " $k"                    ([ConsoleColor]::White) ([ConsoleColor]::DarkBlue)
            }
        }

        # Enabled count hint
        $enabled = @($script:TuiSettings.Values | Where-Object { $_ }).Count
        script:Write-At 4 ($count + 9) "$enabled / $count steps enabled for Full Spoof" ([ConsoleColor]::DarkGray) ([ConsoleColor]::DarkBlue)

        script:Draw-StatusBar
        [Console]::CursorVisible = $false
        $key = [Console]::ReadKey($true)

        switch ($key.Key) {
            'UpArrow'          { $sel = ($sel - 1 + $count) % $count }
            'DownArrow'        { $sel = ($sel + 1) % $count }
            'Enter'            { $script:TuiSettings[$keys[$sel]] = -not $script:TuiSettings[$keys[$sel]] }
            'Spacebar'         { $script:TuiSettings[$keys[$sel]] = -not $script:TuiSettings[$keys[$sel]] }
            'Escape'           { return }
        }
    }
}

# ── Entry point ───────────────────────────────────────────────────────────────
function Start-SpooferTUI {
    [CmdletBinding()]
    param()

    # Elevation check
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    $pr = New-Object Security.Principal.WindowsPrincipal($id)
    if (-not $pr.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw "Start-SpooferTUI requires an elevated (Administrator) PowerShell session."
    }

    # Load module if functions not yet present
    if (-not (Get-Command 'Invoke-FullSpoof' -ErrorAction SilentlyContinue)) {
        $modPath = Join-Path $PSScriptRoot 'Spoofer.psm1'
        if (Test-Path $modPath) {
            Import-Module $modPath -Force -ErrorAction Stop
        } else {
            throw "Spoofer.psm1 not found at $modPath"
        }
    }

    # Stash original console state; always restore on exit
    $origFg     = [Console]::ForegroundColor
    $origBg     = [Console]::BackgroundColor
    $origCursor = [Console]::CursorVisible
    $origTitle  = [Console]::Title

    try {
        [Console]::Title          = 'HWID Spoofer TUI'
        [Console]::CursorVisible  = $false
        script:Set-TuiSize
        script:Clear-TuiBackground

        $mainItems = @(
            'Full Spoof          — run all enabled steps'
            'Session Toggle      — Start/Stop session'
            'Quick Actions       — individual operations'
            'Backup & Restore    — snapshots'
            'Status & Info       — current HWIDs'
            'Settings            — configure spoof components'
            'Exit'
        )

        while ($true) {
            # Refresh session toggle label each loop
            $state = script:Get-SessionState
            $mainItems[1] = if ($state -and $state.active) {
                'Session Toggle      — Stop session  [ACTIVE]'
            } else {
                'Session Toggle      — Start session'
            }

            script:Draw-Header
            script:Draw-ContentBox
            $choice = script:Show-Menu 'Main Menu' $mainItems

            switch ($choice) {
                1 { script:Invoke-FullSpoofTui }
                2 {
                    if ($state -and $state.active) {
                        script:Invoke-TuiOperation 'Stop Session'  { Stop-SpoofSession  }
                    } else {
                        script:Invoke-TuiOperation 'Start Session' { Start-SpoofSession }
                    }
                }
                3 { script:Show-QuickActions }
                4 { script:Show-BackupMenu   }
                5 {
                    script:Draw-Header; script:Draw-ContentBox
                    script:Show-StatusInfo
                }
                6 {
                    script:Draw-Header; script:Draw-ContentBox
                    script:Show-Settings
                }
                { $_ -eq 7 -or $_ -eq 0 } {
                    script:Clear-ContentArea
                    $q = "  Exit HWID Spoofer TUI?   [Y] Yes     [N] No  "
                    $qx = [int](($script:TUI_W - $q.Length) / 2)
                    script:Write-At $qx 15 $q ([ConsoleColor]::Cyan) ([ConsoleColor]::DarkBlue)
                    script:Write-At $qx 16 ([string][char]0x2500 * $q.Length) ([ConsoleColor]::DarkCyan) ([ConsoleColor]::DarkBlue)
                    $confirm = [Console]::ReadKey($true)
                    if ($confirm.KeyChar -eq 'y' -or $confirm.KeyChar -eq 'Y' -or $confirm.Key -eq 'Enter') {
                        return
                    }
                }
            }
        }
    } finally {
        # Always restore console
        [Console]::ForegroundColor = $origFg
        [Console]::BackgroundColor = $origBg
        [Console]::CursorVisible   = $origCursor
        [Console]::Title           = $origTitle
        [Console]::Clear()
        Write-Host "HWID Spoofer TUI exited." -ForegroundColor Cyan
    }
}

#Requires -Version 5.1
#Requires -RunAsAdministrator

function Get-CurrentHWIDs {
    $guid = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Cryptography' -Name MachineGuid -ErrorAction SilentlyContinue).MachineGuid
    $hwp  = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\IDConfigDB\Hardware Profiles\0001' `
                -Name HwProfileGuid -ErrorAction SilentlyContinue).HwProfileGuid
    $pid_ = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' `
                -Name ProductId -ErrorAction SilentlyContinue).ProductId

    $macs = @(Get-NetAdapter -ErrorAction SilentlyContinue |
        Where-Object { $_.MacAddress -match '^[0-9A-Fa-f]' } |
        ForEach-Object {
            $raw = $_.MacAddress -replace '[^0-9A-Fa-f]', ''
            if ($raw.Length -eq 12) {
                $raw                                                              # XXXXXXXXXXXX
                ($raw -replace '(.{2})(?!$)', '$1:')                             # XX:XX:XX:XX:XX:XX
                ($raw -replace '(.{2})(?!$)', '$1-')                             # XX-XX-XX-XX-XX-XX
            }
        } | Where-Object { $_ } | Select-Object -Unique)

    return @{
        MachineGuid  = $guid
        HwProfileGuid= $hwp
        ProductId    = $pid_
        ComputerName = $env:COMPUTERNAME
        MACs         = $macs
    }
}

function Find-HwidFiles {
    [CmdletBinding()] param()

    $ids = Get-CurrentHWIDs
    $patterns = @(
        $ids.MachineGuid
        $ids.HwProfileGuid
        $ids.ProductId
        $ids.ComputerName
    ) + $ids.MACs | Where-Object { $_ }

    if (-not $patterns) { return @() }

    $searchRoots = @(
        "$env:LOCALAPPDATA",
        "$env:APPDATA",
        "$env:ProgramData",
        "$env:TEMP",
        "$env:WINDIR\Temp"
    )
    $extensions = @('*.log','*.json','*.dat','*')   # last entry covers %TEMP% / WinTemp loosely

    # Build a combined regex once — faster than looping Select-String per pattern
    $regex = ($patterns | ForEach-Object { [regex]::Escape($_) }) -join '|'

    $results = [System.Collections.Generic.List[PSCustomObject]]::new()

    foreach ($root in $searchRoots) {
        if (-not (Test-Path $root)) { continue }

        Get-ChildItem -Path $root -Recurse -File -Force -ErrorAction SilentlyContinue |
        Where-Object {
            $_.Length -le 10MB -and
            (
                $root -match '\\Temp$' -or
                $_.Extension -in @('.log','.json','.dat')
            )
        } |
        ForEach-Object {
            $file = $_
            # Binary check: read only first 512 bytes via FileStream (ReadAllBytes + pipeline wastes up to 10 MB)
            $isBinary = $false
            $fs = $null
            try {
                $fs  = [System.IO.File]::OpenRead($file.FullName)
                $buf = New-Object byte[] 512
                $n   = $fs.Read($buf, 0, 512)
                if ($n -gt 0 -and ($buf[0..($n - 1)] -contains [byte]0)) { $isBinary = $true }
            } catch { return }
            finally { if ($fs) { $fs.Close() } }
            if ($isBinary) { return }

            $hits = Select-String -Path $file.FullName -Pattern $regex -ErrorAction SilentlyContinue
            if ($hits) {
                $results.Add([PSCustomObject]@{
                    Path           = $file.FullName
                    MatchedPattern = ($hits.Matches.Value | Select-Object -Unique) -join ', '
                    LineNumbers    = ($hits.LineNumber | Select-Object -Unique) -join ', '
                })
            }
        }
    }

    return $results
}

function Clear-HwidFiles {
    [CmdletBinding()] param()

    $ids   = Get-CurrentHWIDs
    $files = Find-HwidFiles
    $total = 0

    foreach ($entry in $files) {
        try {
            $content = [System.IO.File]::ReadAllText($entry.Path)
            $count   = 0

            # Replace GUIDs (MachineGuid, HwProfileGuid) with a fresh random GUID same format
            foreach ($src in @($ids.MachineGuid, $ids.HwProfileGuid) | Where-Object { $_ }) {
                $escaped = [regex]::Escape($src)
                $n = ([regex]::Matches($content, $escaped)).Count
                if ($n -gt 0) {
                    $content = $content -replace $escaped, [guid]::NewGuid().ToString()
                    $count  += $n
                }
            }

            # Replace MACs with a random locally-administered MAC in matching format
            foreach ($mac in $ids.MACs) {
                $escaped = [regex]::Escape($mac)
                $n = ([regex]::Matches($content, $escaped)).Count
                if ($n -gt 0) {
                    # Generate locally-administered MAC (second nibble set bit 1)
                    $rnd  = [System.Security.Cryptography.RandomNumberGenerator]::Create()
                    $buf  = New-Object byte[] 6
                    $rnd.GetBytes($buf)
                    $buf[0] = ($buf[0] -bor 0x02) -band 0xFE   # locally administered, unicast
                    $raw  = ($buf | ForEach-Object { $_.ToString('X2') }) -join ''
                    $replacement = switch ($mac.Length) {
                        12 { $raw }
                        17 {
                            if ($mac -match ':') { $raw -replace '(.{2})(?!$)', '$1:' }
                            else                 { $raw -replace '(.{2})(?!$)', '$1-' }
                        }
                        default { $raw }
                    }
                    $content = $content -replace $escaped, $replacement
                    $count  += $n
                }
            }

            # Replace ProductId with same-format random string (XXXXX-XXXXX-XXXXX-XXXXX)
            if ($ids.ProductId) {
                $escaped = [regex]::Escape($ids.ProductId)
                $n = ([regex]::Matches($content, $escaped)).Count
                if ($n -gt 0) {
                    $rnd  = -join ((1..4) | ForEach-Object { -join ((1..5) | ForEach-Object { '{0:X}' -f (Get-Random -Max 16) }) })
                    $newPid = ($rnd -split '(.{5})' | Where-Object { $_ }) -join '-'
                    $content = $content -replace $escaped, $newPid
                    $count  += $n
                }
            }

            # Replace ComputerName
            if ($ids.ComputerName) {
                $escaped = [regex]::Escape($ids.ComputerName)
                $n = ([regex]::Matches($content, $escaped)).Count
                if ($n -gt 0) {
                    $newName = 'DESKTOP-' + (-join ((1..7) | ForEach-Object { [char](Get-Random -Min 65 -Max 91) }))
                    $content = $content -replace $escaped, $newName
                    $count  += $n
                }
            }

            if ($count -gt 0) {
                [System.IO.File]::WriteAllText($entry.Path, $content)
                Write-Host "[CLEANED] $($entry.Path) ($count replacements)" -ForegroundColor Green
                $total++
            }
        } catch {
            Write-Warning "[HwidScan] Could not clean $($entry.Path): $_"
        }
    }

    # Delete known anti-cheat cache paths (not redact — wipe)
    $deletePaths = @(
        "$env:LOCALAPPDATA\EasyAntiCheat"
        "$env:ProgramData\BattlEye"
    )
    foreach ($dp in $deletePaths) {
        if (Test-Path $dp) {
            Remove-Item -Path $dp -Recurse -Force -ErrorAction SilentlyContinue
            Write-Host "[DELETED] $dp" -ForegroundColor Yellow
        }
    }

    # AC subfolders under LocalPackages (TokenBroker sibling)
    Get-ChildItem "$env:LOCALAPPDATA\Packages" -Directory -ErrorAction SilentlyContinue |
    ForEach-Object {
        $ac = Join-Path $_.FullName 'AC'
        if (Test-Path $ac) {
            Remove-Item -Path $ac -Recurse -Force -ErrorAction SilentlyContinue
        }
    }

    # Targeted recursive patterns — Resolve-Path does not support ** in PS 5.1; use Get-ChildItem -Recurse
    Get-ChildItem -Path $env:LOCALAPPDATA -Recurse -Filter 'device_*.json' -ErrorAction SilentlyContinue |
        Where-Object { $_.DirectoryName -match '\\cfg$' } |
        ForEach-Object {
            Remove-Item -Path $_.FullName -Force -ErrorAction SilentlyContinue
            Write-Host "[DELETED] $($_.FullName)" -ForegroundColor Yellow
        }
    Get-ChildItem -Path $env:LOCALAPPDATA -Recurse -Filter 'hwid*.log' -ErrorAction SilentlyContinue |
        Where-Object { $_.DirectoryName -match '\\logs$' } |
        ForEach-Object {
            Remove-Item -Path $_.FullName -Force -ErrorAction SilentlyContinue
            Write-Host "[DELETED] $($_.FullName)" -ForegroundColor Yellow
        }

    Write-Host "[HwidScan] $total file(s) cleaned." -ForegroundColor Cyan
    return $total
}

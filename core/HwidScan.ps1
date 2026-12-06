#Requires -RunAsAdministrator
#Requires -Version 5.1

function Get-CurrentHWIDs {
    $macs = @()
    Get-NetAdapter -Physical -ErrorAction SilentlyContinue | ForEach-Object {
        $mac = $_.MacAddress -replace '-',':'
        $macs += $mac
        $macs += ($mac -replace ':','')
        $macs += ($mac -replace ':','-')
    }
    return @{
        MachineGuid = (Get-ItemPropertyValue 'HKLM:\SOFTWARE\Microsoft\Cryptography' -Name 'MachineGuid' -ErrorAction SilentlyContinue)
        ProductId   = (Get-ItemPropertyValue 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -Name 'ProductId' -ErrorAction SilentlyContinue)
        ComputerName = $env:COMPUTERNAME
        MACs        = $macs
    }
}

function Find-HwidFiles {
    [CmdletBinding()]
    param()

    $hwids   = Get-CurrentHWIDs
    $patterns = @($hwids.MachineGuid, $hwids.ProductId, $hwids.ComputerName) + $hwids.MACs |
                Where-Object { $_ -and $_.Length -gt 5 }

    $scanPaths = @(
        "$env:LOCALAPPDATA\*.log", "$env:LOCALAPPDATA\*.json",
        "$env:APPDATA\*.log",      "$env:APPDATA\*.json",
        "$env:TEMP\*",             "$env:ProgramData\*.log", "$env:ProgramData\*.json"
    )

    $results = @()
    foreach ($glob in $scanPaths) {
        $dir    = Split-Path $glob -Parent
        $filter = Split-Path $glob -Leaf
        if (-not (Test-Path $dir)) { continue }
        Get-ChildItem -Path $dir -Filter $filter -Recurse -ErrorAction SilentlyContinue |
            Where-Object { -not $_.PSIsContainer -and $_.Length -lt 10MB } |
            ForEach-Object {
                # Binary check -- read first 512 bytes only
                try {
                    $fs = [System.IO.File]::OpenRead($_.FullName)
                    $buf = New-Object byte[] 512
                    $read = $fs.Read($buf, 0, 512)
                    $fs.Close()
                    if ($buf[0..$($read-1)] -contains 0) { return } # binary file
                } catch { return }

                $content = Get-Content $_.FullName -Raw -ErrorAction SilentlyContinue
                if (-not $content) { return }

                foreach ($p in $patterns) {
                    if ($content -match [regex]::Escape($p)) {
                        $results += [PSCustomObject]@{ Path = $_.FullName; Pattern = $p }
                        break
                    }
                }
            }
    }
    return $results
}

function Clear-HwidFiles {
    [CmdletBinding()]
    param()

    Write-Host '[*] Scanning for files containing HWID strings...' -ForegroundColor Cyan

    $hwids    = Get-CurrentHWIDs
    $patterns = @($hwids.MachineGuid, $hwids.ProductId, $hwids.ComputerName) + $hwids.MACs |
                Where-Object { $_ -and $_.Length -gt 5 }
    $files    = Find-HwidFiles
    $cleaned  = 0

    foreach ($hit in $files) {
        try {
            $content = Get-Content $hit.Path -Raw -ErrorAction Stop
            $newContent = $content
            foreach ($p in $patterns) {
                $fake = [System.Guid]::NewGuid().ToString().Substring(0, $p.Length)
                $newContent = $newContent -replace [regex]::Escape($p), $fake
            }
            if ($newContent -ne $content) {
                Set-Content -Path $hit.Path -Value $newContent -Encoding UTF8 -Force
                Write-Host "    [CLEANED] $($hit.Path)"
                $cleaned++
            }
        } catch {}
    }

    # Delete known anti-cheat cache dirs
    @(
        "$env:LOCALAPPDATA\EasyAntiCheat",
        "$env:ProgramData\BattlEye"
    ) | ForEach-Object {
        if (Test-Path $_) {
            Remove-Item -Path $_ -Recurse -Force -ErrorAction SilentlyContinue
            Write-Host "    Deleted: $_"
        }
    }

    # Delete device_*.json in AppData subdirs
    Get-ChildItem "$env:LOCALAPPDATA" -Recurse -Filter 'device_*.json' -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue

    Write-Host "[+] HWID file scan complete. $cleaned files cleaned." -ForegroundColor Green
}

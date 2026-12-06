#Requires -RunAsAdministrator

$script:NicClassKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4D36E972-E325-11CE-BFC1-08002BE10318}'

function Export-IdentitySnapshot {
    [CmdletBinding()]
    param(
        [string]$Path = ''
    )

    # Auto-generate path if not supplied
    if (-not $Path) {
        $dir = "$env:ProgramData\HwidSpoofer"
        if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
        $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
        $Path  = "$dir\backup-$stamp.json"
    }

    # Collect MACs: prefer registry NetworkAddress (the value Set-MacAddresses writes); fall back to adapter's current MAC.
    $macs = @{}
    $adapters = Get-NetAdapter -Physical -ErrorAction SilentlyContinue |
        Where-Object { $_.Status -ne 'Not Present' }
    foreach ($adapter in $adapters) {
        $subkeys = Get-ChildItem -Path $script:NicClassKey -ErrorAction SilentlyContinue |
            Where-Object {
                (Get-ItemProperty -Path $_.PSPath -Name 'NetCfgInstanceId' -ErrorAction SilentlyContinue).NetCfgInstanceId -eq $adapter.InterfaceGuid
            }
        if ($subkeys) {
            $regMac = (Get-ItemProperty -Path $subkeys[0].PSPath -Name 'NetworkAddress' -ErrorAction SilentlyContinue).NetworkAddress
            $macs[$adapter.InterfaceGuid] = if ($regMac) { $regMac } else { $adapter.MacAddress -replace '-', '' }
        } else {
            $macs[$adapter.InterfaceGuid] = $adapter.MacAddress -replace '-', ''
        }
    }

    $snap = [PSCustomObject]@{
        Timestamp     = (Get-Date -Format 'o')
        MachineGuid   = (Get-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Cryptography'                                              -Name 'MachineGuid'    -ErrorAction SilentlyContinue).MachineGuid
        HwProfileGuid = (Get-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\IDConfigDB\Hardware Profiles\0001'            -Name 'HwProfileGuid'  -ErrorAction SilentlyContinue).HwProfileGuid
        ProductId     = (Get-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'                                  -Name 'ProductId'      -ErrorAction SilentlyContinue).ProductId
        InstallDate   = (Get-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'                                  -Name 'InstallDate'    -ErrorAction SilentlyContinue).InstallDate
        SQMMachineId  = (Get-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\SQMClient'                                                  -Name 'MachineId'      -ErrorAction SilentlyContinue).MachineId
        MacAddresses  = $macs
    }

    $dir = Split-Path $Path -Parent
    if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }

    $snap | ConvertTo-Json -Depth 5 | Set-Content -Path $Path -Encoding UTF8
    Write-Host "[+] Snapshot saved -> $Path" -ForegroundColor Green
    return $snap
}

function Import-IdentitySnapshot {
    [CmdletBinding()]
    param(
        [string]$Path = ''
    )

    # Auto-find most recent backup if not supplied
    if (-not $Path) {
        $dir   = "$env:ProgramData\HwidSpoofer"
        $latest = Get-ChildItem "$dir\backup-*.json" -ErrorAction SilentlyContinue |
                  Sort-Object CreationTime -Descending | Select-Object -First 1
        if (-not $latest) { Write-Error "No backups found in $dir"; return }
        $Path = $latest.FullName
        Write-Host "[*] Using most recent backup: $Path" -ForegroundColor Gray
    }

    if (-not (Test-Path $Path)) {
        Write-Host "[!] Snapshot file not found: $Path" -ForegroundColor Red
        return
    }

    $snap = Get-Content -Path $Path -Raw | ConvertFrom-Json

    if ($snap.MachineGuid) {
        Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Cryptography' -Name 'MachineGuid' -Value $snap.MachineGuid -Type String -Force
        Write-Host "    MachineGuid       -> $($snap.MachineGuid)"
    }

    $hpPath = 'HKLM:\SYSTEM\CurrentControlSet\Control\IDConfigDB\Hardware Profiles\0001'
    if ($snap.HwProfileGuid -and (Test-Path $hpPath)) {
        Set-ItemProperty -Path $hpPath -Name 'HwProfileGuid' -Value $snap.HwProfileGuid -Type String -Force
        Write-Host "    HwProfileGuid     -> $($snap.HwProfileGuid)"
    }

    if ($snap.ProductId) {
        Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -Name 'ProductId' -Value $snap.ProductId -Type String -Force
        Write-Host "    ProductId         -> $($snap.ProductId)"
    }

    if ($snap.InstallDate) {
        Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -Name 'InstallDate' -Value $snap.InstallDate -Type DWord -Force
        Write-Host "    InstallDate       -> $($snap.InstallDate)"
    }

    if ($snap.SQMMachineId) {
        $sqmPath = 'HKLM:\SOFTWARE\Microsoft\SQMClient'
        if (-not (Test-Path $sqmPath)) { New-Item -Path $sqmPath -Force | Out-Null }
        Set-ItemProperty -Path $sqmPath -Name 'MachineId' -Value $snap.SQMMachineId -Type String -Force
        Write-Host "    SQMClient MachineId -> $($snap.SQMMachineId)"
    }

    # Restore MACs
    if ($snap.MacAddresses) {
        $macTable = @{}
        $snap.MacAddresses.PSObject.Properties | ForEach-Object { $macTable[$_.Name] = $_.Value }

        $adapters = Get-NetAdapter -Physical -ErrorAction SilentlyContinue |
            Where-Object { $_.Status -ne 'Not Present' }
        foreach ($adapter in $adapters) {
            $origMac = $macTable[$adapter.InterfaceGuid]
            if (-not $origMac) { continue }

            $subkeys = Get-ChildItem -Path $script:NicClassKey -ErrorAction SilentlyContinue |
                Where-Object {
                    (Get-ItemProperty -Path $_.PSPath -Name 'NetCfgInstanceId' -ErrorAction SilentlyContinue).NetCfgInstanceId -eq $adapter.InterfaceGuid
                }

            if ($subkeys) {
                foreach ($key in $subkeys) {
                    Set-ItemProperty -Path $key.PSPath -Name 'NetworkAddress' -Value $origMac -Type String -Force
                }
                try {
                    Disable-NetAdapter -Name $adapter.Name -Confirm:$false -ErrorAction Stop
                    Start-Sleep -Milliseconds 500
                    Enable-NetAdapter -Name $adapter.Name -Confirm:$false -ErrorAction Stop
                    Write-Host "    [$($adapter.Name)] MAC -> $($origMac -replace '(.{2})(?!$)', '$1:')"
                } catch {
                    Write-Host "    [$($adapter.Name)] MAC written but adapter reset failed: $_" -ForegroundColor Yellow
                }
            }
        }
    }

    Write-Host "[+] Identity restored from $Path" -ForegroundColor Green
}

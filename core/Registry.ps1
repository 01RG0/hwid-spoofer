#Requires -RunAsAdministrator
#Requires -Version 5.1

function New-RandomGuid {
    return [System.Guid]::NewGuid().ToString('B').ToUpper()
}

function New-RandomProductId {
    $r  = { Get-Random -Minimum 10000 -Maximum 99999 }
    $r3 = { Get-Random -Minimum 100   -Maximum 999   }
    $r7 = { Get-Random -Minimum 1000000 -Maximum 9999999 }
    return '{0}-{1}-{2}-{3}' -f (&$r), (&$r3), (&$r7), (&$r)
}

function Set-RegistryIdentity {
    [CmdletBinding()]
    param()

    Write-Host '[*] Randomizing registry identity...' -ForegroundColor Cyan

    # MachineGuid
    $guid = New-RandomGuid
    try {
        Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Cryptography' -Name 'MachineGuid' -Value $guid -Type String -Force -ErrorAction Stop
        Write-Host "    MachineGuid       -> $guid"
    } catch { Write-Host "    MachineGuid write failed: $_" -ForegroundColor Yellow }

    # HwProfileGuid
    $hpGuid = New-RandomGuid
    $hpPath = 'HKLM:\SYSTEM\CurrentControlSet\Control\IDConfigDB\Hardware Profiles\0001'
    if (Test-Path $hpPath) {
        try {
            Set-ItemProperty -Path $hpPath -Name 'HwProfileGuid' -Value $hpGuid -Type String -Force -ErrorAction Stop
            Write-Host "    HwProfileGuid     -> $hpGuid"
        } catch { Write-Host "    HwProfileGuid write failed: $_" -ForegroundColor Yellow }
    }

    # ProductId
    $prodId = New-RandomProductId
    try {
        Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -Name 'ProductId' -Value $prodId -Type String -Force -ErrorAction Stop
        Write-Host "    ProductId         -> $prodId"
    } catch { Write-Host "    ProductId write failed: $_" -ForegroundColor Yellow }

    # InstallDate + InstallTime
    $daysAgo    = Get-Random -Minimum 90 -Maximum 730
    $installDT  = (Get-Date).AddDays(-$daysAgo)
    $installDate = [int][double]::Parse($installDT.Subtract([datetime]'1970-01-01').TotalSeconds)
    $installTime = [long]($installDT - [datetime]'1601-01-01').TotalMilliseconds * 10000
    try {
        Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -Name 'InstallDate'  -Value $installDate -Type DWord -Force -ErrorAction Stop
        Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -Name 'InstallTime'  -Value $installTime -Type QWord -Force -ErrorAction Stop
        Write-Host "    InstallDate       -> $installDate ($daysAgo days ago)"
    } catch { Write-Host "    InstallDate write failed: $_" -ForegroundColor Yellow }

    # DigitalProductId -- randomize bytes 52-66 (encoded key portion) if blob exists
    $dpidPath = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
    foreach ($dpidName in @('DigitalProductId', 'DigitalProductId4')) {
        try {
            $existing = (Get-ItemProperty -Path $dpidPath -Name $dpidName -ErrorAction Stop).$dpidName
            if ($existing -and $existing.Length -ge 67) {
                $rng      = [System.Security.Cryptography.RandomNumberGenerator]::Create()
                $newBytes = $existing.Clone()
                $patch    = New-Object byte[] 15
                $rng.GetBytes($patch)
                [Array]::Copy($patch, 0, $newBytes, 52, 15)
                Set-ItemProperty -Path $dpidPath -Name $dpidName -Value $newBytes -Type Binary -Force
                Write-Host "    $dpidName -> randomized"
            }
        } catch {}
    }

    # SQMClient MachineId
    $sqmGuid = New-RandomGuid
    $sqmPath = 'HKLM:\SOFTWARE\Microsoft\SQMClient'
    if (-not (Test-Path $sqmPath)) { New-Item -Path $sqmPath -Force | Out-Null }
    try {
        Set-ItemProperty -Path $sqmPath -Name 'MachineId' -Value $sqmGuid -Type String -Force -ErrorAction Stop
        Write-Host "    SQMClient MachineId -> $sqmGuid"
    } catch { Write-Host "    SQMClient write failed: $_" -ForegroundColor Yellow }

    # MountedDevices -- wipe all, Windows rebuilds on reboot
    $mdPath = 'HKLM:\SYSTEM\MountedDevices'
    if (Test-Path $mdPath) {
        $vals = Get-Item -Path $mdPath | Select-Object -ExpandProperty Property
        foreach ($v in $vals) {
            Remove-ItemProperty -Path $mdPath -Name $v -Force -ErrorAction SilentlyContinue
        }
        Write-Host "    MountedDevices    -> wiped ($($vals.Count) entries)"
    }

    # DeviceGuard -- spoof as disabled
    $dgPath   = 'HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard'
    $hvciPath = "$dgPath\Scenarios\HypervisorEnforcedCodeIntegrity"
    if (Test-Path $dgPath)   { Set-ItemProperty -Path $dgPath   -Name 'EnableVirtualizationBasedSecurity' -Value 0 -Type DWord -Force -ErrorAction SilentlyContinue }
    if (Test-Path $hvciPath) { Set-ItemProperty -Path $hvciPath -Name 'Enabled' -Value 0 -Type DWord -Force -ErrorAction SilentlyContinue ; Write-Host '    DeviceGuard/HVCI  -> spoofed disabled' }

    Write-Host '[+] Registry identity randomized.' -ForegroundColor Green
}

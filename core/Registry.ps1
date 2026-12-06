#Requires -RunAsAdministrator

function New-RandomGuid {
    return [System.Guid]::NewGuid().ToString('B').ToUpper()
}

function New-RandomProductId {
    # Format: XXXXX-XXX-XXXXXXX-XXXXX
    $r = { (Get-Random -Minimum 10000 -Maximum 99999) }
    $r3 = { (Get-Random -Minimum 100 -Maximum 999) }
    $r7 = { (Get-Random -Minimum 1000000 -Maximum 9999999) }
    return "{0}-{1}-{2}-{3}" -f (&$r), (&$r3), (&$r7), (&$r)
}

function Set-RegistryIdentity {
    [CmdletBinding()]
    param()

    Write-Host "[*] Randomizing registry identity..." -ForegroundColor Cyan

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
        Set-ItemProperty -Path $hpPath -Name 'HwProfileGuid' -Value $hpGuid -Type String -Force
        Write-Host "    HwProfileGuid     -> $hpGuid"
    }

    # ProductId — $pid is a PS automatic variable (process ID); use $prodId
    $prodId = New-RandomProductId
    try {
        Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -Name 'ProductId' -Value $prodId -Type String -Force -ErrorAction Stop
        Write-Host "    ProductId         -> $prodId"
    } catch { Write-Host "    ProductId write failed: $_" -ForegroundColor Yellow }

    # InstallDate — random Unix timestamp 90-730 days ago
    $daysAgo = Get-Random -Minimum 90 -Maximum 730
    $installDate = [int][double]::Parse((Get-Date).AddDays(-$daysAgo).Subtract([datetime]'1970-01-01').TotalSeconds)
    try {
        Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -Name 'InstallDate' -Value $installDate -Type DWord -Force -ErrorAction Stop
        Write-Host "    InstallDate       -> $installDate ($daysAgo days ago)"
    } catch { Write-Host "    InstallDate write failed: $_" -ForegroundColor Yellow }

    # SQMClient MachineId
    $sqmGuid = New-RandomGuid
    $sqmPath = 'HKLM:\SOFTWARE\Microsoft\SQMClient'
    if (-not (Test-Path $sqmPath)) { New-Item -Path $sqmPath -Force | Out-Null }
    Set-ItemProperty -Path $sqmPath -Name 'MachineId' -Value $sqmGuid -Type String -Force
    Write-Host "    SQMClient MachineId -> $sqmGuid"

    # MountedDevices — wipe all entries, Windows rebuilds from current mounts on reboot
    $mdPath = 'HKLM:\SYSTEM\MountedDevices'
    if (Test-Path $mdPath) {
        $vals = Get-Item -Path $mdPath | Select-Object -ExpandProperty Property
        foreach ($v in $vals) {
            Remove-ItemProperty -Path $mdPath -Name $v -Force -ErrorAction SilentlyContinue
        }
        Write-Host "    MountedDevices    -> wiped ($($vals.Count) entries)"
    }

    Write-Host "[+] Registry identity randomized." -ForegroundColor Green
}

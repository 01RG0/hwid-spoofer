#Requires -RunAsAdministrator
# New-RandomMac is provided by Network.ps1 (dot-sourced before this file in Spoofer.psm1)

function Set-RouterMacSpoof {
    [CmdletBinding()]
    param()

    Write-Host "[*] Spoofing router/gateway ARP entries..." -ForegroundColor Cyan

    # IPv4 gateway
    $gw4 = (Get-NetRoute -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue |
        Sort-Object RouteMetric | Select-Object -First 1).NextHop

    $adapters = Get-NetAdapter -Physical | Where-Object Status -eq 'Up'

    if ($gw4) {
        foreach ($nic in $adapters) {
            $fakeMac = (New-RandomMac) -replace '(.{2})(?!$)', '$1-'
            & arp -d $gw4 2>$null
            & netsh interface ipv4 add neighbors "$($nic.Name)" $gw4 $fakeMac store=active    2>$null | Out-Null
            & netsh interface ipv4 add neighbors "$($nic.Name)" $gw4 $fakeMac store=persistent 2>$null | Out-Null
            Write-Host "    [$($nic.Name)] IPv4 GW $gw4 -> $fakeMac"
        }
    } else {
        Write-Host "    No IPv4 default gateway found, skipping" -ForegroundColor Yellow
    }

    # IPv6 gateway
    $gw6 = (Get-NetRoute -DestinationPrefix '::/0' -ErrorAction SilentlyContinue |
        Sort-Object RouteMetric | Select-Object -First 1).NextHop

    if ($gw6) {
        foreach ($nic in $adapters) {
            $fakeMac = (New-RandomMac) -replace '(.{2})(?!$)', '$1-'
            & netsh interface ipv6 add neighbors "$($nic.Name)" $gw6 $fakeMac 2>$null | Out-Null
            Write-Host "    [$($nic.Name)] IPv6 GW $gw6 -> $fakeMac"
        }
    }

    Write-Host "[+] Router MAC entries poisoned." -ForegroundColor Green
}

function Set-UPnPIdentity {
    [CmdletBinding()]
    param()

    Write-Host "[*] Randomising UPnP/SSDP device identity..." -ForegroundColor Cyan

    $newUuid = [guid]::NewGuid().ToString()

    $targets = @(
        'HKLM:\SOFTWARE\Microsoft\UPnP Device Host',
        'HKLM:\SYSTEM\CurrentControlSet\Services\upnphost\Parameters',
        'HKLM:\SYSTEM\CurrentControlSet\Services\SSDPSRV\Parameters'
    )

    foreach ($path in $targets) {
        if (Test-Path $path) {
            # Try both common value names; ignore missing-value errors
            foreach ($name in @('UUID', 'DeviceUUID')) {
                $existing = Get-ItemProperty -Path $path -Name $name -ErrorAction SilentlyContinue
                if ($existing) {
                    Set-ItemProperty -Path $path -Name $name -Value $newUuid -Force
                    Write-Host "    $path\$name -> $newUuid"
                }
            }
        }
    }

    Restart-Service -Name 'upnphost' -Force -ErrorAction SilentlyContinue
    Write-Host "    upnphost service restarted"

    Write-Host "[+] UPnP identity randomised." -ForegroundColor Green
}

function Set-NetworkNeighborSpoof {
    [CmdletBinding()]
    param()

    Set-RouterMacSpoof
    Set-UPnPIdentity
    Clear-NetworkNeighborCache   # defined in Network.ps1
}

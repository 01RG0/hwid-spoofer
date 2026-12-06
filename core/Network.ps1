#Requires -RunAsAdministrator

function New-RandomMac {
    $bytes = [byte[]](1..6 | ForEach-Object { Get-Random -Maximum 256 })
    # Set locally-administered bit (bit 1 of first byte), clear multicast bit (bit 0)
    $bytes[0] = ($bytes[0] -band 0xFE) -bor 0x02
    return ($bytes | ForEach-Object { $_.ToString('X2') }) -join ''
}

function Set-MacAddresses {
    [CmdletBinding()]
    param()

    Write-Host "[*] Spoofing MAC addresses..." -ForegroundColor Cyan

    $nicClassKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4D36E972-E325-11CE-BFC1-08002BE10318}'
    $adapters = Get-NetAdapter -Physical | Where-Object { $_.Status -ne 'Not Present' }

    foreach ($adapter in $adapters) {
        # Find the registry subkey for this adapter by matching NetCfgInstanceId
        $subkeys = Get-ChildItem -Path $nicClassKey -ErrorAction SilentlyContinue |
            Where-Object {
                (Get-ItemProperty -Path $_.PSPath -Name 'NetCfgInstanceId' -ErrorAction SilentlyContinue).NetCfgInstanceId -eq $adapter.InterfaceGuid
            }

        if (-not $subkeys) {
            Write-Host "    [$($adapter.Name)] no registry key found, skipping" -ForegroundColor Yellow
            continue
        }

        $newMac = New-RandomMac
        foreach ($key in $subkeys) {
            Set-ItemProperty -Path $key.PSPath -Name 'NetworkAddress' -Value $newMac -Type String -Force
        }

        # Disable then re-enable to apply without reboot
        try {
            Disable-NetAdapter -Name $adapter.Name -Confirm:$false -ErrorAction Stop
            Start-Sleep -Milliseconds 500
            Enable-NetAdapter -Name $adapter.Name -Confirm:$false -ErrorAction Stop
            Write-Host "    [$($adapter.Name)] MAC -> $($newMac -replace '(.{2})(?!$)','$1:')"
        } catch {
            Write-Host "    [$($adapter.Name)] MAC written but adapter reset failed: $_" -ForegroundColor Yellow
        }
    }

    Write-Host "[+] MAC addresses spoofed." -ForegroundColor Green
}

function Set-IPv6Temporary {
    [CmdletBinding()]
    param()

    Write-Host "[*] Rotating IPv6 temporary addresses..." -ForegroundColor Cyan

    Set-NetIPv6Protocol -UseTemporaryAddresses Enabled -ErrorAction SilentlyContinue

    $tmpAddrs = Get-NetIPAddress -AddressFamily IPv6 -ErrorAction SilentlyContinue |
        Where-Object { $_.PrefixOrigin -eq 'RouterAdvertisement' -or $_.SuffixOrigin -eq 'Random' }

    foreach ($addr in $tmpAddrs) {
        Remove-NetIPAddress -InterfaceIndex $addr.InterfaceIndex -IPAddress $addr.IPAddress -Confirm:$false -ErrorAction SilentlyContinue
        Write-Host "    Removed $($addr.IPAddress) on ifIndex $($addr.InterfaceIndex)"
    }

    Write-Host "[+] IPv6 temporary addresses rotated." -ForegroundColor Green
}

function Clear-ArpCache {
    [CmdletBinding()]
    param()

    Write-Host "[*] Flushing ARP cache..." -ForegroundColor Cyan

    & arp -d * 2>$null
    Write-Host "    ARP table cleared"

    # Add randomized static entry for default gateway to prevent re-learning real gateway MAC
    try {
        $gw = (Get-NetRoute -DestinationPrefix '0.0.0.0/0' -ErrorAction Stop | Sort-Object RouteMetric | Select-Object -First 1).NextHop
        if ($gw) {
            $fakeGwMac = New-RandomMac
            $fakeFormatted = $fakeGwMac -replace '(.{2})(?!$)', '$1-'
            $iface = (Get-NetAdapter -Physical | Where-Object Status -eq 'Up' | Select-Object -First 1).Name
            if ($iface) {
                & netsh interface ipv4 add neighbors $iface $gw $fakeFormatted 2>$null | Out-Null
                Write-Host "    Gateway $gw -> fake MAC $fakeFormatted"
            }
        }
    } catch {
        Write-Host "    Could not add gateway entry: $_" -ForegroundColor Yellow
    }

    Write-Host "[+] ARP cache flushed." -ForegroundColor Green
}

function Clear-NetworkNeighborCache {
    [CmdletBinding()]
    param()

    Write-Host "[*] Clearing network neighbor caches..." -ForegroundColor Cyan

    & netsh interface ip delete arpcache         2>$null | Out-Null
    & netsh interface ipv6 delete neighbors      2>$null | Out-Null
    Clear-DnsClientCache                         -ErrorAction SilentlyContinue
    try { & nbtstat -R 2>$null | Out-Null } catch {}  # NetBT may not be loaded

    Write-Host "[+] Neighbor caches cleared." -ForegroundColor Green
}

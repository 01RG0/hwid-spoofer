#Requires -RunAsAdministrator

function Clear-ExecutionHistory {
    [CmdletBinding()]
    param()

    Write-Host "[*] Clearing execution history (Amcache + Shimcache)..." -ForegroundColor Cyan

    $amcachePath = "$env:WINDIR\AppCompat\Programs\Amcache.hve"
    $mountPoint  = 'HKLM\TempAmcache'

    # Unload any stale mount
    & reg unload $mountPoint 2>$null | Out-Null

    if (Test-Path $amcachePath) {
        # Stop the Application Experience service so it releases the hive
        Stop-Service -Name 'AeLookupSvc' -Force -ErrorAction SilentlyContinue
        Stop-Service -Name 'PcaSvc'      -Force -ErrorAction SilentlyContinue

        $loaded = $false
        for ($i = 0; $i -lt 3; $i++) {
            $rc = & reg load $mountPoint $amcachePath 2>$null
            if ($LASTEXITCODE -eq 0) { $loaded = $true; break }
            Start-Sleep -Milliseconds 500
        }

        if ($loaded) {
            $psMountPoint = $mountPoint -replace '\\', ':\'
            $psMountPoint = 'HKLM:\TempAmcache'

            # Purge inventory keys
            @(
                'Root\InventoryApplicationFile',
                'Root\File',
                'Root\InventoryApplication',
                'Root\InventoryDriverBinary'
            ) | ForEach-Object {
                $full = Join-Path $psMountPoint $_
                if (Test-Path $full) {
                    Get-ChildItem -Path $full -ErrorAction SilentlyContinue |
                        Remove-Item -Recurse -Force -ErrorAction SilentlyContinue
                    Write-Host "    Purged: $_"
                }
            }

            & reg unload $mountPoint 2>$null | Out-Null
            Write-Host "    Amcache.hve unloaded"
        } else {
            Write-Host "    Could not load Amcache.hve (locked). Skipping." -ForegroundColor Yellow
        }

        # Restart services
        Start-Service -Name 'PcaSvc'      -ErrorAction SilentlyContinue
        Start-Service -Name 'AeLookupSvc' -ErrorAction SilentlyContinue
    } else {
        Write-Host "    Amcache.hve not found, skipping"
    }

    # AppCompatCache / Shimcache — delete the value; Windows recreates it empty on boot
    $shimPath = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\AppCompatCache'
    if (Test-Path $shimPath) {
        Remove-ItemProperty -Path $shimPath -Name 'AppCompatCache' -Force -ErrorAction SilentlyContinue
        Write-Host "    AppCompatCache (Shimcache) value deleted"
    }

    Write-Host "[+] Execution history cleared." -ForegroundColor Green
}

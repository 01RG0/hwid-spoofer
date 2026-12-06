#Requires -RunAsAdministrator
#Requires -Version 5.1

function Clear-ExecutionHistory {
    [CmdletBinding()]
    param()

    Write-Host '[*] Clearing execution history (Amcache + Shimcache)...' -ForegroundColor Cyan

    $amcachePath = "$env:WINDIR\AppCompat\Programs\Amcache.hve"
    $mountPoint  = 'HKLM\TempAmcache'

    & reg unload $mountPoint 2>$null | Out-Null

    if (Test-Path $amcachePath) {
        Stop-Service -Name 'AeLookupSvc' -Force -ErrorAction SilentlyContinue
        Stop-Service -Name 'PcaSvc'      -Force -ErrorAction SilentlyContinue

        $loaded = $false
        for ($i = 0; $i -lt 3; $i++) {
            & reg load $mountPoint $amcachePath 2>$null | Out-Null
            if ($LASTEXITCODE -eq 0) { $loaded = $true; break }
            Start-Sleep -Milliseconds 500
        }

        if ($loaded) {
            $psMountPoint = 'HKLM:\TempAmcache'
            foreach ($sub in @('Root\InventoryApplicationFile','Root\File','Root\InventoryApplication','Root\InventoryDriverBinary')) {
                $full = Join-Path $psMountPoint $sub
                if (Test-Path $full) {
                    Get-ChildItem -Path $full -ErrorAction SilentlyContinue |
                        Remove-Item -Recurse -Force -ErrorAction SilentlyContinue
                    Write-Host "    Purged: $sub"
                }
            }
            & reg unload $mountPoint 2>$null | Out-Null
            Write-Host '    Amcache.hve purged'
        } else {
            Write-Host '    Amcache.hve locked -- skipping' -ForegroundColor Yellow
        }

        Start-Service -Name 'PcaSvc'      -ErrorAction SilentlyContinue
        Start-Service -Name 'AeLookupSvc' -ErrorAction SilentlyContinue
    }

    # Shimcache / AppCompatCache
    $shimPath = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\AppCompatCache'
    if (Test-Path $shimPath) {
        Remove-ItemProperty -Path $shimPath -Name 'AppCompatCache' -Force -ErrorAction SilentlyContinue
        Write-Host '    AppCompatCache (Shimcache) deleted'
    }

    Write-Host '[+] Execution history cleared.' -ForegroundColor Green
}

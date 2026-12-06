#Requires -Version 5.1
#Requires -RunAsAdministrator

function Get-ShadowCopyInfo {
    [CmdletBinding()] param()
    Get-WmiObject -Class Win32_ShadowCopy -ErrorAction SilentlyContinue |
    Select-Object Id, CreationDate, VolumeName, DeviceObject
}

function Remove-AllShadowCopies {
    [CmdletBinding()] param()

    $copies = @(Get-WmiObject -Class Win32_ShadowCopy -ErrorAction SilentlyContinue)

    if (-not $copies) {
        Write-Host "[ShadowCopies] No shadow copies found." -ForegroundColor Gray
    } else {
        # vssadmin is fastest and handles all volumes at once
        & vssadmin delete shadows /all /quiet 2>$null

        # WMI fallback for any that survive
        $copies | ForEach-Object {
            try { $_.Delete() } catch { Write-Warning "[ShadowCopies] WMI delete failed for $($_.Id): $_" }
        }

        # Verify
        $remaining = @(Get-WmiObject -Class Win32_ShadowCopy -ErrorAction SilentlyContinue)
        if ($remaining) {
            # Last resort: diskshadow script
            $ds = "$env:TEMP\ds_delete.txt"
            "DELETE SHADOWS ALL" | Set-Content $ds -Encoding ASCII
            & diskshadow /s $ds 2>$null
            Remove-Item $ds -Force -ErrorAction SilentlyContinue
        }

        $deleted = $copies.Count - (@(Get-WmiObject -Class Win32_ShadowCopy -ErrorAction SilentlyContinue)).Count
        Write-Host "[ShadowCopies] Deleted $deleted shadow copy/copies." -ForegroundColor Green
    }

    # Disable VSS so it won't snapshot during the spoof session
    Set-Service  -Name VSS   -StartupType Disabled -ErrorAction SilentlyContinue
    Stop-Service -Name VSS   -Force                -ErrorAction SilentlyContinue
    Set-Service  -Name swprv -StartupType Disabled -ErrorAction SilentlyContinue
    Stop-Service -Name swprv -Force                -ErrorAction SilentlyContinue
    Write-Host "[ShadowCopies] VSS and swprv disabled." -ForegroundColor Cyan
}

function Enable-ShadowCopies {
    [CmdletBinding()] param()
    Set-Service -Name VSS   -StartupType Manual -ErrorAction SilentlyContinue
    Set-Service -Name swprv -StartupType Manual -ErrorAction SilentlyContinue
    Write-Host "[ShadowCopies] VSS and swprv restored to Manual." -ForegroundColor Cyan
}

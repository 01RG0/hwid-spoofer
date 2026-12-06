#Requires -RunAsAdministrator

function Clear-DeviceEnum {
    [CmdletBinding()]
    param()

    Write-Host "[*] Purging disconnected device entries from Enum..." -ForegroundColor Cyan

    $enumRoot = 'HKLM:\SYSTEM\CurrentControlSet\Enum'
    $removed  = 0
    $skipped  = 0

    # Walk bus classes (USB, PCI, HID, etc.)
    Get-ChildItem -Path $enumRoot -ErrorAction SilentlyContinue | ForEach-Object {
        $busKey = $_
        Get-ChildItem -Path $busKey.PSPath -ErrorAction SilentlyContinue | ForEach-Object {
            $deviceKey = $_
            Get-ChildItem -Path $deviceKey.PSPath -ErrorAction SilentlyContinue | ForEach-Object {
                $instanceKey = $_
                try {
                    $props = Get-ItemProperty -Path $instanceKey.PSPath -ErrorAction Stop

                    # ConfigFlags bit 3 (0x08) = CONFIGFLAG_REMOVED (device not present)
                    $configFlags = [int]($props.ConfigFlags)
                    $noService   = -not $props.PSObject.Properties['Service'] -or [string]::IsNullOrEmpty($props.Service)

                    if (($configFlags -band 0x08) -or $noService) {
                        Remove-Item -Path $instanceKey.PSPath -Recurse -Force -ErrorAction SilentlyContinue
                        $removed++
                    } else {
                        $skipped++
                    }
                } catch {
                    $skipped++
                }
            }
        }
    }

    Write-Host "    Removed: $removed device entries, kept: $skipped active"
    Write-Host "[+] Device enum pruned." -ForegroundColor Green
}

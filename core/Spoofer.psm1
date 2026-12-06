#Requires -RunAsAdministrator
#Requires -Version 5.1

# Verify elevation
$identity  = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "Spoofer.psm1 must be imported from an elevated (Administrator) PowerShell session."
}

# Dot-source all modules
. "$PSScriptRoot\Registry.ps1"
. "$PSScriptRoot\Network.ps1"
. "$PSScriptRoot\Filesystem.ps1"
. "$PSScriptRoot\EventLogs.ps1"
. "$PSScriptRoot\Amcache.ps1"
. "$PSScriptRoot\Enum.ps1"
. "$PSScriptRoot\Accounts.ps1"
. "$PSScriptRoot\Backup.ps1"
. "$PSScriptRoot\Session.ps1"
. "$PSScriptRoot\HwidScan.ps1"
. "$PSScriptRoot\ShadowCopies.ps1"
. "$PSScriptRoot\UPnP.ps1"
. "$PSScriptRoot\ComputerName.ps1"
. "$PSScriptRoot\SpooferTUI.ps1"

function Invoke-FullSpoof {
    [CmdletBinding()]
    param()

    Write-Host ""
    Write-Host "====================================================" -ForegroundColor Magenta
    Write-Host "  HWID Spoofer  -- Full Spoof Sequence" -ForegroundColor Magenta
    Write-Host "====================================================" -ForegroundColor Magenta
    Write-Host ""

    $steps = @(
        @{ Name = 'HWID File Scan';       Fn = { Clear-HwidFiles       } },  # must run BEFORE registry changes
        @{ Name = 'Registry Identity';    Fn = { Set-RegistryIdentity  } },
        @{ Name = 'MAC Addresses';        Fn = { Set-MacAddresses      } },
        @{ Name = 'IPv6 Temporary Addrs'; Fn = { Set-IPv6Temporary     } },
        @{ Name = 'ARP Cache';            Fn = { Clear-ArpCache        } },
        @{ Name = 'Filesystem Traces';    Fn = { Clear-Traces          } },
        @{ Name = 'Event Logs';           Fn = { Clear-EventLogs       } },
        @{ Name = 'Execution History';    Fn = { Clear-ExecutionHistory} },
        @{ Name = 'Device Enum';          Fn = { Clear-DeviceEnum      } },
        @{ Name = 'Account Tokens';       Fn = { Clear-AccountTokens   } },
        @{ Name = 'Shadow Copies';        Fn = { Remove-AllShadowCopies} },
        @{ Name = 'Router MAC + UPnP Identity'; Fn = { Set-NetworkNeighborSpoof } },
        @{ Name = 'Computer Name + SID';       Fn = { Set-ComputerIdentity; Set-MachineSid } }
    )

    $ok   = 0
    $fail = 0

    foreach ($step in $steps) {
        Write-Host ""
        try {
            & $step.Fn
            $ok++
        } catch {
            Write-Host "[!] $($step.Name) failed: $_" -ForegroundColor Red
            $fail++
        }
    }

    Write-Host ""
    Write-Host "====================================================" -ForegroundColor Magenta
    Write-Host "  Done. $ok/$($steps.Count) steps succeeded." -ForegroundColor $(if ($fail -eq 0) { 'Green' } else { 'Yellow' })
    Write-Host "  Reboot recommended to apply MountedDevices + MAC changes." -ForegroundColor Gray
    Write-Host "====================================================" -ForegroundColor Magenta
    Write-Host ""
}

Export-ModuleMember -Function @(
    'Invoke-FullSpoof',
    'Set-RegistryIdentity',
    'Set-MacAddresses',
    'Set-IPv6Temporary',
    'Clear-ArpCache',
    'Clear-Traces',
    'Clear-EventLogs',
    'Clear-ExecutionHistory',
    'Clear-DeviceEnum',
    'Clear-AccountTokens',
    'Export-IdentitySnapshot',
    'Import-IdentitySnapshot',
    'Start-SpoofSession',
    'Stop-SpoofSession',
    'Get-SpoofSessionStatus',
    'Set-RouterMacSpoof',
    'Set-UPnPIdentity',
    'Set-NetworkNeighborSpoof',
    'Clear-NetworkNeighborCache',
    'Find-HwidFiles',
    'Clear-HwidFiles',
    'Get-ShadowCopyInfo',
    'Remove-AllShadowCopies',
    'Enable-ShadowCopies',
    'Set-ComputerIdentity',
    'Set-MachineSid',
    'Start-SpooferTUI'
)

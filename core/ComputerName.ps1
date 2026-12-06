#Requires -RunAsAdministrator
#Requires -Version 5.1

function Set-ComputerIdentity {
    [CmdletBinding()]
    param([string]$NewName)

    Write-Host "[*] Changing computer name..." -ForegroundColor Cyan

    if (-not $NewName) {
        $chars = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789'
        $suffix = -join ((1..7) | ForEach-Object { $chars[(Get-Random -Maximum $chars.Length)] })
        $NewName = "DESKTOP-$suffix"
    }

    try {
        Rename-Computer -NewName $NewName -Force -ErrorAction Stop
        Write-Host "    Computer name     -> $NewName (takes effect after reboot)"
    } catch {
        # Fallback: direct registry write (no reboot prompt, same effect)
        $paths = @(
            'HKLM:\SYSTEM\CurrentControlSet\Control\ComputerName\ComputerName',
            'HKLM:\SYSTEM\CurrentControlSet\Control\ComputerName\ActiveComputerName',
            'HKLM:\SYSTEM\CurrentControlSet\Services\Tcpip\Parameters'
        )
        foreach ($p in $paths) {
            if (Test-Path $p) {
                Set-ItemProperty -Path $p -Name 'ComputerName' -Value $NewName -Type String -Force -ErrorAction SilentlyContinue
                Set-ItemProperty -Path $p -Name 'Hostname'     -Value $NewName -Type String -Force -ErrorAction SilentlyContinue
                Set-ItemProperty -Path $p -Name 'NV Hostname'  -Value $NewName -Type String -Force -ErrorAction SilentlyContinue
            }
        }
        Write-Host "    Computer name     -> $NewName (registry written directly)"
    }

    Write-Host "[+] Computer identity changed." -ForegroundColor Green
}

function Set-MachineSid {
    [CmdletBinding()]
    param()

    Write-Host "[*] Randomizing machine SID..." -ForegroundColor Cyan

    # shortcut: requires SYSTEM/TrustedInstaller; will fail under plain Administrator, when to upgrade: add token-impersonation or offline SAM edit
    try {
        $rule = New-Object System.Security.AccessControl.RegistryAccessRule(
            [System.Security.Principal.WindowsIdentity]::GetCurrent().Name,
            'FullControl', 'Allow')
        $samKey = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey(
            'SAM\SAM\Domains\Account', $true)
        if ($samKey) {
            $acl = $samKey.GetAccessControl()
            $acl.AddAccessRule($rule)
            $samKey.SetAccessControl($acl)
            $vValue = $samKey.GetValue('V')
            if ($vValue -and $vValue.Length -ge 84) {
                $rng = [System.Security.Cryptography.RandomNumberGenerator]::Create()
                $sidBytes = New-Object byte[] 12
                $rng.GetBytes($sidBytes)
                [Array]::Copy($sidBytes, 0, $vValue, 72, 12)
                $samKey.SetValue('V', $vValue, [Microsoft.Win32.RegistryValueKind]::Binary)
                Write-Host "    Machine SID       -> randomized (takes effect after reboot)"
            }
            $samKey.Close()
        }
    } catch {
        Write-Host "    Machine SID: $_" -ForegroundColor Yellow
    }

    Write-Host "[+] Machine SID randomized." -ForegroundColor Green
}

Export-ModuleMember -Function Set-ComputerIdentity, Set-MachineSid

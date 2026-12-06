#Requires -RunAsAdministrator

function Clear-AccountTokens {
    [CmdletBinding()]
    param()

    Write-Host "[*] Flushing account tokens and credentials..." -ForegroundColor Cyan

    # Credential Manager — patterns to remove
    $credTargets = @(
        'MicrosoftOffice*',
        'Xbox*',
        'MSA*',
        'WindowsLive*',
        'virtualapp/didlogical',
        'MicrosoftAccount*'
    )

    # List all credentials via cmdkey, parse targets
    $cmdkeyOutput = & cmdkey /list 2>$null
    $targets = $cmdkeyOutput | Where-Object { $_ -match '^\s+Target:' } |
        ForEach-Object { ($_ -split 'Target:\s*')[1].Trim() }

    $deleted = 0
    foreach ($target in $targets) {
        $matched = $credTargets | Where-Object { $target -like $_ }
        if ($matched) {
            & cmdkey /delete:$target 2>$null | Out-Null
            Write-Host "    Deleted credential: $target"
            $deleted++
        }
    }
    Write-Host "    Credential Manager: $deleted entries deleted"

    # TokenBroker / Xbox / GamingApp folders
    $tokenPaths = @(
        "$env:LOCALAPPDATA\Packages\Microsoft.GamingApp_*\AC\TokenBroker\Accounts\*",
        "$env:LOCALAPPDATA\Packages\Microsoft.XboxApp_*\AC\TokenBroker\Accounts\*",
        "$env:LOCALAPPDATA\Packages\Microsoft.GamingServices_*\AC\TokenBroker\Accounts\*",
        "$env:LOCALAPPDATA\Packages\Microsoft.Xbox.TCUI_*\AC\TokenBroker\Accounts\*"
    )

    foreach ($pattern in $tokenPaths) {
        $items = Get-Item -Path $pattern -ErrorAction SilentlyContinue
        foreach ($item in $items) {
            Remove-Item -Path $item.FullName -Recurse -Force -ErrorAction SilentlyContinue
            Write-Host "    Flushed: $($item.FullName)"
        }
    }

    # Windows Credentials store files
    @(
        "$env:APPDATA\Microsoft\Credentials\*",
        "$env:LOCALAPPDATA\Microsoft\Credentials\*"
    ) | ForEach-Object {
        Remove-Item -Path $_ -Force -ErrorAction SilentlyContinue
    }
    Write-Host "    Microsoft\Credentials folders cleared"

    Write-Host "[+] Account tokens flushed." -ForegroundColor Green
}

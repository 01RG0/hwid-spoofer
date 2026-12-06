#Requires -RunAsAdministrator
#Requires -Version 5.1

function Clear-AccountTokens {
    [CmdletBinding()]
    param()

    Write-Host '[*] Flushing account tokens and credentials...' -ForegroundColor Cyan

    # Credential Manager via cmdkey
    $targets = @('MicrosoftOffice*','Xbox*','MSA*','WindowsLive*','virtualapp/didlogical','MicrosoftAccount*')
    $cmdkeyOutput = & cmdkey /list 2>$null
    $found = $cmdkeyOutput | Where-Object { $_ -match '^\s+Target:' } |
        ForEach-Object { ($_ -split 'Target:\s*')[1].Trim() }

    $deleted = 0
    foreach ($t in $found) {
        $matched = $targets | Where-Object { $t -like $_ }
        if ($matched) { & cmdkey /delete:$t 2>$null | Out-Null; $deleted++ }
    }
    Write-Host "    Credential Manager: $deleted entries deleted"

    # TokenBroker / Xbox folders
    $patterns = @(
        "$env:LOCALAPPDATA\Packages\Microsoft.GamingApp_*\AC\TokenBroker\Accounts\*",
        "$env:LOCALAPPDATA\Packages\Microsoft.XboxApp_*\AC\TokenBroker\Accounts\*",
        "$env:LOCALAPPDATA\Packages\Microsoft.GamingServices_*\AC\TokenBroker\Accounts\*",
        "$env:LOCALAPPDATA\Packages\Microsoft.Xbox.TCUI_*\AC\TokenBroker\Accounts\*"
    )
    foreach ($p in $patterns) {
        $items = Get-Item -Path $p -ErrorAction SilentlyContinue
        foreach ($item in $items) {
            Remove-Item -Path $item.FullName -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
    Write-Host '    TokenBroker folders flushed'

    # Credential store files
    @("$env:APPDATA\Microsoft\Credentials\*","$env:LOCALAPPDATA\Microsoft\Credentials\*") | ForEach-Object {
        Remove-Item -Path $_ -Force -ErrorAction SilentlyContinue
    }
    Write-Host '    Microsoft\Credentials cleared'

    Write-Host '[+] Account tokens flushed.' -ForegroundColor Green
}

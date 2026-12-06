#Requires -RunAsAdministrator

$script:SessionDir  = "$env:ProgramData\HwidSpoofer"
$script:SessionFile = "$script:SessionDir\session.json"

function Start-SpoofSession {
    [CmdletBinding()]
    param()

    if (Test-Path $script:SessionFile) {
        $state = Get-Content -Path $script:SessionFile -Raw | ConvertFrom-Json
        if ($state.active) {
            Write-Host "[!] Session already active (started $($state.startTime))." -ForegroundColor Yellow
            return
        }
    }

    if (-not (Test-Path $script:SessionDir)) {
        New-Item -ItemType Directory -Path $script:SessionDir -Force | Out-Null
    }

    $ts = Get-Date -Format 'yyyyMMdd-HHmmss'
    $backupPath = "$script:SessionDir\backup-$ts.json"

    Write-Host "[*] Saving identity snapshot..." -ForegroundColor Cyan
    Export-IdentitySnapshot -Path $backupPath | Out-Null

    Write-Host "[*] Applying spoof..." -ForegroundColor Cyan
    Invoke-FullSpoof

    @{
        active     = $true
        startTime  = (Get-Date -Format 'o')
        backupPath = $backupPath
    } | ConvertTo-Json | Set-Content -Path $script:SessionFile -Encoding UTF8

    Write-Host "[+] Session started. Backup: $backupPath" -ForegroundColor Green
}

function Stop-SpoofSession {
    [CmdletBinding()]
    param()

    if (-not (Test-Path $script:SessionFile)) {
        Write-Host "[!] No active session found." -ForegroundColor Yellow
        return
    }

    $state = Get-Content -Path $script:SessionFile -Raw | ConvertFrom-Json
    if (-not $state.active) {
        Write-Host "[!] Session is not active." -ForegroundColor Yellow
        return
    }

    Write-Host "[*] Restoring original identity..." -ForegroundColor Cyan
    Import-IdentitySnapshot -Path $state.backupPath

    @{
        active     = $false
        startTime  = $state.startTime
        stopTime   = (Get-Date -Format 'o')
        backupPath = $state.backupPath
    } | ConvertTo-Json | Set-Content -Path $script:SessionFile -Encoding UTF8

    Write-Host "[+] Session stopped. Identity restored." -ForegroundColor Green
}

function Get-SpoofSessionStatus {
    [CmdletBinding()]
    param()

    if (-not (Test-Path $script:SessionFile)) {
        Write-Host "Session: INACTIVE (no state file)" -ForegroundColor Red
        return
    }

    $state = Get-Content -Path $script:SessionFile -Raw | ConvertFrom-Json

    if ($state.active) {
        $elapsed = (Get-Date) - [datetime]$state.startTime
        Write-Host "Session: ACTIVE" -ForegroundColor Green
        Write-Host "  Started : $($state.startTime)"
        Write-Host "  Elapsed : $([int]$elapsed.TotalMinutes) min"
        Write-Host "  Backup  : $($state.backupPath)"
    } else {
        Write-Host "Session: INACTIVE" -ForegroundColor Yellow
        Write-Host "  Last started : $($state.startTime)"
        if ($state.stopTime) { Write-Host "  Stopped      : $($state.stopTime)" }
        Write-Host "  Backup       : $($state.backupPath)"
    }
}

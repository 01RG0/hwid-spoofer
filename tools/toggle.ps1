#Requires -Version 5.1
<#
.SYNOPSIS
    HWID Spoofer session toggle - VPN-style on/off.
.DESCRIPTION
    toggle.ps1 on      - backup + full spoof (session starts)
    toggle.ps1 off     - restore real identity (session ends)
    toggle.ps1 status  - show current state
    toggle.ps1         - interactive prompt
#>
param([string]$Action = '')

Set-StrictMode -Off
$ErrorActionPreference = 'Stop'

# elevation check
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    $ps2 = if ($PSVersionTable.PSVersion.Major -ge 6) { 'pwsh' } else { 'powershell' }
    Start-Process $ps2 -Verb RunAs -ArgumentList "-ExecutionPolicy Bypass -File `"$PSCommandPath`" $Action"
    exit
}

# module load
$root   = Split-Path $PSScriptRoot -Parent
$module = Join-Path $root 'core\Spoofer.psm1'
if (-not (Test-Path $module)) { Write-Error "Cannot find core\Spoofer.psm1 at $root"; exit 1 }
Import-Module $module -Force

function Get-SessionActive {
    try {
        $v = Get-ItemPropertyValue 'HKLM:\SOFTWARE\HwidSpoofer' -Name 'SessionActive' -ErrorAction Stop
        return [bool]$v
    } catch { return $false }
}

function Show-Status {
    param([bool]$Active)
    Write-Host ""
    if ($Active) {
        Write-Host "  +----------------------------------+" -ForegroundColor Green
        Write-Host "  |  HWID SPOOFER  |  [ON]  ACTIVE  |" -ForegroundColor Green
        Write-Host "  +----------------------------------+" -ForegroundColor Green
        Write-Host ""
        Write-Host "  Session is ON. Hardware identity is spoofed." -ForegroundColor Green
    } else {
        Write-Host "  +------------------------------------+" -ForegroundColor Gray
        Write-Host "  |  HWID SPOOFER  |  [OFF]  INACTIVE |" -ForegroundColor Gray
        Write-Host "  +------------------------------------+" -ForegroundColor Gray
        Write-Host ""
        Write-Host "  Session is OFF. Real identity active." -ForegroundColor Gray
    }
    Write-Host ""
}

switch ($Action.ToLower()) {
    'on' {
        Write-Host "[*] Starting spoof session..." -ForegroundColor Cyan
        Start-SpoofSession
    }
    'off' {
        Write-Host "[*] Stopping spoof session..." -ForegroundColor Cyan
        Stop-SpoofSession
    }
    'status' {
        $active = Get-SessionActive
        Show-Status -Active $active
        Get-SpoofSessionStatus
    }
    default {
        $active = Get-SessionActive
        Show-Status -Active $active
        if ($active) {
            $ans = Read-Host "Session is ON. Turn OFF and restore real identity? [y/N]"
            if ($ans -match '^[Yy]') {
                Write-Host "[*] Turning OFF..." -ForegroundColor Yellow
                Stop-SpoofSession
            }
        } else {
            $ans = Read-Host "Session is OFF. Turn ON (backup + spoof)? [y/N]"
            if ($ans -match '^[Yy]') {
                Write-Host "[*] Turning ON..." -ForegroundColor Cyan
                Start-SpoofSession
            }
        }
    }
}

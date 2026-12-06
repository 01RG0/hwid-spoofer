#Requires -Version 5.1
<#
.SYNOPSIS
    HWID Spoofer session toggle — VPN-style on/off.
.DESCRIPTION
    toggle.ps1 on      — backup + full spoof (session starts)
    toggle.ps1 off     — restore real identity (session ends)
    toggle.ps1 status  — show current state
    toggle.ps1         — interactive box UI, press O to toggle
#>
param([string]$Action = '')

Set-StrictMode -Off
$ErrorActionPreference = 'Stop'

# ── elevation check ──────────────────────────────────────────────────────────
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    $ps = if ($PSVersionTable.PSVersion.Major -ge 6) { 'pwsh' } else { 'powershell' }
    Start-Process $ps -Verb RunAs -ArgumentList "-ExecutionPolicy Bypass -File `"$PSCommandPath`" $Action"
    exit
}

# ── module load ──────────────────────────────────────────────────────────────
$root   = Split-Path $PSScriptRoot -Parent
$module = Join-Path $root 'core\Spoofer.psm1'
if (-not (Test-Path $module)) { Write-Error "Cannot find core\Spoofer.psm1 at $root"; exit 1 }
Import-Module $module -Force

# ── helpers ──────────────────────────────────────────────────────────────────
function Get-SessionActive {
    try {
        $v = Get-ItemPropertyValue 'HKLM:\SOFTWARE\HwidSpoofer' -Name 'SessionActive' -ErrorAction Stop
        return [bool]$v
    } catch { return $false }
}

function Show-StatusBox {
    param([bool]$Active)
    $host.UI.RawUI.WindowTitle = "HWID Spoofer"
    [Console]::OutputEncoding = [System.Text.Encoding]::UTF8
    Clear-Host
    Write-Host ""
    if ($Active) {
        Write-Host "  ╔══════════════════════════════════╗" -ForegroundColor Cyan
        Write-Host "  ║  HWID SPOOFER  │  " -ForegroundColor Cyan -NoNewline
        Write-Host "● ACTIVE   " -ForegroundColor Green -NoNewline
        Write-Host "   ║" -ForegroundColor Cyan
        Write-Host "  ╚══════════════════════════════════╝" -ForegroundColor Cyan
        Write-Host ""
        Write-Host "  Session is ON. Your hardware identity is spoofed." -ForegroundColor Green
        Write-Host ""
        Write-Host "  Press " -NoNewline; Write-Host "[O]" -ForegroundColor Yellow -NoNewline
        Write-Host " to turn OFF (restore real identity)   " -NoNewline
        Write-Host "[Q]" -ForegroundColor Gray -NoNewline
        Write-Host " to quit"
    } else {
        Write-Host "  ╔══════════════════════════════════╗" -ForegroundColor DarkGray
        Write-Host "  ║  HWID SPOOFER  │  " -ForegroundColor DarkGray -NoNewline
        Write-Host "○ INACTIVE " -ForegroundColor Gray -NoNewline
        Write-Host "   ║" -ForegroundColor DarkGray
        Write-Host "  ╚══════════════════════════════════╝" -ForegroundColor DarkGray
        Write-Host ""
        Write-Host "  Session is OFF. Real identity is active." -ForegroundColor Gray
        Write-Host ""
        Write-Host "  Press " -NoNewline; Write-Host "[O]" -ForegroundColor Yellow -NoNewline
        Write-Host " to turn ON (start spoof session)      " -NoNewline
        Write-Host "[Q]" -ForegroundColor Gray -NoNewline
        Write-Host " to quit"
    }
    Write-Host ""
}

# ── main logic ───────────────────────────────────────────────────────────────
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
        Get-SpoofSessionStatus
    }
    default {
        # Interactive box UI
        $active = Get-SessionActive
        Show-StatusBox -Active $active
        while ($true) {
            $key = $host.UI.RawUI.ReadKey('NoEcho,IncludeKeyDown')
            $ch  = [char]$key.Character
            if ($ch -in 'Qq') { break }
            if ($ch -in 'Oo') {
                Clear-Host
                if ($active) {
                    Write-Host "[*] Turning OFF — restoring real identity..." -ForegroundColor Yellow
                    Stop-SpoofSession
                    $active = $false
                } else {
                    Write-Host "[*] Turning ON — starting spoof session..." -ForegroundColor Cyan
                    Start-SpoofSession
                    $active = $true
                }
                Write-Host ""
                Write-Host "Press any key to continue..." -ForegroundColor Gray
                $host.UI.RawUI.ReadKey('NoEcho,IncludeKeyDown') | Out-Null
                Show-StatusBox -Active $active
            }
        }
        Clear-Host
    }
}

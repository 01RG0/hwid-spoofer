#Requires -Version 5.1
<#
.SYNOPSIS
    HWID Spoofer backup and restore tool.
.DESCRIPTION
    backup.ps1 save              - save current identity snapshot
    backup.ps1 restore           - restore most recent backup
    backup.ps1 restore <path>    - restore specific backup file
    backup.ps1 list              - list all saved backups
#>
param([string]$Action = 'list', [string]$Path = '')

Set-StrictMode -Off
$ErrorActionPreference = 'Stop'

# elevation check
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    $ps2 = if ($PSVersionTable.PSVersion.Major -ge 6) { 'pwsh' } else { 'powershell' }
    $a2  = if ($Path) { "$Action `"$Path`"" } else { $Action }
    Start-Process $ps2 -Verb RunAs -ArgumentList "-ExecutionPolicy Bypass -File `"$PSCommandPath`" $a2"
    exit
}

# module load
$root   = Split-Path $PSScriptRoot -Parent
$module = Join-Path $root 'core\Spoofer.psm1'
if (-not (Test-Path $module)) { Write-Error "Cannot find core\Spoofer.psm1 at $root"; exit 1 }
Import-Module $module -Force

$backupDir = "$env:ProgramData\HwidSpoofer"

function Get-Backups {
    if (-not (Test-Path $backupDir)) { return @() }
    Get-ChildItem "$backupDir\backup-*.json" -ErrorAction SilentlyContinue |
        Sort-Object CreationTime -Descending
}

function Show-BackupList {
    $files = Get-Backups
    Write-Host ""
    Write-Host "  Backups in $backupDir" -ForegroundColor Cyan
    Write-Host "  ============================================================" -ForegroundColor Cyan
    if ($files.Count -eq 0) {
        Write-Host "  No backups found. Run:  backup.bat save" -ForegroundColor Gray
    } else {
        $i = 1
        foreach ($f in $files) {
            $date = $f.CreationTime.ToString('yyyy-MM-dd HH:mm:ss')
            $size = "$([math]::Round($f.Length / 1KB, 1)) KB"
            Write-Host ("  #{0}  {1}  [{2}]  {3}" -f $i, $f.Name, $date, $size) -ForegroundColor White
            $i++
        }
    }
    Write-Host "  ============================================================" -ForegroundColor Cyan
    Write-Host ""
}

switch ($Action.ToLower()) {
    'save' {
        Write-Host "[*] Saving identity snapshot..." -ForegroundColor Cyan
        Export-IdentitySnapshot
        Write-Host ""
        Show-BackupList
    }
    'restore' {
        if ($Path -and (Test-Path $Path)) {
            Write-Host "[*] Restoring from: $Path" -ForegroundColor Cyan
            Import-IdentitySnapshot -Path $Path
        } else {
            $files = Get-Backups
            if ($files.Count -eq 0) {
                Write-Host "[!] No backups found. Run: backup.bat save" -ForegroundColor Red
                exit 1
            }
            $latest = $files[0]
            Write-Host "[*] Restoring most recent backup:" -ForegroundColor Cyan
            Write-Host "    $($latest.FullName)" -ForegroundColor Gray
            Write-Host ""
            Import-IdentitySnapshot -Path $latest.FullName
        }
    }
    'list' {
        Show-BackupList
    }
    default {
        Write-Host "Usage:" -ForegroundColor Yellow
        Write-Host "  backup.bat save              - save current identity"
        Write-Host "  backup.bat restore           - restore most recent backup"
        Write-Host "  backup.bat restore <path>    - restore specific file"
        Write-Host "  backup.bat list              - list all backups"
    }
}

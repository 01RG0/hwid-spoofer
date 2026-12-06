#Requires -RunAsAdministrator

function Remove-Items {
    param([string]$Path, [switch]$Recurse)
    try {
        if ($Recurse) {
            Remove-Item -Path $Path -Recurse -Force -ErrorAction SilentlyContinue
        } else {
            Remove-Item -Path $Path -Force -ErrorAction SilentlyContinue
        }
    } catch {}
}

function Clear-Traces {
    [CmdletBinding()]
    param()

    Write-Host "[*] Clearing filesystem traces..." -ForegroundColor Cyan

    # Prefetch
    Remove-Items "$env:WINDIR\Prefetch\*" -Recurse
    Write-Host "    Prefetch cleared"

    # Temp directories
    @(
        $env:TEMP,
        "$env:WINDIR\Temp",
        "$env:LOCALAPPDATA\Temp",
        "$env:ProgramData\Temp"
    ) | ForEach-Object {
        if (Test-Path $_) {
            Remove-Items "$_\*" -Recurse
            Write-Host "    Temp cleared: $_"
        }
    }

    # AppData cache sweep
    Get-ChildItem "$env:LOCALAPPDATA" -Directory -ErrorAction SilentlyContinue | ForEach-Object {
        $cachePath = Join-Path $_.FullName 'Cache'
        if (Test-Path $cachePath) {
            Remove-Items "$cachePath\*" -Recurse
        }
    }
    Write-Host "    AppData cache dirs swept"

    # device_*.json files
    Get-ChildItem "$env:APPDATA" -Recurse -Filter 'device_*.json' -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue
    Write-Host "    device_*.json files removed"

    # Driver store .sys temps
    Remove-Items "$env:WINDIR\System32\drivers\*.tmp"
    Write-Host "    drivers\*.tmp removed"

    # USN Journal reset on C:
    try {
        & fsutil usn deletejournal /d C: 2>$null | Out-Null
        & fsutil usn createjournal m=0x20000000 a=0x8000000 C: 2>$null | Out-Null
        Write-Host "    USN journal reset on C:"
    } catch {
        Write-Host "    USN journal reset failed: $_" -ForegroundColor Yellow
    }

    Write-Host "[+] Filesystem traces cleared." -ForegroundColor Green
}

#Requires -RunAsAdministrator

# Event IDs to scrub (kept out of logs — hardware/driver fingerprint events)
$script:ScrubEventIds = @(7045, 7000, 7009, 6005, 6006, 4688)

function Invoke-EventLogScrub {
    param([string]$LogName)

    try {
        # Export log to temp XML
        $tmpXml = [System.IO.Path]::GetTempFileName() + '.xml'
        & wevtutil qe $LogName /f:XML /e:Events 2>$null > $tmpXml

        if (-not (Test-Path $tmpXml) -or (Get-Item $tmpXml).Length -eq 0) {
            & wevtutil cl $LogName 2>$null
            return
        }

        # Parse and filter
        [xml]$doc = Get-Content $tmpXml -Raw -ErrorAction Stop
        $ns = New-Object System.Xml.XmlNamespaceManager($doc.NameTable)
        $ns.AddNamespace('e', 'http://schemas.microsoft.com/win/2004/08/events/event')

        $toRemove = @()
        foreach ($event in $doc.Events.Event) {
            $idNode = $event.System.EventID
            $eventId = if ($idNode -is [System.Xml.XmlElement]) { [int]$idNode.'#text' } else { [int]$idNode }
            if ($script:ScrubEventIds -contains $eventId) {
                $toRemove += $event
            }
        }

        foreach ($node in $toRemove) {
            $node.ParentNode.RemoveChild($node) | Out-Null
        }

        # Clear log then re-import filtered events
        & wevtutil cl $LogName 2>$null

        if ($doc.Events.Event.Count -gt 0) {
            $filteredXml = [System.IO.Path]::GetTempFileName() + '.xml'
            $doc.Save($filteredXml)
            & wevtutil im $filteredXml /sq:true 2>$null | Out-Null
            Remove-Item $filteredXml -Force -ErrorAction SilentlyContinue
        }

        Remove-Item $tmpXml -Force -ErrorAction SilentlyContinue
        Write-Host "    $LogName scrubbed ($($toRemove.Count) events removed)"
    } catch {
        # Fallback: just clear
        & wevtutil cl $LogName 2>$null
        Write-Host "    $LogName cleared (scrub failed: $_)" -ForegroundColor Yellow
    }
}

function Clear-EventLogs {
    [CmdletBinding()]
    param()

    Write-Host "[*] Clearing event logs..." -ForegroundColor Cyan

    foreach ($log in @('System', 'Security', 'Application')) {
        try {
            Invoke-EventLogScrub -LogName $log
        } catch {
            Write-Host "    $log: $_" -ForegroundColor Yellow
        }
    }

    Write-Host "[+] Event logs cleared." -ForegroundColor Green
}

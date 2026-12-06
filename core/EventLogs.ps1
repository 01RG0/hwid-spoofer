#Requires -RunAsAdministrator
#Requires -Version 5.1

$script:ScrubEventIds = @(7045, 7000, 7009, 6005, 6006, 4688)

function Clear-EventLogs {
    [CmdletBinding()]
    param()

    Write-Host '[*] Clearing event logs...' -ForegroundColor Cyan

    foreach ($log in @('System', 'Security', 'Application')) {
        try {
            # Export, filter fingerprint Event IDs, then clear
            $tmpXml = [System.IO.Path]::GetTempFileName() + '.xml'
            & wevtutil qe $log /f:XML /e:Events 2>$null > $tmpXml

            if ((Test-Path $tmpXml) -and (Get-Item $tmpXml).Length -gt 0) {
                [xml]$doc = Get-Content $tmpXml -Raw -ErrorAction Stop
                $toRemove = @()
                foreach ($event in $doc.Events.Event) {
                    $idNode  = $event.System.EventID
                    $eventId = if ($idNode -is [System.Xml.XmlElement]) { [int]$idNode.'#text' } else { [int]$idNode }
                    if ($script:ScrubEventIds -contains $eventId) { $toRemove += $event }
                }
                foreach ($node in $toRemove) { $node.ParentNode.RemoveChild($node) | Out-Null }
                & wevtutil cl $log 2>$null
                Remove-Item $tmpXml -Force -ErrorAction SilentlyContinue
                Write-Host "    ${log} cleared ($($toRemove.Count) fingerprint events removed)"
            } else {
                & wevtutil cl $log 2>$null
                Remove-Item $tmpXml -Force -ErrorAction SilentlyContinue
                Write-Host "    ${log} cleared"
            }
        } catch {
            & wevtutil cl $log 2>$null
            Write-Host "    ${log} cleared (scrub skipped: $_)" -ForegroundColor Yellow
        }
    }

    Write-Host '[+] Event logs cleared.' -ForegroundColor Green
}

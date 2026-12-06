#Requires -RunAsAdministrator
#Requires -Version 5.1

Import-Module "$PSScriptRoot\core\Spoofer.psm1" -Force
. "$PSScriptRoot\core\SpooferTUI.ps1"
Start-SpooferTUI

@{
    RootModule        = 'Spoofer.psm1'
    ModuleVersion     = '1.0.0'
    GUID              = 'a1b2c3d4-e5f6-7890-abcd-ef1234567890'
    Author            = 'hwid-spoofer'
    Description       = 'Full hardware identity refresh -- registry, MAC, filesystem, event logs, Amcache, device enum, accounts'
    PowerShellVersion = '5.1'

    FunctionsToExport = @(
        'Invoke-FullSpoof',
        'Set-RegistryIdentity',
        'Set-MacAddresses',
        'Set-IPv6Temporary',
        'Clear-ArpCache',
        'Clear-Traces',
        'Clear-EventLogs',
        'Clear-ExecutionHistory',
        'Clear-DeviceEnum',
        'Clear-AccountTokens',
        'Export-IdentitySnapshot',
        'Import-IdentitySnapshot',
        'Start-SpoofSession',
        'Stop-SpoofSession',
        'Get-SpoofSessionStatus',
        'Set-RouterMacSpoof',
        'Set-UPnPIdentity',
        'Set-NetworkNeighborSpoof',
        'Clear-NetworkNeighborCache',
        'Find-HwidFiles',
        'Clear-HwidFiles',
        'Get-ShadowCopyInfo',
        'Remove-AllShadowCopies',
        'Enable-ShadowCopies',
        'Set-ComputerIdentity',
        'Set-MachineSid',
        'Start-SpooferTUI'
    )

    CmdletsToExport   = @()
    VariablesToExport = @()
    AliasesToExport   = @()
}

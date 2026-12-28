# Annule exactement les changements de setup-windows.ps1. A lancer en administrateur.
$ErrorActionPreference = "Stop"
$Group = "BeretOS"
$PcIp = "10.77.0.1"
$StateFile = Join-Path (Join-Path $PSScriptRoot "data") "windows-state.json"

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) { throw "Lancer ce script dans un PowerShell administrateur." }
if (-not (Test-Path -LiteralPath $StateFile)) { throw "Aucun etat enregistre ($StateFile) : setup-windows.ps1 n'a rien a annuler." }
$state = Get-Content -Raw -Encoding UTF8 -LiteralPath $StateFile | ConvertFrom-Json

Get-NetNat -Name $Group -ErrorAction SilentlyContinue | Remove-NetNat -Confirm:$false
Get-NetFirewallRule -Group $Group -ErrorAction SilentlyContinue | Remove-NetFirewallRule

$adapter = Get-NetAdapter -Name $state.interface -ErrorAction SilentlyContinue
if ($adapter) {
    $index = $adapter.ifIndex
    Get-NetIPAddress -InterfaceIndex $index -AddressFamily IPv4 -ErrorAction SilentlyContinue |
        Where-Object { $_.IPAddress -eq $PcIp } | Remove-NetIPAddress -Confirm:$false
    Set-NetIPInterface -InterfaceIndex $index -AddressFamily IPv4 -Forwarding $state.forwarding
    if ($state.dhcp -eq "Enabled") {
        Set-NetIPInterface -InterfaceIndex $index -AddressFamily IPv4 -Dhcp Enabled
    } else {
        foreach ($a in @($state.addresses)) {
            if ($a.ip -and -not (Get-NetIPAddress -InterfaceIndex $index -IPAddress $a.ip -ErrorAction SilentlyContinue)) {
                New-NetIPAddress -InterfaceIndex $index -IPAddress $a.ip -PrefixLength $a.prefix | Out-Null
            }
        }
    }
    $dns = @($state.dns | Where-Object { $_ })
    if ($state.dhcp -ne "Enabled" -and $dns.Count) { Set-DnsClientServerAddress -InterfaceIndex $index -ServerAddresses $dns }
} else {
    Write-Warning "Interface '$($state.interface)' absente : son adresse n'a pas ete restauree."
    throw "NAT et pare-feu retires ; rebrancher l'interface et relancer pour terminer."
}
Remove-Item -LiteralPath $StateFile
Write-Host "Configuration reseau BeretOS annulee."

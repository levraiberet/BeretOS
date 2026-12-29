# BeretOS : preparation reseau du PC. A lancer UNE fois, en administrateur.
#   powershell -ExecutionPolicy Bypass -File deploy\setup-windows.ps1 [-DryRun] [-EnableForwarding]
# Annulation : deploy\undo-windows.ps1
#
# Modifications (et rien d'autre) :
#   1. IPv4 de "Ethernet 2" : DHCP desactive, adresse 10.77.0.1/24, sans passerelle ni DNS
#   2. trois regles de pare-feu entrantes (groupe "BeretOS"), limitees a "Ethernet 2"
#   3. New-NetNat "BeretOS" pour 10.77.0.0/24
#   4. seulement avec -EnableForwarding : transfert IPv4 sur "Ethernet 2"
#   + le fichier d'etat deploy\data\windows-state.json, lu par undo-windows.ps1
param(
    [string]$InterfaceName = "Ethernet 2",
    [switch]$EnableForwarding,
    [switch]$DryRun
)
$ErrorActionPreference = "Stop"
$Subnet = "10.77.0.0/24"
$PcIp = "10.77.0.1"
$Group = "BeretOS"
$DataDir = Join-Path $PSScriptRoot "data"
$StateFile = Join-Path $DataDir "windows-state.json"

function Test-PrefixOverlap([string]$A, [string]$B) {
    $pa = $A.Split("/"); $pb = $B.Split("/")
    $len = [Math]::Min([int]$pa[1], [int]$pb[1])
    $ba = [System.Net.IPAddress]::Parse($pa[0]).GetAddressBytes()
    $bb = [System.Net.IPAddress]::Parse($pb[0]).GetAddressBytes()
    for ($i = 0; $i -lt 4; $i++) {
        $bits = [Math]::Max(0, [Math]::Min(8, $len - 8 * $i))
        $mask = (0xFF -shl (8 - $bits)) -band 0xFF
        if (($ba[$i] -band $mask) -ne ($bb[$i] -band $mask)) { return $false }
    }
    return $true
}

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin -and -not $DryRun) { throw "Lancer ce script dans un PowerShell administrateur." }
if (Test-Path -LiteralPath $StateFile) { throw "Deja configure ($StateFile existe). Lancer d'abord undo-windows.ps1." }

# ---------- verifications, aucune modification ----------
$problems = @()
$adapter = Get-NetAdapter -Name $InterfaceName -ErrorAction SilentlyContinue
if (-not $adapter) { throw "Interface '$InterfaceName' introuvable." }
if ($adapter.PhysicalMediaType -notmatch "802\.3") { $problems += "'$InterfaceName' n'est pas une carte Ethernet." }
if (Get-NetRoute -InterfaceIndex $adapter.ifIndex -DestinationPrefix "0.0.0.0/0" -ErrorAction SilentlyContinue) {
    $problems += "'$InterfaceName' porte une route par defaut : ce n'est pas le cable direct vers le mini PC."
}
if ($adapter.Status -ne "Up") { Write-Warning "'$InterfaceName' sans lien : brancher le cable et alimenter le mini PC." }

foreach ($a in Get-NetIPAddress -AddressFamily IPv4) {
    if ($a.InterfaceIndex -ne $adapter.ifIndex -and (Test-PrefixOverlap "$($a.IPAddress)/$($a.PrefixLength)" $Subnet) -and $a.PrefixLength -ge 8) {
        $problems += "Adresse $($a.IPAddress)/$($a.PrefixLength) sur '$($a.InterfaceAlias)' recouvre $Subnet."
    }
}
foreach ($r in Get-NetRoute -AddressFamily IPv4) {
    $len = [int]$r.DestinationPrefix.Split("/")[1]
    if ($r.InterfaceIndex -eq $adapter.ifIndex -or $len -lt 8) { continue }
    if (Test-PrefixOverlap $r.DestinationPrefix $Subnet) {
        if ($len -ge 24) { $problems += "Route $($r.DestinationPrefix) sur '$($r.InterfaceAlias)' recouvre $Subnet." }
        else { Write-Warning "Route plus large $($r.DestinationPrefix) sur '$($r.InterfaceAlias)' (la /24 reste prioritaire)." }
    }
}
$nats = @(Get-NetNat -ErrorAction SilentlyContinue)
if ($nats.Count) {
    $problems += "NAT deja present : " + (($nats | ForEach-Object { "$($_.Name) $($_.InternalIPInterfaceAddressPrefix)" }) -join ", ") +
        ". Windows ne prend en charge qu'un reseau NAT (WSL/Docker/Hyper-V ?)."
}
if (Get-Command Get-HnsNetwork -ErrorAction SilentlyContinue) {
    try {
        foreach ($n in @(Get-HnsNetwork)) {
            foreach ($s in @($n.Subnets)) {
                if ($s.AddressPrefix -and $s.AddressPrefix -match "^\d+\." -and (Test-PrefixOverlap $s.AddressPrefix $Subnet)) {
                    $problems += "Reseau HNS '$($n.Name)' ($($s.AddressPrefix)) recouvre $Subnet."
                }
            }
        }
    } catch { Write-Warning "Reseaux HNS (WSL/Docker) non lisibles sans droits administrateur." }
}
if (Get-Command docker -ErrorAction SilentlyContinue) {
    try {
        $ids = @(docker network ls -q 2>$null)
        if ($ids.Count) {
            $subnets = docker network inspect -f '{{range .IPAM.Config}}{{println .Subnet}}{{end}}' $ids 2>$null
            foreach ($s in $subnets) {
                if ($s -match "^\d+\.\d+\.\d+\.\d+/\d+$" -and (Test-PrefixOverlap $s $Subnet)) {
                    Write-Warning "Un reseau Docker ($s) recouvre $Subnet : ses conteneurs ne joindront pas le mini PC."
                }
            }
        }
    } catch { Write-Warning "Docker non interroge (arrete ?)." }
}
foreach ($e in @(Get-NetUDPEndpoint -LocalPort 67, 69 -ErrorAction SilentlyContinue)) {
    $p = (Get-Process -Id $e.OwningProcess -ErrorAction SilentlyContinue).ProcessName
    Write-Warning "UDP $($e.LocalAddress):$($e.LocalPort) deja ouvert par $p (PID $($e.OwningProcess))."
}
# Une regle de blocage sur python.exe l'emporte sur les regles d'autorisation.
$blocked = Get-NetFirewallRule -Direction Inbound -Action Block -Enabled True -ErrorAction SilentlyContinue |
    Get-NetFirewallApplicationFilter -ErrorAction SilentlyContinue | Where-Object { $_.Program -match "python" }
if ($blocked) {
    Write-Warning ("Regles de pare-feu BLOQUANT Python (non modifiees) : " + (($blocked.Program | Sort-Object -Unique) -join ", "))
}
if ($problems.Count) {
    $problems | ForEach-Object { Write-Host "PROBLEME : $_" -ForegroundColor Red }
    throw "Rien n'a ete modifie."
}

$ipif = Get-NetIPInterface -InterfaceIndex $adapter.ifIndex -AddressFamily IPv4
$manual = @(Get-NetIPAddress -InterfaceIndex $adapter.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue |
    Where-Object { $_.PrefixOrigin -eq "Manual" } | ForEach-Object { @{ ip = $_.IPAddress; prefix = [int]$_.PrefixLength } })
$dns = @((Get-DnsClientServerAddress -InterfaceIndex $adapter.ifIndex -AddressFamily IPv4).ServerAddresses)

Write-Host "Interface : $InterfaceName (ifIndex $($adapter.ifIndex), DHCP $($ipif.Dhcp))"
Write-Host "  - IPv4 $PcIp/24 sans passerelle"
Write-Host "  - pare-feu (groupe $Group, '$InterfaceName' seulement) : UDP 67, UDP 69, TCP 8077-8078"
Write-Host "  - NAT '$Group' pour $Subnet"
if ($EnableForwarding) { Write-Host "  - transfert IPv4 active sur '$InterfaceName'" }
if ($DryRun) { Write-Host "DryRun : aucune modification."; return }

# ---------- modifications ----------
[System.IO.Directory]::CreateDirectory($DataDir) | Out-Null
@{ interface = $InterfaceName; dhcp = "$($ipif.Dhcp)"; forwarding = "$($ipif.Forwarding)"; addresses = $manual; dns = $dns } |
    ConvertTo-Json -Depth 4 | Set-Content -Encoding UTF8 -LiteralPath $StateFile
try {
    Set-NetIPInterface -InterfaceIndex $adapter.ifIndex -AddressFamily IPv4 -Dhcp Disabled
    Get-NetIPAddress -InterfaceIndex $adapter.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue |
        Where-Object { $_.PrefixOrigin -eq "Manual" } | Remove-NetIPAddress -Confirm:$false
    New-NetIPAddress -InterfaceIndex $adapter.ifIndex -IPAddress $PcIp -PrefixLength 24 | Out-Null

    $common = @{ Group = $Group; Direction = "Inbound"; Action = "Allow"; Profile = "Any"; InterfaceAlias = $InterfaceName }
    # DHCP : le client n'a pas encore d'adresse et diffuse, donc pas de filtre d'adresse.
    New-NetFirewallRule @common -DisplayName "BeretOS DHCP (UDP 67)" -Protocol UDP -LocalPort 67 | Out-Null
    New-NetFirewallRule @common -DisplayName "BeretOS TFTP (UDP 69)" -Protocol UDP -LocalPort 69 `
        -LocalAddress $PcIp -RemoteAddress $Subnet | Out-Null
    New-NetFirewallRule @common -DisplayName "BeretOS sante et HTTP (TCP 8077-8078)" -Protocol TCP -LocalPort 8077, 8078 `
        -LocalAddress $PcIp -RemoteAddress $Subnet | Out-Null

    New-NetNat -Name $Group -InternalIPInterfaceAddressPrefix $Subnet | Out-Null
    if ($EnableForwarding) { Set-NetIPInterface -InterfaceIndex $adapter.ifIndex -AddressFamily IPv4 -Forwarding Enabled }
} catch {
    Write-Host "Echec : $_" -ForegroundColor Red
    Write-Host "Annulation des modifications..."
    & (Join-Path $PSScriptRoot "undo-windows.ps1")
    throw
}
Write-Host "Termine. Serveur d'amorcage : python deploy\pxe_server.py"
Write-Host "Si le mini PC n'a pas Internet : undo-windows.ps1 puis relancer avec -EnableForwarding."

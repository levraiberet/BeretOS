#!/bin/sh
# Applique le bail. /run/beretos/server = serveur DHCP (option 54, sinon siaddr) :
# c'est lui qui donne l'heure et recoit la sante.
# Le Wi-Fi (w*) passe apres l'Ethernet et ne designe jamais ce serveur.
# Sur perte de bail on garde l'adresse : la machine reste joignable.
case $interface in w*) metric=600 ;; *) metric=100 ;; esac
case $1 in
deconfig)
	ip link set "$interface" up
	case $interface in w*) rm -f /run/beretos/wifi.nom ;; esac
	;;
bound | renew)
	if ! ip -4 addr show dev "$interface" | grep -qF "inet $ip/${mask:-16} "; then
		ip -4 addr flush dev "$interface"
		ip addr add "$ip/${mask:-16}" broadcast + dev "$interface"
	fi
	ip route del default dev "$interface" 2>/dev/null
	for r in $router; do ip route add default via "$r" dev "$interface" metric $metric; break; done
	for s in $dns; do echo "nameserver $s"; done > "/run/beretos/dns.$interface"
	cat /run/beretos/dns.* > /etc/resolv.conf
	case $interface in w*) printf '%b' "$(wpa_cli -p /run/wpa -i "$interface" status | sed -n 's/^ssid=//p')" > /run/beretos/wifi.nom ;; *) echo "${serverid:-$siaddr}" > /run/beretos/server ;; esac
	;;
esac

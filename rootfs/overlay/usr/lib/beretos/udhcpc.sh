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
leasefail)
	# Cable direct vers un PC qui ne distribue pas d'adresse : en prendre une soi-meme (169.254.x.y, RFC 3927). Toujours la
	# meme : la derniere recue sur ce cable, sinon tiree de l'adresse de la carte. Un vrai bail la remplacera.
	case $interface in w*) exit 0 ;; esac
	! ip -4 addr show dev "$interface" | grep -q "inet " || exit 0
	a=$(cat /data/beretos/cable 2>/dev/null)
	case $a in 169.254.*) ;; *) m=$(cut -d: -f5,6 "/sys/class/net/$interface/address"); a=169.254.$((0x${m%:*} % 254 + 1)).$((0x${m#*:} % 254 + 1)) ;; esac
	arping -D -q -c 2 -w 2 -I "$interface" "$a" || exit 0 # deja prise
	ip addr add "$a/16" broadcast + dev "$interface"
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
	case $interface:$ip in w*) ;; *:169.254.*) [ "$(cat /data/beretos/cable 2>/dev/null)" = "$ip" ] || { mkdir -p /data/beretos; echo "$ip" > /data/beretos/cable; } ;; esac
	case $interface in w*) printf '%b' "$(wpa_cli -p /run/wpa -i "$interface" status | sed -n 's/^ssid=//p')" > /run/beretos/wifi.nom ;; *) echo "${serverid:-$siaddr}" > /run/beretos/server ;; esac
	;;
esac

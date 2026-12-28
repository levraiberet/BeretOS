#!/bin/sh
# Aucune adresse en dur : IP, masque, routeur, DNS et serveur viennent du DHCP,
# redemande sans jamais abandonner.
. /usr/lib/beretos/common.sh
: > /etc/resolv.conf

find_if() {
	for d in /sys/class/net/*; do
		[ -e "$d/device" ] && [ ! -e "$d/wireless" ] && [ "$(cat $d/type)" = 1 ] && { echo "${d##*/}"; return; }
	done
}
i=0
until ifc=$(find_if); [ -n "$ifc" ]; do
	[ $i -eq 100 ] && log "aucune carte Ethernet pour l'instant"
	sleep 0.2; i=$((i + 1))
done
echo "$ifc" > /run/beretos/iface
ip link set "$ifc" up
supervise udhcpc udhcpc -f -i "$ifc" -x hostname:beretos -t 10 -T 1 -A 2 -s /usr/lib/beretos/udhcpc.sh

/usr/lib/beretos/time.sh

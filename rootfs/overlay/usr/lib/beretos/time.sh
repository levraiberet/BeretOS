#!/bin/sh
# L'horloge materielle peut repartir en 2009 (pile CMOS) : la regler AVANT toute
# operation TLS. D'abord l'en-tete HTTP Date du serveur DHCP, puis NTP. En cas
# d'echec on demarre quand meme et la sante le signale (clock=none).
. /usr/lib/beretos/common.sh
MONTHS="JanFebMarAprMayJunJulAugSepOctNovDec"

# Le PC par le cable, ou un serveur de noms (Wi-Fi, routeur).
until [ -e /run/beretos/server ] || grep -q nameserver /etc/resolv.conf; do sleep 0.1; done
server=$(cat /run/beretos/server 2>/dev/null)

from_server() {
	[ -n "$server" ] || return 1
	line=$(printf 'GET / HTTP/1.0\r\nHost: %s\r\n\r\n' "$server" | timeout 4 nc "$server" 8077 2>/dev/null |
		tr -d '\r' | grep -i -m1 '^date:') || return 1
	# Date: Thu, 24 Dec 2026 18:30:00 GMT
	set -- $line
	[ $# -ge 6 ] || return 1
	m=${MONTHS%%"$4"*}
	[ "$m" != "$MONTHS" ] || return 1
	# Refuser une heure anterieure a la construction de l'image.
	[ "$5" -ge "$(cut -d- -f1 /etc/beretos-build-date)" ] 2>/dev/null || return 1
	date -u -s "$5-$((${#m} / 3 + 1))-$3 $6" >/dev/null 2>&1
}

from_ntp() {
	peers=${server:+-p $server}
	grep -q nameserver /etc/resolv.conf && peers="$peers -p pool.ntp.org"
	timeout 10 borne heure ntpd -n -q $peers >/var/log/ntp-initial.log 2>&1
}

src=none
for try in 1 2 3; do
	if from_server; then src=pc; break; fi
	sleep 1
done
[ $src = none ] && from_ntp && src=ntp
if [ $src = none ]; then
	log "ATTENTION : heure non reglee (ni serveur ni NTP), TLS echouera"
else
	log "heure reglee via $src : $(date -u '+%F %T') UTC"
	hwclock -u -w 2>/dev/null
fi
echo $src > /run/beretos/clock

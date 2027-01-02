#!/bin/sh
# Sante. Controles LOCAUX (stockage, carte reseau, sshd, podman info) puis POST
# au serveur DHCP. ok=true seulement si tout passe ; ne depend ni d'Internet ni
# de NTP.
# Si les controles locaux echouent sans interruption pendant 5 minutes apres le
# demarrage, on redemarre (mini PC seulement) pour que le serveur PXE serve l'image de secours.
# Un serveur injoignable ne declenche JAMAIS de redemarrage, et des que les
# controles locaux ont reussi une fois, seuls les services sont relances.
# Ligne du noyau : beretos.noreboot, beretos.health_deadline=<secondes>.
. /usr/lib/beretos/common.sh
version=$(cat /etc/beretos-version)
deadline=$(cmdline_opt health_deadline)
deadline=${deadline:-300}

local_check() {
	[ -e /run/beretos/storage.ready ] || { fail=stockage; return 1; }
	ifc=$(cat /run/beretos/iface 2>/dev/null)
	! carte_fragile || { [ -n "$ifc" ] && [ -e "/sys/class/net/$ifc" ]; } || { fail=reseau; return 1; }
	# podman avant sshd : a froid il prend le temps dont sshd a besoin pour ecouter, les deux attentes se recouvrent.
	timeout 90 podman info >/dev/null 2>/var/log/podman-info.log || { fail=podman; return 1; }
	echo | timeout 3 nc 127.0.0.1 22 2>/dev/null | grep -q '^SSH-' || { fail=sshd; return 1; }
}
post() { # post ok boot_ms : echoue tant que le serveur ou l'heure manquent
	server=$(cat /run/beretos/server 2>/dev/null)
	[ -n "$server" ] && [ -e /run/beretos/clock ] || return 1
	wget -q -T 5 -O /dev/null --header 'Content-Type: application/json' \
		--post-data "{\"version\":\"$version\",\"boot_ms\":$2,\"ok\":$1,\"clock\":\"$(cat /run/beretos/clock)\"}" \
		"http://$server:8077/health" 2>/dev/null
}
ms() { awk '{printf "%d", $1 * 1000}' /proc/uptime; }

# Le programme de podman est lu (et decompresse) pendant l'attente du stockage : le controle "podman info" arrive a chaud.
cat /usr/bin/podman > /dev/null 2>&1 &
boot_ms= bad_sent= fail=
while :; do
	if local_check; then
		[ -n "$boot_ms" ] || { boot_ms=$(ms); echo "$boot_ms" > /run/beretos/boot_ms; log "systeme sain en ${boot_ms} ms"; beretos-maj valide > /dev/null 2>&1 & }
		if post true "$boot_ms"; then
			echo ok > /run/beretos/health
			beretos-maj annonce
			exit 0
		fi
		# Sain, sans serveur BeretOS sur le cable : le cas de presque tous les PC. Quelques essais espaces, puis plus rien.
		echo ok > /run/beretos/health
		for t in 1 2 4 8 15 30 60 120; do
			sleep $t
			post true "$boot_ms" && { beretos-maj annonce; break; }
		done
		exit 0
	else
		echo "echec : $fail" > /run/beretos/health
		# boot_ms vide = les controles locaux n'ont jamais reussi.
		if [ -z "$boot_ms" ]; then
			if [ -z "$bad_sent" ] && [ "$(uptime_s)" -ge $((deadline * 2 / 5)) ]; then
				post false "$(ms)" && bad_sent=1
			fi
			if carte_fragile && [ "$(uptime_s)" -ge "$deadline" ] && ! grep -qw beretos.noreboot /proc/cmdline; then
				log "controles locaux en echec ($fail) depuis ${deadline} s : redemarrage"
				reboot
				exit 1
			fi
		fi
	fi
	# Tout juste demarre : controle frequent, puis toutes les secondes.
	if [ -z "$boot_ms" ] && [ "$(uptime_s)" -lt 10 ]; then sleep 0.05; else sleep 1; fi
done

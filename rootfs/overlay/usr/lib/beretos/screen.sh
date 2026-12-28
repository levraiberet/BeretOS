#!/bin/sh
# Ecran d'etat en lecture seule sur tty1, redessine toutes les 2 s. Aucune
# session : le clavier ne sert qu'a rallumer l'ecran (eteint apres 10 min).
# Presque tout est lu avec les commandes internes du shell, pour le CPU.
. /usr/lib/beretos/common.sh
TTY=${SCREEN_TTY:-/dev/tty1}
exec < "$TTY" > "$TTY" 2>/dev/null
stty -echo
E=$(printf '\033')
B="$E[1m" N="$E[0m" G="$E[1;32m" R="$E[1;31m" Y="$E[1;33m"
# Un premier texte fait prendre l'ecran par fbcon, puis on charge la grande police.
echo "BeretOS"
sleep 1
FONT=/usr/share/consolefonts/ter-132b.psf
setfont -C "$TTY" $FONT
# Curseur cache, extinction apres 10 min (envoye une seule fois : cela rallume).
printf '%s' "$E[?25l$E[9;10]$E[14;10]$E[2J"

version=$(cat /etc/beretos-version)
i=0 total0=0 idle0=0 ip= disk= names= count=0
# Ecran eteint : aucun connecteur branche n'est allume.
screen_off() {
	off=1
	for c in /sys/class/drm/card*-*; do
		read -r s < "$c/status" && [ "$s" = connected ] && read -r d < "$c/dpms" || continue
		[ "$d" = On ] && return 1
		off=0
	done
	return $off
}
line() { frame="$frame  $1$E[K
"; }
go() { GO="$(($1 / 1048576)).$(($1 % 1048576 * 10 / 1048576))"; } # sans sous-shell

while [ -z "${SCREEN_ITER:-}" ] || [ $i -lt "$SCREEN_ITER" ]; do
	[ $i -eq 5 ] && setfont -C "$TTY" $FONT # le pilote i915 peut arriver apres
	if screen_off; then i=$((i + 1)); sleep "${SCREEN_PERIOD:-2}"; continue; fi
	# Lents : adresse et disque (30 s), conteneurs (10 s).
	if [ $((i % 15)) -eq 0 ] || [ -z "$ip" ]; then
		ip=
		read -r ifc < /run/beretos/iface && ip=$(ip -4 -o addr show dev "$ifc" | awk '{print $4; exit}')
		if mountpoint -q /data; then m=/data w=SSD; else m=/var/lib/containers w="en RAM"; fi
		disk=$(df -h $m | awk -v w="$w" 'NR == 2 {print $3 " / " $2 " utilises (" w ")"}')
	fi
	if [ $((i % 5)) -eq 0 ]; then
		names= count=0
		for f in /proc/[0-9]*/comm; do
			read -r c < "$f" && [ "$c" = conmon ] || continue
			n=$(tr '\0' '\n' < "${f%comm}cmdline" | awk 'p {print; exit} $0 == "-n" {p = 1}')
			count=$((count + 1))
			names="$names ${n:-?}"
		done
	fi

	read -r up _ < /proc/uptime
	up=${up%.*}
	read -r _ u ni s id io irq sirq st _ < /proc/stat
	total=$((u + ni + s + id + io + irq + sirq + st)) idle=$((id + io))
	dt=$((total - total0))
	cpu=0
	[ $dt -gt 0 ] && cpu=$((100 * (dt - idle + idle0) / dt))
	total0=$total idle0=$idle
	mt=0 ma=0
	while read -r k v _; do
		case $k in
		MemTotal:) mt=$v ;;
		MemAvailable:) ma=$v; break ;;
		esac
	done < /proc/meminfo
	mhz=
	read -r f < /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq && mhz="$((f / 1000)) MHz"
	read_temps
	temps=
	if [ -n "$CPU_T" ]; then
		c=$G
		[ "$CPU_T" -ge 75000 ] && c=$Y
		[ "$CPU_T" -ge 88000 ] && c=$R
		temps="CPU $c$((CPU_T / 1000)) C$N"
	fi
	[ -n "$PCH_T" ] && temps="$temps   PCH $((PCH_T / 1000)) C"
	[ -n "$DISK_T" ] && temps="$temps   NVMe $((DISK_T / 1000)) C"
	health= thermal=
	read -r health < /run/beretos/health
	read -r thermal < /run/beretos/thermal
	case $health in
	ok) health="${G}OK$N" ;;
	"sain,"*) health="${Y}OK en local, PC injoignable$N" ;;
	echec*) health="$R$health$N" ;;
	*) health="${Y}demarrage...$N" ;;
	esac
	case $thermal in BRIDE*) thermal="$R$thermal$N" ;; esac

	frame="$E[H"
	line ""
	line "${B}BeretOS$N  $version"
	line ""
	line "Sante        $health"
	line "Adresse IP   ${B}${ip:-aucune}$N"
	line "En marche    $((up / 86400)) j $((up % 86400 / 3600)) h $((up % 3600 / 60)) min"
	line ""
	line "Processeur   $cpu %   $mhz"
	go $((mt - ma)); used=$GO; go $mt
	line "Memoire      $used / $GO Go"
	line "Temperature  ${temps:-inconnue}"
	line "Thermique    ${thermal:-normale}"
	line "Disque       $disk"
	line ""
	line "Conteneurs   $count en marche"
	line "            $names"
	printf '%s%s' "$frame" "$E[J"
	i=$((i + 1))
	sleep "${SCREEN_PERIOD:-2}"
done

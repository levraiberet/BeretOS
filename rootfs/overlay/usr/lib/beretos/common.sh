# Fonctions partagees (sh busybox).
log() { echo "beretos: $*" > /dev/kmsg 2>/dev/null; }

# Machine pour laquelle BeretOS est regle au plus pres. Ailleurs, les reglages du fabricant sont gardes.
carte_fragile() { case $(cat /sys/class/dmi/id/board_name 2>/dev/null) in NUC7i[357]BN*) return 0 ;; esac; return 1; }

uptime_s() { cut -d. -f1 /proc/uptime; }

wait_file() { while [ ! -e "$1" ]; do sleep 0.1; done; }

cmdline_opt() { # cmdline_opt nom : valeur de beretos.<nom>= sur la ligne du noyau
	for w in $(cat /proc/cmdline); do
		case $w in "beretos.$1="*) echo "${w#*=}" ;; esac
	done
}

option() { # option nom defaut : ligne du noyau, sinon /data/beretos/options (beretos-options)
	_v=$(cmdline_opt "$1")
	[ -n "$_v" ] || _v=$(sed -n "s/^$1=//p" "${BERETOS_OPTIONS:-/data/beretos/options}" 2>/dev/null)
	echo "${_v:-$2}"
}

# Derniere adresse recue par le cable : le service du reseau n'a pas acces au disque, on la lui prete et on la garde.
cable_lire() { [ -s /run/beretos/reseau/cable ] || { read -r _c 2>/dev/null < /data/beretos/cable && echo "$_c" | borne reseau sh -c 'cat > /run/beretos/reseau/cable'; }; }
cable_garder() {
	_c=; read -r _c 2>/dev/null < /run/beretos/reseau/cable; _g=; read -r _g 2>/dev/null < /data/beretos/cable
	[ "$_c" != "$_g" ] || return 0
	case $_c in 169.254.*) ;; *) return 0 ;; esac
	case $_c in *[!0-9.]*) return 0 ;; esac
	[ -d /data/beretos ] && echo "$_c" > /data/beretos/cable
}

# Relance un service tant que le systeme ne s'arrete pas (attente croissante).
supervise() {
	_n=$1; shift
	(
		_d=1
		while [ ! -e /run/beretos/stopping ]; do
			_t=$(uptime_s)
			"$@" </dev/null >>"/var/log/$_n.log" 2>&1
			_rc=$?
			[ -e /run/beretos/stopping ] && break
			[ $(($(uptime_s) - _t)) -gt 60 ] && _d=1
			log "service $_n termine (code $_rc), relance dans ${_d}s"
			[ "$(wc -c < "/var/log/$_n.log")" -gt 1048576 ] && : > "/var/log/$_n.log"
			sleep $_d
			[ $_d -lt 30 ] && _d=$((_d * 2))
		done
	) &
}

# Temperatures en millidegres, sans processus fils. Les valeurs absurdes
# (acpitz a -263 C) sont ignorees. Fixe CPU_T, PCH_T et DISK_T (vides si absents).
read_temps() {
	CPU_T= PCH_T= DISK_T=
	for _d in "${HWMON:-/sys/class/hwmon}"/hwmon*; do
		read -r _n 2>/dev/null < "$_d/name" || continue
		# Les autres capteurs ne sont meme pas lus : celui du Wi-Fi interroge la carte (0,5 ms et une interruption a chaque fois).
		case $_n in coretemp | k10temp | pch* | nvme | drivetemp) ;; *) continue ;; esac
		for _f in "$_d"/temp*_input; do
			read -r _v 2>/dev/null < "$_f" || continue
			[ "$_v" -gt 0 ] 2>/dev/null && [ "$_v" -lt 125000 ] || continue
			case $_n in
			coretemp | k10temp) [ "$_v" -gt "${CPU_T:-0}" ] && CPU_T=$_v ;;
			pch*) PCH_T=$_v ;;
			nvme | drivetemp) [ "$_v" -gt "${DISK_T:-0}" ] && DISK_T=$_v ;;
			esac
		done
	done
}

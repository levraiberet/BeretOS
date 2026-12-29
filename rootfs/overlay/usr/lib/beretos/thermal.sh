#!/bin/sh
# Protection thermique (refroidissement du mini PC defaillant).
# 1. Limite de puissance (RAPL) : le processeur la tient lui-meme, en millisecondes, donc sans pointe entre deux mesures.
#    Elle s'apprend : baisse des 86 C ; monte seulement quand la machine tire vraiment cette puissance et reste sous 78 C.
#    Rien n'est appris la premiere minute : la chaleur vient alors du BIOS (pleine puissance), pas de notre limite.
#    Un ventilateur nettoye la fait donc remonter seule jusqu'a celle du BIOS. Gardee sur le SSD d'un demarrage a l'autre.
# 2. Secours, a 92 C ou si la limite est deja au plancher : turbo coupe et max_perf_pct baisse de 10 points par mesure
#    (plancher 30) ; retour par paliers sous 75 C.
. /usr/lib/beretos/common.sh
PSTATE=${PSTATE:-/sys/devices/system/cpu/intel_pstate}
STATE=${STATE:-/run/beretos/thermal}
RAPL=${RAPL:-/sys/class/powercap/intel-rapl:0}
MEMO=${MEMO:-/data/beretos/puissance}
PERIOD=${PERIOD:-5}
WARM=86000 COOL=78000 HIGH=92000 LOW=75000 FLOOR=30
W_MIN=7 W_START=15 # watts ; W_START : prudent tant que rien n'est appris

# Reglage d'origine du turbo (le BIOS peut l'avoir desactive).
[ -e "$STATE.turbo" ] || cat "$PSTATE/no_turbo" > "$STATE.turbo"
read -r turbo0 < "$STATE.turbo"
episodes=0 last= hot= watts= w_max= e0= memo=
chauffe=$((${CHAUFFE:-60} / PERIOD)) # mesures de la premiere minute

event() {
	log "thermique : $*"
	echo "$(date '+%F %T') $*" >> "${THERMAL_LOG:-/var/log/thermal.log}"
}
save() {
	if [ -n "$hot" ]; then s="BRIDE (turbo coupe, max $pct %)"; else s="normale"; fi
	[ -n "$watts" ] && [ "$watts" -lt "$w_max" ] && s="$s, $watts W au plus"
	[ $episodes -gt 0 ] && s="$s - $episodes alerte(s), derniere a $last"
	echo "$s" > "$STATE"
}
limit() { # limit watts : moyenne et pointe courte
	echo $(($1 * 1000000)) > "$RAPL/constraint_0_power_limit_uw" && echo $((($1 + 3) * 1000000)) > "$RAPL/constraint_1_power_limit_uw" && watts=$1
}
remember() { # hors du chemin chaud : seulement quand la valeur a change et que le SSD est monte
	[ $chauffe -le 0 ] && [ "$watts" != "$memo" ] && [ -d "${MEMO%/*}" ] && echo "$watts" > "$MEMO" 2>/dev/null && memo=$watts
}
power() { # watts tires depuis la derniere mesure, dans PW ; vide si inconnu
	PW=
	read -r e1 2>/dev/null < "$RAPL/energy_uj" || return
	[ -n "$e0" ] && [ "$e1" -gt "$e0" ] && PW=$(((e1 - e0) / PERIOD / 1000000))
	e0=$e1
}

if read -r w_max 2>/dev/null < "$RAPL/constraint_0_max_power_uw" && w_max=$((w_max / 1000000)) && [ "$w_max" -gt $W_MIN ]; then
	echo 1000000 > "$RAPL/constraint_0_time_window_us" 2>/dev/null # moyenne sur 1 s : le BIOS met 28 s, trop long pour ce refroidissement
	carte_fragile || W_START=$w_max # refroidissement suppose sain ailleurs : on part de la limite du BIOS
	limit $W_START 2>/dev/null || watts=
	[ -z "$watts" ] && log "thermique : limite de puissance indisponible"
fi
read -r pct < "$PSTATE/max_perf_pct"
[ "$pct" -lt 100 ] && hot=1
save
while :; do
	if [ -n "$watts" ] && [ -z "$memo" ] && [ -e /run/beretos/storage.ready ]; then
		read -r memo 2>/dev/null < "$MEMO"
		case $memo in '' | *[!0-9]*) memo=0 ;; esac
		[ "$memo" -ge $W_MIN ] && [ "$memo" -le "$w_max" ] && limit "$memo"
		save
	fi
	if [ $chauffe -gt 0 ]; then
		chauffe=$((chauffe - 1)) # fin de la premiere minute : retour a la limite apprise
		[ $chauffe -eq 0 ] && [ -n "$watts" ] && [ "${memo:-0}" -gt "$watts" ] && limit "$memo" && save
	fi
	read_temps
	[ -n "$watts" ] && power
	if [ -n "$CPU_T" ] && [ -n "$watts" ]; then
		if [ "$CPU_T" -ge $WARM ] && [ "$watts" -gt $W_MIN ]; then
			n=$((watts - (CPU_T >= HIGH ? 4 : 2)))
			[ $n -lt $W_MIN ] && n=$W_MIN
			limit $n; event "$((CPU_T / 1000)) C : $n W au plus"; remember; save
		elif [ -z "$hot" ] && [ "$CPU_T" -lt $COOL ] && [ "$watts" -lt "$w_max" ] && [ -n "$PW" ] && [ $((PW * 10)) -ge $((watts * 8)) ]; then
			limit $((watts + 1)); remember; save
		fi
	fi
	if [ -n "$CPU_T" ] && { [ "$CPU_T" -ge $HIGH ] || { [ "$CPU_T" -ge 88000 ] && [ "${watts:-$W_MIN}" -le $W_MIN ]; }; }; then
		if [ -z "$hot" ]; then
			hot=1 episodes=$((episodes + 1)) last=$(date '+%T')
		fi
		echo 1 > "$PSTATE/no_turbo"
		if [ "$pct" -gt $FLOOR ]; then
			pct=$((pct - 10))
			[ $pct -lt $FLOOR ] && pct=$FLOOR
			echo $pct > "$PSTATE/max_perf_pct"
			event "$((CPU_T / 1000)) C : turbo coupe, max_perf_pct=$pct"
		fi
		save
	elif [ -n "$hot" ] && [ -n "$CPU_T" ] && [ "$CPU_T" -lt $LOW ]; then
		pct=$((pct + 10))
		[ $pct -ge 100 ] && pct=100
		echo $pct > "$PSTATE/max_perf_pct"
		if [ $pct -eq 100 ]; then
			echo "$turbo0" > "$PSTATE/no_turbo"
			hot=
		fi
		event "$((CPU_T / 1000)) C : max_perf_pct=$pct${hot:+ (turbo encore coupe)}"
		save
	fi
	sleep "$PERIOD"
done

# Voyant de la machine (sh busybox, a inclure apres common.sh). Eteint tant que tout va bien ; plus c'est grave, plus il se voit :
# a surveiller = jaune faible et fixe, probleme = rouge moyen en fondu, critique = rouge a fond qui clignote.
# Aucun programme de plus : led_tour est appele par la boucle de beretos-veille, qui se reveille deja toutes les 30 s.
# Sortie : anneau des NUC6/7 (kernel/led), sinon un voyant d'etat du noyau dans /sys/class/leds, sinon rien.
LED_ETAT=${LED_ETAT:-/run/beretos/led} LED_DEMANDE=${LED_DEMANDE:-/run/beretos/led-demande}
LED_SYS=${LED_SYS:-/sys} LED_RUN=${LED_RUN:-/run/beretos} LED_PROC=${LED_PROC:-/proc}

led_code() { # couleur -> LED_C (anneau) et LED_RVB ; echoue si inconnue
	case $1 in
	eteint) LED_C=0 LED_RVB="0 0 0" ;; cyan) LED_C=1 LED_RVB="0 255 255" ;; rose) LED_C=2 LED_RVB="255 0 128" ;;
	jaune) LED_C=3 LED_RVB="255 160 0" ;; bleu) LED_C=4 LED_RVB="0 0 255" ;; rouge) LED_C=5 LED_RVB="255 0 0" ;;
	vert) LED_C=6 LED_RVB="0 255 0" ;; blanc) LED_C=7 LED_RVB="255 255 255" ;; *) return 1 ;;
	esac
}
led_sortie() { # LED_F et LED_T (anneau, rvb, simple) ; echoue si la machine n'a pas de voyant utilisable
	for LED_F in "$LED_SYS"/bus/wmi/drivers/beretos_led/*/ring; do [ -w "$LED_F" ] && { LED_T=anneau; return 0; }; done
	for LED_F in "$LED_SYS"/class/leds/*; do # plusieurs couleurs ; jamais le clavier
		case $LED_F in *kbd* | *keyboard*) continue ;; esac
		[ -w "$LED_F/multi_intensity" ] && [ "$(cat "$LED_F/multi_index")" = "red green blue" ] && { LED_T=rvb; return 0; }
	done
	for LED_F in "$LED_SYS"/class/leds/*:fault "$LED_SYS"/class/leds/*:alarm "$LED_SYS"/class/leds/*red:status; do
		[ -w "$LED_F/brightness" ] && { LED_T=simple; return 0; }
	done
	LED_F= LED_T=; return 1
}
led_mettre() { # couleur force(0-100) effet(fixe fondu clignote) ; n'ecrit que si quelque chose change
	[ "$1" != eteint ] && [ "$2" -gt 0 ] || set -- eteint 0 fixe
	_veut="$1 $2 $3"; _a=; read -r _a 2>/dev/null < "$LED_ETAT"
	[ "$_a" != "$_veut" ] || return 0
	led_code "$1" && led_sortie || return 1
	case $3 in clignote) _b=1 _ms=500 ;; fondu) _b=7 _ms=1000 ;; *) _b=4 _ms= ;; esac
	case $LED_T in
	anneau) echo "$2 $_b $LED_C" > "$LED_F" ;;
	*)
		if [ "$1" = eteint ] || { [ $LED_T = simple ] && [ "$1" != rouge ]; }; then # voyant simple : allume = probleme
			echo none > "$LED_F/trigger"; echo 0 > "$LED_F/brightness"
		else
			[ $LED_T = simple ] || echo "$LED_RVB" > "$LED_F/multi_intensity"
			echo none > "$LED_F/trigger"
			read -r _m < "$LED_F/max_brightness"; echo $(((_m * $2 + 99) / 100)) > "$LED_F/brightness"
			if [ -n "$_ms" ]; then # le noyau fait clignoter seul ; le fondu devient un battement lent
				echo timer > "$LED_F/trigger"
				[ ! -w "$LED_F/delay_on" ] || { echo $_ms > "$LED_F/delay_on"; echo $_ms > "$LED_F/delay_off"; }
			fi
		fi ;;
	esac 2>/dev/null || return 1
	echo "$_veut" > "$LED_ETAT"
}
led_examen() { # LED_CRIT, LED_MAL, LED_VOIR : ce qui est critique, en probleme, a surveiller
	LED_CRIT= LED_MAL= LED_VOIR=
	_l=; read -r _l 2>/dev/null < "$LED_RUN/health"; case $_l in echec*) LED_CRIT="demarrage : ${_l#*: }, " ;; esac
	_l=; read -r _l 2>/dev/null < "$LED_RUN/thermal"; case $_l in BRIDE*) LED_VOIR="processeur trop chaud, " ;; esac
	while read -r _l; do LED_MAL="${LED_MAL}conteneur $_l arrete, "; done 2>/dev/null < "$LED_RUN/conteneurs-arretes"
	for _f in "$LED_SYS"/fs/ext4/*/errors_count; do
		_l=0; read -r _l 2>/dev/null < "$_f"; [ "$_l" = 0 ] || LED_CRIT="${LED_CRIT}erreurs sur le disque, "
	done
	if [ -e "$LED_RUN/storage.ready" ]; then
		set -- $(df -P "${LED_DISQUE:-/var/lib/containers}" 2>/dev/null | tail -n 1); _p=${5%\%}
		case $_p in '' | *[!0-9]*) ;; 98 | 99 | 100) LED_CRIT="${LED_CRIT}disque plein a $_p %, " ;; 9[5-7]) LED_MAL="${LED_MAL}disque plein a $_p %, " ;; 9?) LED_VOIR="${LED_VOIR}disque rempli a $_p %, " ;; esac
	fi
	# Reseau : seulement s'il a deja marche depuis le demarrage (un PC sans cable n'est pas en panne).
	_r=; while read -r _i _d _l; do [ "$_d" = 00000000 ] && _r=1; done 2>/dev/null < "$LED_PROC/net/route"
	if [ -n "$_r" ]; then [ -e "$LED_RUN/led-reseau" ] || : > "$LED_RUN/led-reseau"
	elif [ -e "$LED_RUN/led-reseau" ]; then LED_MAL="${LED_MAL}reseau perdu, "; fi
	LED_CRIT=${LED_CRIT%, } LED_MAL=${LED_MAL%, } LED_VOIR=${LED_VOIR%, }
}
led_tour() { # led_tour [tout-de-suite] : une alerte doit etre vue deux fois de suite, sauf demande immediate
	_mode=$(option led auto)
	if [ "$_mode" = non ]; then led_mettre eteint 0 fixe; return; fi
	led_examen
	_crit=$LED_CRIT _mal=$LED_MAL _voir=$LED_VOIR
	[ -n "${1:-}" ] || { [ -n "$LED_A1" ] || _crit=; [ -n "$LED_A2" ] || _mal=; [ -n "$LED_A3" ] || _voir=; }
	LED_A1=$LED_CRIT LED_A2=$LED_MAL LED_A3=$LED_VOIR
	_q=; read -r _q 2>/dev/null < "$LED_DEMANDE"
	if [ -n "$_crit" ]; then set -- rouge "$(option led_critique 100)" clignote
	elif [ -n "$_mal" ]; then set -- rouge "$(option led_probleme 50)" "$(option led_effet fondu)"
	elif [ -n "$_q" ]; then set -- "$_q" "$(option led_force 100)" fixe
	elif [ -n "$_voir" ]; then set -- jaune "$(option led_surveiller 20)" fixe
	elif [ "$_mode" = auto ]; then set -- eteint 0 fixe
	else set -- "$_mode" "$(option led_force 100)" fixe; fi
	_dit="$_crit|$_mal|$_voir"
	[ "$_dit" = "$LED_DIT" ] || { [ "$_dit$LED_DIT" = "||" ] || log "voyant $1 : ${_crit:-${_mal:-${_voir:-tout va bien}}}"; LED_DIT=$_dit; }
	led_mettre "$@"
}

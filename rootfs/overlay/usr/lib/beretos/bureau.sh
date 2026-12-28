#!/bin/sh
# Bureau graphique. S'il s'arrete trois fois de suite en moins de 20 s, l'ecran
# d'etat en texte prend le relais jusqu'au prochain demarrage.
. /usr/lib/beretos/common.sh
n=0
while [ $n -lt 3 ]; do
	while [ -e /run/beretos/affichage-coupe ]; do sleep 1; done # beretos-affichage off
	t=$(uptime_s)
	beretos-bureau
	rc=$?
	[ -e /run/beretos/stopping ] && exit 0
	[ ! -e /run/beretos/affichage-coupe ] || continue
	log "bureau arrete (code $rc)"
	if [ $(($(uptime_s) - t)) -lt 20 ]; then n=$((n + 1)); else n=0; fi
	sleep 1
done
beretos-bureau --texte
log "bureau en echec : ecran d'etat en texte"
exec /usr/lib/beretos/screen.sh

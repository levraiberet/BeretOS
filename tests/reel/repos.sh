#!/bin/sh
# repos.sh <fichier> <commande podman> : consommation et memoire au repos, puis demarrage de conteneurs
R=$1 P=$2 E=/sys/class/powercap/intel-rapl:0
sleep 45; sync
awk '/^MemTotal/{t=$2} /^MemAvailable/{a=$2} END{print "ram_prise_mio", (t-a)/1024; print "ram_totale_mio", t/1024}' /proc/meminfo >> $R
echo "processus $(ls -d /proc/[0-9]* | while read p; do [ -s $p/cmdline ] && echo x; tr -d '\0' < $p/cmdline | head -c1 | grep -q . && echo y; done 2>/dev/null | grep -c y)" >> $R
i=0; while [ $i -lt 3 ]; do a=$(cat $E/energy_uj); sleep 15; b=$(cat $E/energy_uj); echo "repos_mw $(((b-a)/15000))" >> $R; i=$((i+1)); done
$P run --rm --network=none alpine true; $P run --rm alpine true
for n in none reseau; do i=0; o=; [ $n = none ] && o=--network=none
while [ $i -lt 3 ]; do a=$(cut -d' ' -f1 /proc/uptime); j=0; while [ $j -lt 10 ]; do $P run --rm $o alpine true || echo "ECHEC conteneur" >> $R; j=$((j+1)); done
b=$(cut -d' ' -f1 /proc/uptime); echo "conteneur_${n}_ms $(awk "BEGIN{print ($b-$a)*100}")" >> $R; i=$((i+1)); done; done

#!/bin/sh
# Dans un espace reseau a part : unshare -n sh suite.sh <beretos-parefeu>. Un client dans un second espace essaie d'entrer.
P=$1 T=$(mktemp -d); export PAREFEU=$T/f
ok() { if eval "$2"; then echo "OK   $1"; else echo "RATE $1"; fi; }
ip link set lo up; ip link add va type veth peer name vb; ip addr add 10.9.0.1/24 dev va; ip link set va up
unshare -n sleep 50 & C=$!; sleep 0.5; ip link set vb netns $C
c() { nsenter -t $C -n "$@"; }
c ip addr add 10.9.0.2/24 dev vb; c ip link set vb up; c ip link set lo up
for p in 22 8080 9090; do (while :; do echo bonjour | nc -l -p $p > /dev/null 2>&1 || sleep 0.1; done) & done; sleep 0.5
entre() { [ "$(c timeout 2 nc 10.9.0.1 $1 < /dev/null 2>/dev/null)" = bonjour ]; }
ok "eteint : tout entre" 'entre 8080'
sh $P oui; ok "allume : 8080 ferme" '! entre 8080'; ok "SSH reste ouvert" 'entre 22'; ok "ping" 'c ping -c1 -W1 10.9.0.1 > /dev/null'
ok "interieur libre" '[ "$(timeout 2 nc 127.0.0.1 9090 < /dev/null)" = bonjour ]'
sh $P ouvrir 8080; ok "8080 ouvert" 'entre 8080'; ok "9090 toujours ferme" '! entre 9090'
sh $P ouvrir 9090/tcp 10.9.0.7; ok "9090 reserve a un autre" '! entre 9090'; sh $P ouvrir 9090 10.9.0.0/24; ok "9090 ouvert au reseau" 'entre 9090'
cp $T/f $T/copie
ok "port faux refuse" '! sh $P ouvrir 70000 2>/dev/null'; ok "adresse fausse refusee" '! sh $P ouvrir 80 "1.2.3.4; drop" 2>/dev/null'; ok "adresse impossible refusee" '! sh $P ouvrir 80 999.1.1.1 2>/dev/null'
ok "fichier intact apres un refus" 'cmp -s $T/f $T/copie'; ok "regles intactes" 'entre 8080 && ! entre 1234'
sh $P fermer 8080; ok "8080 referme" '! entre 8080'; sh $P etat; sh $P non; ok "eteint : tout entre" 'entre 8080'
kill $C; rm -rf "$T"; kill 0

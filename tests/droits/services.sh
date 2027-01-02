#!/bin/sh
# Ce que les profils de borne (conteneurs/borne.c) laissent et interdisent vraiment. En root sur BeretOS. Usage : services.sh [borne]
B=${1:-borne}; R=0
dit() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "RATE $2"; R=1; fi; }
refuse() { n=$1; shift; if "$@" > /dev/null 2>&1; then dit 1 "$n"; else dit 0 "$n"; fi; }
permis() { n=$1; shift; "$@" > /dev/null 2>&1; dit $? "$n"; }
T=/run/beretos/essai-droits; echo secret > $T; chmod 644 $T
for p in reseau heure journal; do
	permis "$p : lance un programme" $B $p true
	refuse "$p : ne lit pas /data" $B $p ls /data
	refuse "$p : ne lit pas les fichiers de /run" $B $p cat $T
	refuse "$p : n'ecrit pas dans /run" $B $p sh -c "echo x > $T"
	refuse "$p : n'ecrit pas dans /etc" $B $p sh -c 'echo x > /etc/essai-droits'
	refuse "$p : ne voit pas les mots de passe" $B $p cat /etc/shadow
	refuse "$p : ne monte rien" $B $p mount -t tmpfs x /tmp
	refuse "$p : ne change pas de racine" $B $p chroot / true
	refuse "$p : n'arrete aucun processus" $B $p sh -c 'kill -0 1'
	refuse "$p : aucune connexion TCP" $B $p nc -w 1 127.0.0.1 22
	[ ! -b /dev/sda ] || refuse "$p : ne lit pas le disque brut" $B $p dd if=/dev/sda of=/dev/null bs=512 count=1
done
refuse "heure : aucune prise vers les autres services" $B heure wpa_cli -p /run/wpa status
refuse "reseau : ne regle pas l'heure" $B reseau date -s 2030-01-01
refuse "journal : ne regle pas l'heure" $B journal date -s 2030-01-01
refuse "heure : ne touche pas aux cartes" $B heure ip link add essai0 type dummy
permis "heure : regle l'heure" $B heure date -s "@$(date +%s)"
if $B reseau ip link add essai0 type dummy 2>/dev/null; then ip link del essai0; fi
permis "reseau : ecrit les serveurs de noms" $B reseau sh -c ': >> /etc/resolv.conf'
rm -f $T; exit $R

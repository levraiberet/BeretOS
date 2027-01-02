#!/bin/sh
# Part de chaque fonction, apres VARIANTE=profil BANC_PROFIL=1 : parts.sh <dossier des resultats> [combien]
# Temps propre de la fonction (la plus profonde quand elle est integree) ; "libc<-f" : memcpy et co, appeles par f.
D=$1 N=${2:-10}
for p in "$D"/*.prof; do
	t=$(wc -l < "$p"); [ "$t" -gt 0 ] || continue
	echo "== $(basename "$p" .prof) : $t echantillons"
	{ grep '^0x' "$p" | addr2line -a -f -i -e "$D/banc" | awk '/^0x/{g=1;next} g==1{print;g=0}'
	  grep '^lib ' "$p" | awk '{print $2}' > "$D/.lib"
	  grep '^lib ' "$p" | awk '{print $3}' | addr2line -a -f -i -e "$D/banc" | awk '/^0x/{g=1;next} g==1{print;g=0}' | paste -d' ' "$D/.lib" - | sed 's/ /<-/'
	} | sort | uniq -c | sort -rn | head -"$N" | awk -v t="$t" '{printf "  %5.1f %%  %s\n", 100*$1/t, $2}'
	rm -f "$D/.lib"
done

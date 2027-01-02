#!/bin/sh
# Essai de beretos-flamme cpu et reveils, en root sous Linux (quelques secondes, un coeur).
# usage : essai.sh <beretos-flamme> <occupe compile> [dossier de travail]
F=$1 O=$2 D=${3:-/tmp} ko=0
ok() { if eval "$2" > /dev/null 2>&1; then echo "OK    $1"; else echo "ECHEC $1"; ko=1; fi; }
nice -n 19 "$O" & p=$!
sleep 1
"$F" cpu -p $p -t 2 > "$D/plie.txt" 2>/dev/null
"$F" cpu -p $p -t 1 "$D/cpu.svg" 2>/dev/null
"$F" reveils -t 2 > "$D/reveils.txt" 2>/dev/null
kill $p 2>/dev/null
ok "cpu : la fonction du programme est nommee" 'grep -q "main;boucle_connue" "$D/plie.txt"'
ok "cpu : texte plie (pile espace nombre)" '! grep -qvE "^[^ ].* [0-9]+$" "$D/plie.txt"'
ok "cpu : SVG complet" 'head -c 4 "$D/cpu.svg" | grep -q "<svg" && tail -n 1 "$D/cpu.svg" | grep -q "</svg>"'
ok "reveils : resume, taches et interruptions" 'grep -q "^Over " "$D/reveils.txt" && grep -q "^tasks" "$D/reveils.txt" && grep -q "^interrupts" "$D/reveils.txt"'
ok "option inconnue refusee" '"$F" cpu -x; [ $? = 2 ]'
rm -f "$D/plie.txt" "$D/cpu.svg" "$D/reveils.txt"
exit $ko

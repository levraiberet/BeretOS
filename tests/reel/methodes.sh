#!/bin/bash
# chaque methode de calcul de stress-ng, 4 processus ; annonces par UDP vers le PC (ecoute.py), demarrage normal
P=169.254.59.240; U=/data/banc/u; for d in proc sys dev dev/shm tmp; do mount --bind /$d $U/$d; done
dit() { echo "$*" > /dev/udp/$P/6666; echo "$*" >> /data/banc/resultats/methodes.txt; }
(dmesg -w | while read -r l; do echo "NOYAU $l" > /dev/udp/$P/6666; done) &
M=$(chroot $U stress-ng --cpu-method which 2>&1 | sed 's/.*://' | tr -s ' ' '\n' | grep -v '^all$'); dit "METHODES $(echo $M | wc -w) : $(echo $M | head -c 900)"
for m in $M; do dit "METHODE $m"; sleep 0.1; chroot $U stress-ng --cpu 4 --cpu-method $m -t 1 > /dev/null 2>&1 || dit "code $?"; done
dit "METHODES FINI"

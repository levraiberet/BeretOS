#!/bin/sh
# Dans la VM (deploy/essai-vm.sh, LOGICIELS=... SUITE=...) : systeme depose sur le disque, swap qui grandit puis se retire.
ok() { if eval "$2"; then echo "OK   $1"; else echo "RATE $1"; fi; }
# Emulateur sans AVX : gardien et beretos-flamme compiles pour x86-64-v2, poses a cote de ce script
for b in gardien beretos-flamme; do [ -x /tmp/essai/$b ] && mount --bind /tmp/essai/$b "$(command -v $b)"; done
i=0; while ! pgrep -f "gardien garde" > /dev/null && [ $i -lt 40 ]; do sleep 1; i=$((i + 1)); done; sleep 2
ok "gardien en marche" 'pgrep -f "gardien garde" > /dev/null'
i=0; while [ -e /usr.sqsh ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
ok "systeme sur le disque" '[ ! -e /usr.sqsh ] && grep -q /data/beretos/systeme/ /sys/block/loop0/loop/backing_file'
ok "fichiers du systeme lisibles apres vidage du cache" 'echo 3 > /proc/sys/vm/drop_caches; podman --version > /dev/null && find /usr -type f -size -200k | head -400 | xargs cat > /dev/null'
ok "coussin de swap seul" '[ "$(grep -c zram /proc/swaps)" = 1 ]'
free -m | head -2; dmesg | grep -i "io tlb"; beretos-flamme memoire | head -30
grep -n 'RAM\|Kernel' /proc/iomem; grep memmap /proc/vmstat; dmesg | grep -i 'hash table\|TLB'; sort -k3 -n /proc/slabinfo | tail -4;  cat /proc/pressure/memory
# 1,7 fois la memoire, en donnees qui se compressent a moitie : un tmpfs, que le noyau doit envoyer en swap
m=$(awk '/^MemTotal/ {print int($2 / 1024)}' /proc/meminfo)
mkdir -p /tmp/gros; mount -t tmpfs -o size=300% gros /tmp/gros
dd if=/dev/urandom bs=2048 count=8192 of=/tmp/alea 2>/dev/null
dd if=/dev/zero bs=1M count=16 of=/tmp/zero 2>/dev/null
( i=0; while [ $i -lt $((m * 13 / 10 / 32)) ]; do cat /tmp/alea /tmp/zero > /tmp/gros/$i || exit 1; i=$((i + 1)); done; echo fini > /tmp/rempli ) & P=$!
i=0; while [ $i -lt 90 ] && [ ! -e /run/beretos/swap-plus/n ]; do sleep 1; i=$((i + 1)); done
ok "swap agrandi sous la pression ($i s)" '[ -e /run/beretos/swap-plus/n ]'; cat /proc/swaps
i=0; while [ $i -lt 60 ] && kill -0 $P 2>/dev/null; do sleep 1; i=$((i + 1)); done
ok "tout a ete ecrit" '[ -e /tmp/rempli ]'; free -m; cat /proc/swaps /proc/pressure/memory
kill $P 2>/dev/null; umount -l /tmp/gros; sleep 4
ok "swap retire une fois la memoire revenue" '/usr/lib/beretos/swap.sh moins; [ ! -e /run/beretos/swap-plus ] && [ "$(grep -c zram /proc/swaps)" = 1 ]'
cat /proc/swaps; dmesg | grep -iE "beretos: (memoire|systeme)|oom|killed" | tail

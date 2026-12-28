#!/bin/bash
# rejoue l'etape qui fige, en trois morceaux ; chaque debut est annonce au noyau (netconsole)
U=/data/banc/u; for d in proc sys dev dev/shm tmp; do mount --bind /$d $U/$d; done
dit() { echo "ESSAI $1 limite=$(cat /sys/class/powercap/intel-rapl:0/constraint_0_power_limit_uw) T=$(sort -n /sys/class/thermal/thermal_zone*/temp | tail -1)" > /dev/kmsg; sleep 1; }
( while sleep 1; do echo "vie $(sort -n /sys/class/thermal/thermal_zone*/temp | tail -1)" > /dev/kmsg; done ) &
dit latence; chroot $U cyclictest -q -m -p 80 -t4 -i 1000 -D 12 > /tmp/l1; dit "latence ok"
dit charge; chroot $U stress-ng --cpu 4 -t 15 > /dev/null 2>&1; dit "charge ok"
dit deux; chroot $U stress-ng --cpu 4 -t 14 > /dev/null 2>&1 & sleep 1.5; chroot $U cyclictest -q -m -p 80 -t4 -i 1000 -D 12 > /tmp/l2; dit "deux ok"; kill %1

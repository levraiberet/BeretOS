#!/bin/bash
# « dither » fige le mini PC : on part des reglages les plus doux vers les plus durs, le dernier annonce est celui qui fige
P=169.254.59.240; U=/data/banc/u; for d in proc sys dev dev/shm tmp; do mount --bind /$d $U/$d; done
R=/sys/class/powercap/intel-rapl:0; S=/sys/devices/system/cpu/intel_pstate
dit() { echo "$*" > /dev/udp/$P/6666; echo "$*" >> /data/banc/resultats/dither.txt; }
(dmesg -w | while read -r l; do echo "NOYAU $l" > /dev/udp/$P/6666; done) &
d() { dit "ESSAI $1"; sleep 0.3; shift; chroot $U "$@" --cpu-method dither -t 6 > /dev/null 2>&1; dit "  passe, T=$(sort -n /sys/class/thermal/thermal_zone*/temp | tail -1)"; }
dit "microcode $(grep -m1 microcode /proc/cpuinfo) limites $(cat $R/constraint_?_power_limit_uw | tr '\n' ' ')"
echo 1 > $S/no_turbo
d "1 : un seul programme, sans turbo" stress-ng --cpu 1
d "2 : quatre programmes, sans turbo" stress-ng --cpu 4
echo 0 > $S/no_turbo
d "3 : un seul programme, turbo" stress-ng --cpu 1
d "4 : deux programmes sur deux coeurs, turbo" taskset -c 0,1 stress-ng --cpu 2
d "5 : deux programmes sur le meme coeur, turbo" taskset -c 0,2 stress-ng --cpu 2
kill $(pgrep -f thermal.sh); echo 28000000 > $R/constraint_0_power_limit_uw; echo 35000000 > $R/constraint_1_power_limit_uw; echo 27983872 > $R/constraint_0_time_window_us
d "6 : quatre programmes, limites de puissance du BIOS" stress-ng --cpu 4
dit "FINI (relancer le reglage BeretOS normal pour l'essai 7)"

#!/bin/bash
# tient-il 5 min TURBOutes sur le calcul qui le figeait, puis 3 minutes de tous les calculs melanges ?
P=169.254.59.240; U=/data/banc/u; R=/data/banc/resultats/tenue-turbo.txt; for d in proc sys dev dev/shm tmp; do mount --bind /$d $U/$d; done
dit() { echo "$*" > /dev/udp/$P/6666; echo "$(date +%T) $*" >> $R; sync; }
: > $R; dit "microcode $(grep -m1 microcode /proc/cpuinfo | cut -d: -f2) version $(cat /etc/beretos-version) no_turbo=$(cat /sys/devices/system/cpu/intel_pstate/no_turbo)"
suivi() { while sleep 20; do dit "  $(cat /sys/devices/system/cpu/cpu*/cpufreq/scaling_cur_freq | sort -n | tail -1) kHz T=$(sort -n /sys/class/thermal/thermal_zone*/temp | tail -1)"; done; }
suivi & s=$!
chroot $U stress-ng --cpu 4 --cpu-method dither -t 300 > /dev/null 2>&1; dit "DITHER 5 min TURBO : code $?"
chroot $U stress-ng --cpu 4 -t 180 > /dev/null 2>&1; dit "TOUS 3 min : code $?"; kill $s
for d in tmp dev/shm dev sys proc; do umount $U/$d; done; dit "TENU"

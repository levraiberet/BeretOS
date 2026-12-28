#!/bin/bash
# cherche la vitesse maximale stable avec dither x4 : on monte par paliers ; le dernier palier annonce est celui qui fige
P=169.254.59.240; U=/data/banc/u; for d in proc sys dev dev/shm tmp; do mount --bind /$d $U/$d; done
S=/sys/devices/system/cpu
dit() { echo "$*" > /dev/udp/$P/6666; echo "$(date +%T) $*" >> /data/banc/resultats/plafond.txt; sync; }
dit "max=$(cat $S/cpu0/cpufreq/cpuinfo_max_freq) base=$(cat $S/cpu0/cpufreq/base_frequency 2>/dev/null) turbo_pct=$(cat $S/intel_pstate/turbo_pct)"
for k in 3500000 3600000 3700000 3800000 3900000 4000000; do
	for f in $S/cpu[0-3]/cpufreq/scaling_max_freq; do echo $k > $f; done
	dit "PALIER $k"
	for r in 1 2; do chroot $U stress-ng --cpu 4 --cpu-method dither -t 9 > /dev/null 2>&1 & sleep 7
	dit "  reel $(cat $S/cpu*/cpufreq/scaling_cur_freq | sort -n | tail -1) kHz, T=$(sort -n /sys/class/thermal/thermal_zone*/temp | tail -1), limite $(cat /sys/class/powercap/intel-rapl:0/constraint_0_power_limit_uw)"; wait; sleep 1; done
	dit "  passe"
done
dit FINI

#!/bin/bash
# lance sous Ubuntu a la place de tout.sh : le calcul qui fige BeretOS, isole, turbo actif ; chaque ligne est ecrite sur le disque
R=/banc/ubuntu-dither.txt; : > $R; P=/sys/class/powercap/intel-rapl:0; S=/sys/devices/system/cpu
echo 28000000 > $P/constraint_0_power_limit_uw; echo 35000000 > $P/constraint_1_power_limit_uw; echo 27983872 > $P/constraint_0_time_window_us
dit() { echo "$(date +%T) $*" >> $R; sync $R; }
dit "$(uname -r) no_turbo=$(cat $S/intel_pstate/no_turbo) max=$(cat $S/intel_pstate/max_perf_pct) mode=$(cat $S/intel_pstate/status) epp=$(cat $S/cpu0/cpufreq/energy_performance_preference) gov=$(cat $S/cpu0/cpufreq/scaling_governor) clock=$(cat $S/../clocksource/clocksource0/current_clocksource)"
suivi() { for _ in $(seq $1); do sleep 1; dit "  $(cat $S/cpu*/cpufreq/scaling_cur_freq | sort -n | tail -1) kHz T=$(sort -n /sys/class/thermal/thermal_zone*/temp | tail -1)"; done; }
sleep 10; for n in 1 2 3; do dit "ESSAI $n : quatre dither, turbo, 15 s"; stress-ng --cpu 4 --cpu-method dither -t 15 > /dev/null 2>&1 & suivi 15; wait; dit "passe"; sleep 5; done
/banc/sysc >> $R 2>&1; dit FINI; sync

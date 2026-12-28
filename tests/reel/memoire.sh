#!/bin/bash
# verifie la memoire a vitesse reduite (2 GHz) : un seul programme, ecrit et relit 13 Go avec plusieurs motifs
P=169.254.59.240; U=/data/banc/u; R=/data/banc/resultats/memoire.txt; for d in proc sys dev dev/shm tmp; do mount --bind /$d $U/$d; done
dit() { echo "$*" > /dev/udp/$P/6666; echo "$(date +%T) $*" >> $R; sync; }
for f in /sys/devices/system/cpu/cpu[0-3]/cpufreq/scaling_max_freq; do echo 2000000 > $f; done
(dmesg -w | while read -r l; do echo "NOYAU $l" > /dev/udp/$P/6666; done) &
dit "MEMOIRE $(cat /sys/class/dmi/id/bios_version) $(chroot $U dmidecode -t 17 2>/dev/null | grep -E 'Size|Speed|Part|Manuf|Locator' | tr -s ' \t\n' ' ')"
for m in walk-0d walk-1a rand-set moving-inversion modulo-x prime-incdec galpat-0 incdec; do
	o=$(chroot $U stress-ng --vm 1 --vm-bytes 13G --vm-keep --vm-method $m --verify -t 60 2>&1); dit "  $m code $? $(echo "$o" | grep -iE 'fail|error' | head -2 | tr '\n' ' ')"; done; dit "MEMOIRE FINI"

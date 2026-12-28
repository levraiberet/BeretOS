#!/bin/sh
# diag.sh <mac du PC> : relance BeretOS (kexec) avec netconsole vers le PC et arret sur blocage
set -e; U=/data/banc/u
for d in proc sys dev; do mount --bind /$d $U/$d; done
chroot $U /sbin/kexec -c -l /banc/k.bzImage --initrd=/banc/k.initrd --command-line="console=tty0 panic=10 ignore_loglevel softlockup_panic=1 netconsole=6665@169.254.77.2/eth0,6666@169.254.59.240/$1"
umount $U/dev; w=$(pidof watchdog) && { kill $(awk '{print $4}' /proc/${w%% *}/stat); kill $w; sleep 1; }; cat /sys/class/watchdog/watchdog0/state /sys/kernel/kexec_loaded
(sleep 2; sync; echo s > /proc/sysrq-trigger; echo u > /proc/sysrq-trigger; sleep 2; chroot $U /sbin/kexec -e -x) < /dev/null > /dev/null 2>&1 &

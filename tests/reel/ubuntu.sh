#!/bin/sh
# ubuntu.sh : demarre l'Ubuntu de /data/banc/u avec son propre noyau (kexec) ; il se mesure puis redemarre sur BeretOS
set -e; U=/data/banc/u; I=/data/banc/i; K=$(ls $U/lib/modules | tail -1)
cp /data/banc/s/bench.sh /data/banc/s/repos.sh $U/banc/; rm -f $U/banc/ubuntu*.txt
cat > $U/banc/tout.sh <<'X'
#!/bin/bash
E=/sys/class/powercap/intel-rapl:0 # limites d'origine du BIOS, que BeretOS avait changees et que kexec conserve
echo 28000000 > $E/constraint_0_power_limit_uw; echo 35000000 > $E/constraint_1_power_limit_uw; echo 27983872 > $E/constraint_0_time_window_us
until systemd-analyze > /banc/demarrage.txt 2>&1; do sleep 1; [ $SECONDS -lt 90 ] || break; done
systemd-analyze blame | head -8 >> /banc/demarrage.txt; systemctl --failed --no-legend >> /banc/demarrage.txt
echo "demarrage_s $(sed -n 's/.*= *//p' /banc/demarrage.txt | head -1)" > /banc/ubuntu-repos.txt
podman load -q -i /banc/alpine.tar > /dev/null; sync
sh /banc/repos.sh /banc/ubuntu-repos.txt podman
bash /banc/bench.sh ubuntu; dmesg > /banc/ubuntu.dmesg; echo FINI >> /banc/ubuntu.txt; sync
X
cat > $U/etc/systemd/system/banc.service <<'X'
[Unit]
After=multi-user.target
[Service]
Type=exec
ExecStart=/bin/bash /banc/tout.sh
ExecStopPost=/bin/systemctl --no-block reboot
TimeoutStartSec=infinity
RuntimeMaxSec=2400
X
[ "$2" != dither ] || { cp /data/banc/s/ubuntu-dither.sh $U/banc/tout.sh; rm -f $U/banc/ubuntu-dither.txt; }
mkdir -p $U/etc/systemd/system/timers.target.wants
printf '[Timer]\nOnBootSec=1s\nUnit=banc.service\n' > $U/etc/systemd/system/banc.timer
ln -sf ../banc.timer $U/etc/systemd/system/timers.target.wants/banc.timer
echo ubuntu > $U/etc/hostname; : > $U/etc/fstab; [ -s $U/etc/machine-id ] || echo 0123456789abcdef0123456789abcdef > $U/etc/machine-id
rm -rf $I; mkdir -p $I/bin $I/m $I/proc $I/sys $I/dev $I/r; cp $U/bin/busybox $I/bin/busybox
n=10; for m in $(chroot $U /sbin/modprobe -S $K --show-depends ahci | awk '/^insmod/{print $2}'); do chroot $U zstd -dqc $m > $I/$n.ko; n=$((n+1)); done; ls $I
cat > $I/init <<'X'
#!/bin/busybox sh
B=/bin/busybox
$B mount -t proc proc /proc; $B mount -t sysfs sys /sys; $B mount -t devtmpfs dev /dev
($B sleep 2700; echo 1 > /proc/sys/kernel/sysrq; echo b > /proc/sysrq-trigger) &
for k in /*.ko; do $B insmod $k; done
i=0; until [ -b /dev/sda2 ]; do $B sleep 0.05; i=$((i+1)); [ $i -lt 400 ] || $B reboot -f; done
$B mount -t ext4 /dev/sda2 /m || $B reboot -f
$B mount --bind /m/banc/u /r || $B reboot -f
$B mount --move /dev /r/dev; $B umount /sys; 
exec $B switch_root /r /sbin/init
X
# le chien de garde ecrit par /proc : il garde le sien, celui de l'initramfs
chmod +x $I/init; (cd $I; find . | $U/bin/busybox cpio -o -H newc 2>/dev/null) > $U/banc/initrd
[ "$1" = va ] || { ls -la $U/banc; exit 0; }
mount --bind /proc $U/proc; mount --bind /sys $U/sys; mount --bind /dev $U/dev
chroot $U /sbin/kexec -c -l /boot/vmlinuz-$K --initrd=/banc/initrd --command-line="quiet panic=10 oops=panic"
umount $U/dev # /sys et /proc restent : kexec -e les lit
w=$(pidof watchdog) && { kill $(awk "{print \$4}" /proc/${w%% *}/stat); kill $w; sleep 1; }; echo "chien de garde : $(cat /sys/class/watchdog/watchdog0/state)"
echo "charge : $(cat /sys/kernel/kexec_loaded)"
(sleep 2; sync; echo s > /proc/sysrq-trigger; sleep 1; cp $U/sbin/kexec /tmp/kx 2>/dev/null; sync; echo u > /proc/sysrq-trigger; sleep 2; chroot $U /sbin/kexec -e -x) < /dev/null > /dev/null 2>&1 &

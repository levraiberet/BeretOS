#!/bin/sh
# zram et gouverneur CPU.
. /usr/lib/beretos/common.sh
modprobe -q zram
if [ -e /sys/block/zram0/disksize ]; then
	# Vide, un zram de 8 Go coute 44 Mo de tables. On garde un coussin de 512 Mo (3 Mo) ; gardien ajoute le reste quand
	# la memoire manque pour de bon (swap.sh).
	echo lz4 > /sys/block/zram0/comp_algorithm 2>/dev/null
	echo 512M > /sys/block/zram0/disksize && mkswap /dev/zram0 >/dev/null && swapon -p 100 /dev/zram0
fi
# Attentes internes du noyau raccourcies : creer et detruire un conteneur en enchaine plusieurs (78 -> 54 ms, reseau 264 -> 184).
echo 1 > /sys/kernel/rcu_expedited 2>/dev/null
# Liaison SATA en veille entre deux acces : 0,3 W de moins au repos, debit identique.
for p in /sys/class/scsi_host/host*/link_power_management_policy; do
	[ -w "$p" ] && echo med_power_with_dipm > "$p"
done
# Son : charge une fois le bureau affiche. Le bureau regle la sortie, le volume et les droits.
( wait_file /run/beretos/storage.ready
  [ "$(option son oui)" = oui ] && { modprobe -q snd_hda_intel power_save=1; modprobe -q snd_usb_audio; modprobe -q snd_aloop pcm_substreams=1; } ) &
# Ordonnanceur d'E/S : mq-deadline sur SSD, bfq sur disque a plateaux.
i=0
while [ ! -e /run/beretos/storage.ready ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
for q in /sys/block/sd*/queue; do
	[ -w "$q/scheduler" ] || continue
	if [ "$(cat $q/rotational)" = 0 ]; then s=mq-deadline; else s=bfq; fi
	echo $s > "$q/scheduler" 2>/dev/null
done
# powersave + EPP balance_performance : en "performance", un petit boitier chauffe
# meme au repos. beretos-options gov performance pour changer.
gov=$(option gov powersave)
for f in /sys/devices/system/cpu/cpu[0-9]*/cpufreq/scaling_governor; do
	[ -w "$f" ] && echo "$gov" > "$f"
done
if [ "$gov" = powersave ]; then
	for f in /sys/devices/system/cpu/cpu[0-9]*/cpufreq/energy_performance_preference; do
		[ -w "$f" ] && echo balance_performance > "$f"
	done
fi
# Programmes Windows reconnus par le noyau.
/usr/lib/beretos/exe.sh "$(option exe oui)"
# Firefox pret en RAM, deja decompresse : une fois le demarrage fini, en priorite minimale. Le noyau reprend
# cette memoire des qu'un programme en a besoin. beretos-options precharge non pour s'en passer.
if [ "$(option precharge oui)" != non ] && [ ! -e /data/beretos/affichage-coupe ] && [ -s /data/logiciels/logiciels.sqsh ] &&
	[ "$(awk '/^MemAvailable/ {print $2}' /proc/meminfo)" -gt 4000000 ]; then
	sleep 4
	# un quart de coeur au plus : la lecture dure un peu plus longtemps, sans pointe de chaleur
	cg=/sys/fs/cgroup/precharge
	echo +cpu > /sys/fs/cgroup/cgroup.subtree_control 2>/dev/null
	mkdir -p $cg && echo "25000 100000" > $cg/cpu.max && echo $$ > $cg/cgroup.procs
	nice -n 19 ionice -c 3 atelier sh -c 'cd /usr/lib/firefox-esr && { find . -type f; ldd ./libxul.so ./firefox-esr | sed -n "s/.*=> \(\/[^ ]*\) .*/\1/p" | sort -u; } | xargs cat > /dev/null' 2>/dev/null
	log "Firefox precharge en memoire"
fi

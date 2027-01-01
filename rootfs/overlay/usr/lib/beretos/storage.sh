#!/bin/sh
# Stockage des conteneurs : tmpfs par defaut, BERETOS_DATA si presente.
# Ne formate JAMAIS rien.
. /usr/lib/beretos/common.sh

find_label() { blkid 2>/dev/null | awk -F: -v l="LABEL=\"$1\"" 'index($0, " " l) {print $1; exit}'; }

disks() { ls /sys/block | grep -E '^(sd|nvme|vd)'; }

# Laisser le temps aux disques d'apparaitre (sondage SATA asynchrone).
i=0 seen=0
while [ $i -lt 40 ]; do
	[ -n "$(find_label BERETOS_DATA)" ] && break
	if [ -n "$(disks)" ]; then seen=$((seen + 1)); [ $seen -ge 15 ] && break; fi
	sleep 0.1; i=$((i + 1))
done

mount_label() { # mount_label etiquette dossier
	dev=$(find_label "$1")
	[ -n "$dev" ] || return 1
	e2fsck -p "$dev" >>/var/log/fsck.log 2>&1
	mkdir -p "$2"
	mount -t ext4 -o noatime "$dev" "$2" || { log "montage de $1 ($dev) impossible"; return 1; }
	log "$1 montee sur $2 ($dev)"
}

mkdir -p /var/lib/containers
if mount_label BERETOS_DATA /data; then
	mkdir -p /data/containers /data/tmp /data/beretos
	chmod 700 /data/beretos
	chmod 1777 /data/tmp
	mount --bind /data/containers /var/lib/containers
	mount --bind /data/tmp /var/tmp
	# Dossier personnel garde d'un demarrage a l'autre.
	mkdir -p /data/perso && chmod 700 /data/perso && mount --bind /data/perso /root
	echo disque > /run/beretos/storage
	# Base de Podman en memoire : un lancement coute 70 ms au lieu de 225. beretos-options base disque pour s'en passer.
	[ "$(option base memoire)" = disque ] || gardien restaurer 2>/var/log/gardien.log || log "base de Podman gardee sur le disque"
else
	size=$(cmdline_opt containers_size)
	mount -t tmpfs -o "size=${size:-50%},mode=0755,nodev" containers /var/lib/containers
	echo tmpfs > /run/beretos/storage
fi
mount_label BERETOS_BULK /mnt/bulk

# Le systeme quitte la memoire pour le disque interne (48 Mo). beretos-options image memoire pour survivre a un disque qui lache.
deposer() {
	[ "$(cat /run/beretos/storage)" = disque ] && [ "$(option image disque)" = disque ] && [ -f /usr.sqsh ] || return
	p=$(readlink -f "/sys/class/block/$(awk '$2 == "/data" {sub("/dev/", "", $1); print $1; exit}' /proc/mounts)")
	case $p in */usb* | */mmc* | '') return ;; esac
	mkdir -p /data/beretos/systeme
	f=/data/beretos/systeme/$(cat /etc/beretos-version).sqsh
	nice -n 19 gardien image "$f" 2>>/var/log/gardien.log || return
	for v in /data/beretos/systeme/*; do [ "$v" = "$f" ] || rm -f "$v"; done
	log "systeme sur le disque : memoire rendue"
}
( sleep 3; deposer ) &

# TRIM periodique des SSD (preferable a l'option discard au montage).
for m in /data /mnt/bulk; do
	mountpoint -q $m && supervise "fstrim-${m##*/}" sh -c "sleep 300; while :; do fstrim -v $m; sleep 86400; done"
done
mount -o rshared none /var/lib/containers
mkdir -p /run/podman && ln -sf podman/podman.sock /run/docker.sock # l'API Docker, ouverte par gardien
touch /run/beretos/storage.ready

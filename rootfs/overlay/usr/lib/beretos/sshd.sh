#!/bin/sh
# Cle d'hote conservee sur BERETOS_DATA quand elle existe.
. /usr/lib/beretos/common.sh
wait_file /run/beretos/storage.ready
if [ "$(cat /run/beretos/storage)" = disque ]; then dir=/data/beretos/ssh; else dir=/run/beretos/ssh; fi
mkdir -p "$dir"; chmod 700 "$dir"
key=$dir/ssh_host_ed25519_key
if ! ssh-keygen -y -f "$key" >/dev/null 2>&1; then
	rm -f -- "${key:?}" "${key:?}.pub"
	ssh-keygen -q -t ed25519 -N '' -f "$key"
	sync
fi
# Cles publiques posees par l'utilisateur sur la cle USB ou la partition d'amorcage (fichier authorized_keys).
if [ ! -s /etc/ssh/authorized_keys ] && [ ! -s /data/beretos/authorized_keys ]; then
	for p in $(blkid | awk -F: '/LABEL="BERETOS_(EFI|USB)"/ {print $1}'); do
		mkdir -p /run/beretos/usb && mount -t vfat -o ro "$p" /run/beretos/usb 2>/dev/null || continue
		grep '^ssh-' /run/beretos/usb/authorized_keys > /run/beretos/authorized_keys 2>/dev/null
		umount /run/beretos/usb
		[ ! -s /run/beretos/authorized_keys ] || break
	done
fi
mkdir -p /var/empty
supervise sshd /usr/sbin/sshd -D -e -h "$key"

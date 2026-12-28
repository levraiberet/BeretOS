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
mkdir -p /var/empty
supervise sshd /usr/sbin/sshd -D -e -h "$key"

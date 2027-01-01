#!/bin/bash
# essai-boutique-reel.sh <commande de magasin>... : le VRAI script (telechargements compris), sur un PC Linux x86-64.
# Les racines installees vont en memoire (MAG, /dev/shm) : rien sur le disque. La racine d'essai doit avoir apk
# (apk.static en /usr/sbin/apk), ses cles, ses depots et les certificats. TRACE=fichier : strace des montages.
set -u
SDK=${HOME:?}/beretos/bureau/sdk${ESPACE:+-$ESPACE} MAG=${MAG:-/dev/shm/essai-boutique${ESPACE:+-$ESPACE}}
R=$(dirname "$(realpath "$0")")/../atelier/racine/usr/local
mkdir -p "$MAG" "$SDK/data/magasin" "$SDK/usr/local/bin" "$SDK/usr/local/share"
rm -rf -- "${SDK:?}/usr/local/share/magasin"
cp -r "$R/share/magasin" "$SDK/usr/local/share/"
cp "$R/bin/magasin" "$SDK/usr/local/bin/"
[ -e "$SDK/etc/resolv.conf" ] || : > "$SDK/etc/resolv.conf"
# Sans vrai root, chown echoue : la racine Debian charge ce paravent (il n'existe que pour l'essai).
[ -e "$MAG/chown.so" ] || printf 'int chown(){return 0;}int lchown(){return 0;}int fchown(){return 0;}int fchownat(){return 0;}\n' |
	unshare -Ur chroot "$SDK" gcc -shared -fPIC -x c -o /tmp/essai-chown.so - && { [ -e "$MAG/chown.so" ] || cp "$SDK/tmp/essai-chown.so" "$MAG/chown.so"; }
# La racine d'essai doit etre un point de montage, comme /atelier apres pivot_root : sinon apk ne peut pas rendre
# prive "/" avant ses scripts et ils sortent tous en 127 ("unshare: Invalid argument").
${TRACE:+strace -f -qq -e trace=unshare,mount,chroot,execve -o "$TRACE"} unshare -Urm --map-root-user sh -c '
	S=$1; shift
	mount --rbind "$S" "$S"
	mount --rbind /proc "$S/proc"; mount --rbind /dev "$S/dev"; mount --bind "$1" "$S/data/magasin"; mkdir -p "$1/maison" "$S/data/maison"; mount --bind "$1/maison" "$S/data/maison"; shift
	mount --bind /etc/resolv.conf "$S/etc/resolv.conf"
	for a in "$@"; do
		echo "=== magasin $a"; t=$(date +%s)
		chroot "$S" /usr/bin/env PATH=/usr/sbin:/usr/bin:/sbin:/bin MAGASIN_ESSAI=/data/magasin/chown.so sh /usr/local/bin/magasin $a 2>&1 | tail -4
		echo "duree $(($(date +%s) - t)) s"
	done
	# Sans root, le lancement passe par unshare --map-user, que busybox ne sait pas : util-linux est ajoute a la racine.
	[ ! -e "$S/data/magasin/alpine/.pret" ] || chroot "$S" /usr/sbin/apk --root /data/magasin/alpine --keys-dir /etc/apk/keys --repositories-file /etc/apk/repositories --cache-dir /data/magasin/cache add util-linux-misc >/dev/null 2>&1 || true' _ "$SDK" "$MAG" "$@"
du -sh "$MAG"/alpine "$MAG"/debian "$MAG"/dotnet 2>/dev/null

#!/bin/sh
# Compile la passerelle (statique, musl) sur un PC Linux x86-64 : « passerelle » (x86-64) dans la racine Alpine de bureau/build.sh,
# et « passerelle32 » (i386, programmes Windows 32 bits) dans une racine Alpine x86 creee ici au premier usage.
# Usage : ESPACE=exe sh build.sh   (VARIANTE=asan pour les essais du chargeur, ARCHS=64 ou 32 pour n'en construire qu'un)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
B=${HOME:?}/beretos/bureau
W=${HOME:?}/beretos/rootfs/work
SDK64=$B/sdk${ESPACE:+-$ESPACE}
SDK32=$B/sdk-i386
OUT=${OUT:-${HOME:?}/beretos/${ESPACE:+espaces/$ESPACE/}out}
ARCHS=${ARCHS:-64 32}
[ -d "$SDK64" ] || { echo "racine de compilation absente : lancer d'abord bureau/build.sh" >&2; exit 1; }
mkdir -p "$OUT"
if [ "${ARCHS#*32}" != "$ARCHS" ] && [ ! -e "$B/sdk-i386.ok" ]; then
	echo "creation de la racine Alpine x86 (une seule fois, environ 350 Mo)"
	A=$W/apk/sbin/apk.static
	T=$B/i386-tmp
	rm -rf -- "${T:?}" "${SDK32:?}"
	mkdir -p "$T/racine" "$T/cles" "$T/dl" "$SDK32"
	# les cles de l'architecture x86 viennent du paquet alpine-keys, lui-meme verifie avec les cles x86_64
	unshare -Ur "$A" --root "$T/racine" --arch x86_64 --keys-dir "$W/mini/etc/apk/keys" --repositories-file "$W/repositories" --cache-dir "$T/dl" --initdb add alpine-keys >/dev/null
	cp "$T"/racine/usr/share/apk/keys/x86/* "$T/cles/"
	unshare -Ur "$A" --root "$SDK32" --arch x86 --keys-dir "$T/cles" --repositories-file "$W/repositories" --cache-dir "$T/dl" --initdb add \
		busybox busybox-binsh wayland-dev wayland-static wayland-protocols libffi-dev build-base linux-headers freetype-dev freetype-static libpng-static zlib-static brotli-static bzip2-static libxkbcommon-dev libxkbcommon-static > "$B/sdk-i386.log" 2>&1
	rm -rf -- "${T:?}"
	touch "$B/sdk-i386.ok"
fi
for bits in $ARCHS; do
	if [ "$bits" = 32 ]; then SDK=$SDK32 NOM=passerelle32 AA=x86; else SDK=$SDK64 NOM=passerelle AA=x86_64; fi
	# en-tetes d'OpenSSL pour passerelle-tls (64 bits seulement), ajoutes une fois a la racine de compilation ;
	# libssl et libcrypto sont deja dans le systeme (wpa_supplicant les utilise)
	if [ "$bits" = 64 ] && [ ! -e "$SDK/usr/include/openssl/ssl.h" ]; then
		unshare -Ur "$W/apk/sbin/apk.static" --root "$SDK" --arch x86_64 --keys-dir "$W/mini/etc/apk/keys" --repositories-file "$W/repositories" add openssl-dev > "$B/openssl.log" 2>&1 || true # apk rend une erreur si un ancien paquet en a laisse une
		[ -e "$SDK/usr/include/openssl/ssl.h" ] || { tail -5 "$B/openssl.log" >&2; exit 1; }
	fi
	D=$SDK/passerelle${ESPACE:+-$ESPACE}
	rm -rf -- "${D:?}"
	mkdir -p "$D" "$SDK/tmp"
	cp -r "$HERE"/*.c "$HERE"/*.h "$HERE"/preload "$HERE"/tls "$HERE"/outils "$D/"
	cp "$HERE"/../bureau/gfx.c "$HERE"/../bureau/gfx_boucles.[ch] "$HERE/../bureau/bureau.h" "$D/"
	cp "$HERE/make.sh" "$D/"
	unshare -Ur --map-root-user env MARCH="${MARCH:-skylake}" VARIANTE="${VARIANTE:-}" chroot "$SDK" /bin/sh "/passerelle${ESPACE:+-$ESPACE}/make.sh"
	cp "$D/passerelle" "$OUT/$NOM"
	[ "$bits" = 32 ] || cp "$D/passerelle-gl" "$D/passerelle-tls" "$OUT/"
	ls -l "$OUT/$NOM"
done

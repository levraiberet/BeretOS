#!/bin/sh
# Compile la passerelle (statique, musl) sur vela-build : « passerelle » (x86-64) dans la racine Alpine de bureau/build.sh,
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
	cp -r "$HERE"/*.c "$HERE"/*.h "$HERE"/preload "$HERE"/tls "$D/"
	cp "$HERE/../bureau/gfx.c" "$HERE/../bureau/bureau.h" "$D/"
	cat > "$D/make.sh" <<'M'
set -e
mkdir -p /tmp
cd "$(dirname "$0")"
X=/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml
wayland-scanner private-code $X xdg-shell-proto.c
wayland-scanner client-header $X xdg-shell-client.h
P=/usr/share/wayland-protocols
for x in unstable/xdg-decoration/xdg-decoration-unstable-v1:xdg-decoration staging/cursor-shape/cursor-shape-v1:cursor-shape stable/tablet/tablet-v2:tablet stable/linux-dmabuf/linux-dmabuf-v1:linux-dmabuf; do
	wayland-scanner private-code $P/${x%%:*}.xml ${x#*:}-proto.c
	wayland-scanner client-header $P/${x%%:*}.xml ${x#*:}-client.h
done
F="-O2 -march=$MARCH" L=-s
case ${VARIANTE:-} in
asan) F="-O1 -g -march=$MARCH -fsanitize=undefined -fno-sanitize-recover=undefined -fsanitize-undefined-trap-on-error" L= ;;
sym) F="-O2 -g -march=$MARCH" L= ;;
esac
F="$F -std=gnu17 -fno-pie -fno-strict-aliasing -Wall -Wextra -Wno-unused-parameter -Wno-misleading-indentation -Wno-format-truncation -Wno-cast-function-type -I/usr/include/freetype2"
# 32 bits : pas d'appel terminal, pour que chaque fonction Windows garde son « ret N » (verifie par essais/pile32.py)
[ "$(gcc -dumpmachine | cut -c1)" = i ] && F="$F -fno-optimize-sibling-calls -D_FILE_OFFSET_BITS=64"
ls *.c | xargs -P 8 -I{} gcc -c $F {}
# chemins de Windows dans le moteur .NET (64 bits) : bibliothèque rangee dans la passerelle, posee au lancement
if [ "$(gcc -dumpmachine | cut -c1)" != i ]; then
	gcc -shared -fPIC -O2 -s -march=$MARCH -Wall -Wextra -o chemins.so preload/chemins.c -ldl
	printf '.section .rodata\n.global chemins_so, chemins_so_fin\nchemins_so: .incbin "chemins.so"\nchemins_so_fin:\n.section .note.GNU-stack,"",@progbits\n' > chemins_bin.S
	gcc -c chemins_bin.S
	# TLS de WinHTTP et WinINet : programme a part, lie a la libssl du systeme, commun aux deux tailles
	gcc -O2 -s -march=$MARCH -Wall -Wextra -Wno-unused-parameter -o passerelle-tls tls/aide.c -lssl -lcrypto -pthread
fi
B="-l:libwayland-client.a -l:libffi.a -l:libfreetype.a -l:libpng16.a -l:libz.a -l:libbz2.a -l:libbrotlidec.a -l:libbrotlicommon.a -l:libxkbcommon.a"
# La 3D (gl*, d3d*) ne sert qu'a la variante dynamique ; la statique n'en garde que les refus (absent3d.c)
gcc -static -no-pie $L -Wl,--eh-frame-hdr -o passerelle $(ls *.o | grep -vE '^(gl|d3d|linux-dmabuf)') $B -lm -pthread
# 64 bits : les memes objets lies en dynamique (seule la libc), pour charger Mesa dans les logiciels du SSD (glbase.c)
[ "$(gcc -dumpmachine | cut -c1)" = i ] || gcc -no-pie $L -Wl,--eh-frame-hdr -o passerelle-gl $(ls *.o | grep -v ^absent3d) $B -lm -pthread
M
	unshare -Ur --map-root-user env MARCH="${MARCH:-skylake}" VARIANTE="${VARIANTE:-}" chroot "$SDK" /bin/sh "/passerelle${ESPACE:+-$ESPACE}/make.sh"
	cp "$D/passerelle" "$OUT/$NOM"
	[ "$bits" = 32 ] || cp "$D/passerelle-gl" "$D/passerelle-tls" "$OUT/"
	ls -l "$OUT/$NOM"
done

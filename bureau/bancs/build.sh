#!/bin/sh
# Bancs du dessin (banc.c). bureau/build.sh doit etre passe avant (protocoles, polices, icones).
# ESPACE=<nom> ; VARIANTE=asan ; OUT=<dossier des resultats> ; SCENARIOS="demarrer video" ; BANC_IMAGES=1 ; BANC_PROFIL=1
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
SDK=${SDK:-${HOME:?}/beretos/bureau/sdk${ESPACE:+-$ESPACE}} V=${VARIANTE:-normal}
OUT=${OUT:-${HOME:?}/beretos/out/bancs-$V} D=bancs-$V
mkdir -p "$OUT" "$SDK/$D"
rm -rf -- "${SDK:?}/$D"; mkdir -p "$SDK/$D"
cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.S "$HERE"/bancs/banc.c "$HERE"/bancs/banc-wl.c "$SDK/$D/"
[ ! -f "$HERE/gfx_boucles.c" ] || cp "$HERE/bancs/essai-boucles.c" "$SDK/$D/"
cp -r "$HERE"/aide "$SDK/$D/"
cat > "$SDK/$D/m.sh" <<'M'
set -e
cd "/$D"
cp -n /src/*-proto.c /src/*.h . 2>/dev/null || true   # protocoles generes par bureau/build.sh ; les sources copiees priment
cp /src/jpeg-aide /src/lecteur-aide .
X=/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml
wayland-scanner client-header $X xdg-shell-c.h
wayland-scanner private-code $X xdg-shell-c.c
gcc -O2 -static -o banc-wl banc-wl.c xdg-shell-c.c -lwayland-client -lffi
F="-O3 -march=$MARCH"
case $V in asan) F="-O1 -g -march=$MARCH -fno-omit-frame-pointer -fsanitize=address,undefined" ;; profil) F="$F -g -fno-omit-frame-pointer" ;; *) F="$F -flto" ;; esac
gcc -c aide-bin.S
ls *.c | grep -v -e '^essai-boucles.c$' -e '^copie.c$' -e '^main.c$' -e '^plat.c$' -e '^banc-wl.c$' -e '^xdg-shell-c.c$' | xargs -P 8 -I{} gcc -c $F -std=gnu17 -Wall -Wextra -Wno-format-truncation -I/usr/include/freetype2 -I/usr/include/libdrm -I/usr/include/libxkbcommon {}
gcc $F -no-pie -rdynamic -o banc *.o -l:libturbojpeg.a -l:libwayland-server.a -l:libffi.a -l:libvterm.a -l:libxkbcommon.a -l:libfreetype.a -l:libpng16.a -l:libz.a -l:libbz2.a -l:libbrotlidec.a -l:libbrotlicommon.a -ldrm -lm -pthread
size banc 2>/dev/null || true
[ ! -f essai-boucles.c ] || { gcc $F -std=gnu17 -Wall -Wextra -o essai-boucles essai-boucles.c gfx_boucles.c; ./essai-boucles 12345; }
M
unshare -Ur --map-root-user env V="$V" D="$D" MARCH="${MARCH:-skylake}" chroot "$SDK" /bin/sh "/$D/m.sh"
# lancement : /proc et /dev de la machine (pseudo-terminaux), /tmp et /data neufs en memoire
rm -rf -- "${SDK:?}/$D/r"; mkdir -p "$SDK/$D/r" "$SDK/proc" "$SDK/dev" "$SDK/tmp" "$SDK/data"
cp "$SDK/src/icones.bin" "$SDK/polices/"
unshare -Urmpf --mount-proc --kill-child --map-root-user sh -ec '
mount --rbind /proc "$1/proc"; mount --rbind /dev "$1/dev"; mount -t tmpfs t "$1/dev/shm"; mount -t tmpfs t "$1/tmp"; mount -t tmpfs t "$1/data"
exec chroot "$1" /usr/bin/env -i PATH=/usr/bin:/bin BUREAU_DATA=/polices BUREAU_WL=/tmp/wayland-0 XDG_RUNTIME_DIR=/tmp WAYLAND_DISPLAY=wayland-0 BUREAU_ICONES=/tmp/icones ASAN_OPTIONS=detect_leaks=0 BANC_IMAGES="$3" BANC_PROFIL="$4" /bin/sh -c "[ -n \"\$BANC_IMAGES\" ] || unset BANC_IMAGES; [ -n \"\$BANC_PROFIL\" ] || unset BANC_PROFIL; exec /$2/banc /$2/r $5"
' _ "$SDK" "$D" "${BANC_IMAGES:-}" "${BANC_PROFIL:-}" "${SCENARIOS:-}"
cp -r "$SDK/$D/r/." "$OUT/"
cp "$SDK/$D/banc" "$SDK/$D/banc-wl" "$OUT/"

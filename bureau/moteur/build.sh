#!/bin/sh
# Le bureau en bibliotheque (beretos.h), depuis les memes sources que le systeme. bureau/build.sh doit etre passe avant.
# Sortie : $OUT/libberetos.a, beretos.h, et essai. VARIANTE=asan : adresses et comportements indefinis verifies.
#   ESSAI="1 2 3" : lance l'essai avec ces graines, en meme temps ; images dans $OUT/images
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
SDK=${SDK:-${HOME:?}/beretos/bureau/sdk} V=${VARIANTE:-normal}
OUT=${OUT:-${HOME:?}/beretos/out/moteur-$V} D=moteur-$V
rm -rf -- "${SDK:?}/$D"; mkdir -p "$SDK/$D/b" "$OUT"
cp -r "$HERE"/*.c "$HERE"/*.h "$HERE/moteur" "$SDK/$D/b/"
cat > "$SDK/$D/m.sh" <<'M'
set -e
cd "/$D/b"
# Remplaces par moteur.c : ce qui parle a la machine (ecran, son, processus, Wayland).
SANS=" dmabuf distant gel gpu job main plat son wayland app_terminal app_lecteur "
F="-O3 -march=$MARCH"; [ "$V" != asan ] || F="-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined"
for f in *.c; do case "$SANS" in *" ${f%.c} "*) ;; *) echo "$f" ;; esac; done > liste; echo moteur/moteur.c >> liste
mkdir o; xargs -P 12 -I{} sh -c 'gcc -c '"$F"' -std=gnu17 -Wall -Wextra -Wno-format-truncation -ffunction-sections -fdata-sections -I/usr/include/freetype2 -o o/$(basename {} .c).o {}' < liste
ar rcs libberetos.a o/*.o
gcc $F -Wall -Wextra -Wl,--gc-sections -o essai moteur/essai.c libberetos.a -l:libturbojpeg.a -l:libfreetype.a -l:libpng16.a -l:libz.a -l:libbz2.a -l:libbrotlidec.a -l:libbrotlicommon.a -lm
mkdir -p images /data/Documents
for g in ${ESSAI:-}; do (BUREAU_DATA=/polices ASAN_OPTIONS=detect_leaks=0 ./essai images $g > e$g 2> err$g; echo "code $?" >> e$g) & done; wait
for g in ${ESSAI:-}; do echo "== graine $g"; cat e$g; grep -m3 -A6 "ERROR\|runtime error" err$g || true; done
M
cp "$SDK/src/icones.bin" "$SDK/polices/"
unshare -Ur --map-root-user env V="$V" D="$D" MARCH="${MARCH:-x86-64-v2}" ESSAI="${ESSAI:-}" chroot "$SDK" /bin/sh "/$D/m.sh"
cp "$SDK/$D/b/libberetos.a" "$HERE/moteur/beretos.h" "$SDK/$D/b/essai" "$OUT/"
[ -z "${ESSAI:-}" ] || cp -r "$SDK/$D/b/images" "$OUT/"
ls -l "$OUT"

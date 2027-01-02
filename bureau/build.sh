#!/bin/sh
# Compile le bureau sur un PC Linux x86-64, dans une racine Alpine (la meme version que BeretOS), sans sudo.
# Sortie : ~/beretos/out/bureau/ (programme, polices reduites au latin, clavier compile).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
B=${HOME:?}/beretos/bureau
W=${HOME:?}/beretos/rootfs/work
OUT=${OUT:-${HOME:?}/beretos/out/bureau}
SDK=$B/sdk
if [ -n "${ESPACE:-}" ]; then # copie a part, pour travailler a plusieurs en meme temps
	OUT=${HOME:?}/beretos/espaces/$ESPACE/out
	[ -d "$B/sdk-$ESPACE" ] || { cp -al "$SDK" "$B/sdk-$ESPACE"; for d in polices src essai tmp; do rm -rf -- "${B:?}/sdk-$ESPACE/$d"; done; cp -r "$SDK/polices" "$B/sdk-$ESPACE/"; mkdir -p "$B/sdk-$ESPACE/tmp" "$B/sdk-$ESPACE/essai"; }
	SDK=$B/sdk-$ESPACE
fi
if [ ! -e "$B/sdk.ok3" ]; then
	mkdir -p "$SDK" "$B/dl"
	unshare -Ur "$W/apk/sbin/apk.static" --root "$SDK" --arch x86_64 --keys-dir "$W/mini/etc/apk/keys" \
		--repositories-file "$W/repositories" --cache-dir "$B/dl" --initdb add \
		wayland-dev wayland-static wayland-protocols libffi-dev build-base linux-headers freetype-dev freetype-static libpng-static zlib-static brotli-static bzip2-static \
		libxkbcommon-dev libxkbcommon-static xkbcli xkeyboard-config libdrm-dev libvterm-dev libvterm-static \
		py3-fonttools py3-brotli font-inter font-jetbrains-mono > "$B/sdk3.log" 2>&1 || true
	touch "$B/sdk.ok3"
fi
rm -rf -- "${SDK:?}/src"
mkdir -p "$SDK/src" "$OUT"
cp -r "$HERE"/*.c "$HERE"/*.h "$HERE"/*.S "$HERE"/aide "$HERE"/icones "$HERE"/icones.py "$HERE"/polices "$SDK/src/"
cat > "$SDK/src/make.sh" <<'M'
set -e
mkdir -p /tmp
cd /src
# libxkbcommon.a a besoin de rien d'autre ; seules libdrm et musl restent partagees.
P=/usr/share/wayland-protocols
for x in stable/xdg-shell/xdg-shell:xdg-shell unstable/xdg-decoration/xdg-decoration-unstable-v1:xdg-decoration staging/cursor-shape/cursor-shape-v1:cursor-shape stable/tablet/tablet-v2:tablet stable/linux-dmabuf/linux-dmabuf-v1:linux-dmabuf stable/viewporter/viewporter:viewporter; do
	wayland-scanner private-code $P/${x%%:*}.xml ${x#*:}-proto.c
	wayland-scanner server-header $P/${x%%:*}.xml ${x#*:}.h
done
# VARIANTE=asan : adresses et comportements indefinis verifies ; VARIANTE=sym : version rapide avec symboles (perf).
F="-O3 -march=$MARCH -flto" L=-s
case ${VARIANTE:-} in
asan) F="-O1 -g -march=$MARCH -fno-omit-frame-pointer -fsanitize=address,undefined" L= ;;
sym) F="-O3 -g -march=$MARCH -flto -fno-omit-frame-pointer" L= ;;
esac
# Aide JPEG (puce Intel), liee a la libva des logiciels du SSD puis rangee dans le bureau ; vide si elle ne se compile pas.
gcc -O2 -s -march=$MARCH -Wall -Wextra -o jpeg-aide aide/jpeg.c -lva -lva-drm || { echo "ATTENTION : bureau sans compression par la puce"; : > jpeg-aide; }
# Aide de lecture (Lecteur multimedia), liee aux bibliotheques FFmpeg et ALSA des logiciels du SSD ; meme principe.
gcc -O2 -s -march=$MARCH -Wall -Wextra -Wno-deprecated-declarations -o lecteur-aide aide/lecteur.c -l:libavformat.so.61 -l:libavcodec.so.61 -l:libavutil.so.59 -l:libswscale.so.8 -l:libswresample.so.5 -lasound || { echo "ATTENTION : bureau sans Lecteur multimedia"; : > lecteur-aide; }
gcc -c aide-bin.S
ls *.c | xargs -P 8 -I{} gcc -c $F -std=gnu17 -Wall -Wextra -Wno-format-truncation -I/usr/include/freetype2 -I/usr/include/libdrm {}
gcc $F $L -o beretos-bureau *.o -l:libturbojpeg.a -l:libwayland-server.a -l:libffi.a -l:libvterm.a -l:libxkbcommon.a -l:libfreetype.a -l:libpng16.a -l:libz.a -l:libbz2.a -l:libbrotlidec.a -l:libbrotlicommon.a -ldrm -lm -pthread
python3 -I icones.py
mkdir -p /polices; cp polices/*.ttf /polices/ # Selawik et Fluent, fabriquees par polices/faire.py
if [ ! -e /polices/v5 ]; then
	mkdir -p /polices
	U="U+20-7E,U+A0-FF,U+152,U+153,U+178,U+3C0,U+2010-2026,U+20AC,U+2190-2193,U+2212,U+221A"
	pyftsubset "$(find /usr/share/fonts -name 'JetBrainsMonoNL-Regular.ttf' -o -name 'JetBrainsMono-Regular.ttf' | head -1)" --unicodes="$U,U+2500-259F,U+25A0-25FF,U+2713,U+2717,U+276F" --output-file=/polices/mono.ttf
	xkbcli compile-keymap --layout fr,us --variant , > /polices/clavier.xkb
	touch /polices/v5
fi
M
if [ ! -e "$SDK/usr/include/va/va.h" ]; then # en-tetes de libva, pour l'aide JPEG
	unshare -Ur "$W/apk/sbin/apk.static" --root "$SDK" --arch x86_64 --keys-dir "$W/mini/etc/apk/keys" --repositories-file "$W/repositories" \
		--cache-dir "$B/dl" add libva-dev >> "$B/sdk3.log" 2>&1 || true
fi
if [ ! -e "$SDK/usr/lib/libturbojpeg.a" ]; then
	unshare -Ur "$W/apk/sbin/apk.static" --root "$SDK" --arch x86_64 --keys-dir "$W/mini/etc/apk/keys" --repositories-file "$W/repositories" \
		--cache-dir "$B/dl" add rsvg-convert libjpeg-turbo-dev libjpeg-turbo-static >> "$B/sdk3.log" 2>&1 || true
fi
if [ ! -e "$SDK/usr/include/libavformat/avformat.h" ]; then # FFmpeg 7 et ALSA pour l'aide de lecture ; de ffmpeg7-dev, les seuls en-tetes
	APK="unshare -Ur $W/apk/sbin/apk.static --root $SDK --arch x86_64 --keys-dir $W/mini/etc/apk/keys --repositories-file $W/repositories --cache-dir $B/dl"
	$APK add ffmpeg7-libavformat ffmpeg7-libavcodec ffmpeg7-libavutil ffmpeg7-libswscale ffmpeg7-libswresample alsa-lib-dev >> "$B/sdk3.log" 2>&1 || true
	mkdir -p "$SDK/tmp"
	$APK fetch -o "$SDK/tmp" ffmpeg7-dev >> "$B/sdk3.log" 2>&1 && tar -xzf "$SDK"/tmp/ffmpeg7-dev-*.apk -C "$SDK" usr/include 2>/dev/null || true
	rm -f "$SDK"/tmp/ffmpeg7-dev-*.apk
fi
unshare -Ur --map-root-user env MARCH="${MARCH:-skylake}" VARIANTE="${VARIANTE:-}" chroot "$SDK" /bin/sh /src/make.sh
cp "$SDK/src/beretos-bureau" "$SDK/src/icones.bin" "$SDK"/polices/*.ttf "$SDK"/polices/*.xkb "$OUT/"
ls -l "$OUT"

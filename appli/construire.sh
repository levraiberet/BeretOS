#!/bin/sh
# Construit appli/BeretOS.exe avec MinGW (gcc et windres dans le PATH), Python et Pillow pour l'icone.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d); trap 'rm -rf -- "${T:?}"' EXIT
/c/Python314/python icone.py
printf '1 ICON "BeretOS.ico"\n' > "$T/r.rc"
windres -I . "$T/r.rc" -O coff -o "$T/r.o"
JPEG=${JPEG:-$HOME/beretos-jpeg} # libjpeg-turbo 3 compilee en statique : dossier contenant include/ et lib/libturbojpeg.a
gcc -O3 -march=x86-64-v2 -I"$JPEG/include" -Wall -Wextra -Wno-format -municode -mwindows -s -static -o "${SORTIE:-BeretOS.exe}" ecran.c "$T/r.o" "$JPEG/lib/libturbojpeg.a" -lws2_32 -lbcrypt -lgdi32 -luser32 -ldwmapi -lshell32 -lole32 -lavrt -luuid
rm -f BeretOS.ico apercu.png.tmp
ls -l "${SORTIE:-BeretOS.exe}"

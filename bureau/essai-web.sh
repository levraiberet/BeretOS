#!/bin/bash
# Banc du navigateur sur un PC Linux x86-64 (voir essai-web.py). Usage : ESPACE=web bash essai-web.sh <dossier resultat> <mesure> [args...]
# Comme essai.sh, mais avec SA copie des logiciels (~/beretos/espaces/$ESPACE/racine) et 4 fils, comme le mini PC.
# RACINE=... et BANC=... pour deux mesures a la fois (copies par liens durs), COEURS=4-7 pour la seconde.
set -eu
E=${ESPACE:-web} SDK=${HOME:?}/beretos/bureau/sdk-${BANC:-${ESPACE:-web}} A=${RACINE:-$HOME/beretos/espaces/${ESPACE:-web}/racine}
OUT=$(realpath -m "$1"); shift
mkdir -p "$OUT" "$SDK/essai" "$SDK/atelier" "$A/essai" "$SDK/proc" "$SDK/sys" "$SDK/dev" "$SDK/root"
cp "$SDK/src/icones.bin" "$SDK/polices/"
rm -rf -- "${SDK:?}"/essai/*
cp "$(dirname "$0")"/essai-web*.py "$SDK/essai/"
cp "$HOME/beretos/v.mp4" "$SDK/essai/v.mp4"
unshare -Urm --map-root-user sh -c 'mount --rbind /proc "$1/proc"; mount --rbind /sys "$1/sys"; mount --rbind /dev "$1/dev"; mount --bind "$2" "$1/atelier"; mount --bind "$1/essai" "$1/atelier/essai"; mount --rbind /proc "$1/atelier/proc"; mount --rbind /dev "$1/atelier/dev"; mount --bind /etc/resolv.conf "$1/atelier/etc/resolv.conf"; mount --bind /etc/hosts "$1/atelier/etc/hosts" 2>/dev/null; mount -t tmpfs t "$1/atelier/dev/shm"; R=$1; shift 2; exec taskset -c ${COEURS:-0-3} chroot "$R" /usr/bin/python3 -I /essai/essai-web.py "$@"' _ "$SDK" "$A" "$@"
cp "$SDK"/essai/*.png "$SDK"/essai/*.json "$SDK"/essai/*.log "$OUT/" 2>/dev/null || true

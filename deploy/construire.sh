#!/bin/bash
# construire.sh <version> : tout construire, sans droits administrateur. Sortie : $OUT/beretos.efi, un seul fichier qui demarre.
#   PROFIL=pc (defaut)  : tous les PC x86-64 depuis 2009 environ ; aucune cle SSH dans l'image
#   PROFIL=mini         : noyau reduit et instructions de Skylake pour un mini PC Intel ; prend rootfs/authorized_keys
#   PASSERELLE=<binaire>: reprendre une passerelle deja validee au lieu de la compiler
#   KWORK=<dossier>     : sources et objets du noyau (4 Go), par exemple dans /dev/shm
set -euo pipefail
[ $# = 1 ] || { sed -n 2,6p "$0"; exit 2; }
S=$(cd "$(dirname "$0")/.." && pwd) B=$HOME/beretos
export PROFIL=${PROFIL:-pc} OUT=${OUT:-$HOME/beretos/out-${PROFIL:-pc}}
KWORK=${KWORK:-$B/kernel}
if [ "$PROFIL" = pc ]; then MARCH=${MARCH:-x86-64-v2}; else MARCH=${MARCH:-skylake}; fi
export MARCH
mkdir -p "$OUT"
etape() { # etape nom commande... : journal a part, montre seulement en cas d'echec
	local n=$1 t=$SECONDS; shift
	"$@" > "$OUT/$n.log" 2>&1 || { echo "ECHEC : $n" >&2; tail -25 "$OUT/$n.log" >&2; return 1; }
	echo "$n : $((SECONDS - t)) s"
}
[ -x "$B/rootfs/work/apk/sbin/apk.static" ] || etape outils sh "$S/rootfs/build.sh" --outils
etape noyau env WORK="$KWORK" OUT="$OUT" INITRAMFS= CMDLINE= bash "$S/kernel/build.sh" & K=$!
trap 'wait $K || true' EXIT # jamais un noyau a moitie construit derriere soi
etape bureau env OUT="$OUT/bureau" sh "$S/bureau/build.sh"
if [ -n "${PASSERELLE:-}" ]; then for v in '' 32 -tls -gl; do cp "$PASSERELLE$v" "$OUT/bureau/passerelle$v"; done
else etape passerelle env OUT="$OUT/bureau" sh "$S/passerelle/build.sh"; fi
etape conteneurs env OUT="$OUT/conteneurs" sh "$S/conteneurs/build.sh"
wait $K; trap - EXIT
etape racine env VERSION="$1-$(date -u +%Y%m%d%H%M)" sh "$S/rootfs/build.sh"
etape image env WORK="$KWORK" ROOTFS="$OUT/rootfs.cpio.zst" EFI="$OUT/beretos.efi" KERNEL_BUILD="$S/kernel/build.sh" bash "$S/deploy/make_efi.sh"
tail -1 "$OUT/image.log"

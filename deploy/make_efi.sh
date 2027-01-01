#!/bin/bash
# Assemble ~/beretos/out/beretos.efi (a lancer sur un PC Linux x86-64).
#
#   make_efi.sh                    -> noyau avec initramfs et ligne de commande integres (kernel/build.sh)
#   MODE=uki KERNEL=bzImage make_efi.sh
#                                  -> image unifiee systemd-stub a partir d'un noyau deja compile
#
# Variables : ROOTFS, CMDLINE, VERSION, EFI (sortie), MODE=builtin|uki, KERNEL, KERNEL_BUILD.
#
# Mode builtin par defaut : un seul binaire PE, celui du noyau lui-meme (EFI stub). Aucun chargeur
# tiers entre le firmware PXE et le noyau, ligne de commande figee a la compilation. Le mode uki
# (systemd-stub 249 d'Ubuntu 22.04) evite la recompilation mais passe par le "EFI handover protocol",
# deprecie : il sert aux tests et au depannage.
set -euo pipefail

BASE=${BASE:-$HOME/beretos}
HERE=$(cd "$(dirname "$0")" && pwd)
ROOTFS=${ROOTFS:-$BASE/out/rootfs.cpio.zst}
EFI=${EFI:-$BASE/out/beretos.efi}
MODE=${MODE:-builtin}
KERNEL=${KERNEL:-$BASE/out/bzImage}
KERNEL_BUILD=${KERNEL_BUILD:-$BASE/kernel/build.sh}
STUB=${STUB:-/usr/lib/systemd/boot/efi/linuxx64.efi.stub}
# /dev/console = le dernier console= : l'ecran du mini PC (il n'a pas de port serie en facade).
# SANS_MICROCODE=1 : garde le microcode du BIOS, pour une carte que le nouveau fige (Kaby Lake, 0xf6). A eviter ailleurs :
# le processeur perd ses correctifs de securite.
[ "${SANS_MICROCODE:-}" = 1 ] && MICROCODE=' dis_ucode_ldr' || MICROCODE=
# ALLEGE=1 : tables du noyau et tampon DMA reduits (environ 80 Mo de moins sur 16 Go de RAM). A l'essai : pas encore tenu sur une vraie machine.
[ "${ALLEGE:-}" = 1 ] && ALLEGE=' swiotlb=2048 dhash_entries=262144 ihash_entries=131072 thash_entries=16384 uhash_entries=2048' || ALLEGE=
CMDLINE=${CMDLINE:-console=ttyS0,115200 console=tty0 panic=10 quiet driver_async_probe=i915,e1000e$ALLEGE$MICROCODE}

die() { echo "make_efi: $*" >&2; exit 1; }
[ -f "$ROOTFS" ] || die "initramfs absent : $ROOTFS"
zstd -tq "$ROOTFS" || die "initramfs zstd corrompu : $ROOTFS"
case " $CMDLINE " in *" mitigations=off "*) die "mitigations=off interdit" ;; esac
case " $CMDLINE " in *" panic=10 "*) ;; *) die "la ligne de commande doit contenir panic=10" ;; esac

mkdir -p "$(dirname "$EFI")" "$BASE/deploy"
work=$(mktemp -d "$BASE/deploy/efi.XXXXXX")
trap 'rm -rf "$work"' EXIT

if [ -z "${VERSION:-}" ]; then
    VERSION=$(zstd -dcq "$ROOTFS" | (cd "$work" && cpio -i --quiet --to-stdout etc/beretos-version ./etc/beretos-version 2>/dev/null) | head -n1) || true
    [ -n "$VERSION" ] || die "version introuvable (/etc/beretos-version dans l'initramfs, ou VERSION=...)"
fi

case $MODE in
builtin)
    [ -f "$KERNEL_BUILD" ] || die "$KERNEL_BUILD absent (ou utiliser MODE=uki)"
    # build.sh verrouille lui-meme son dossier d'objets ; OUT prive pour ne rien ecraser dans out/
    INITRAMFS=$ROOTFS CMDLINE=$CMDLINE OUT=$work bash "$KERNEL_BUILD"
    [ -s "$work/bzImage" ] || die "kernel/build.sh n'a pas produit bzImage"
    [ "$(stat -c %s "$work/bzImage")" -gt "$(stat -c %s "$ROOTFS")" ] ||
        die "bzImage plus petit que l'initramfs : il n'est pas integre"
    mv "$work/bzImage" "$work/beretos.efi"
    ;;
uki)
    [ -r "$KERNEL" ] || die "noyau illisible : $KERNEL"
    [ -r "$STUB" ] || die "stub absent : $STUB"
    printf 'ID=beretos\nVERSION_ID=%s\n' "$VERSION" >"$work/osrel"
    printf '%s\0' "$CMDLINE" >"$work/cmdline"
    linux_vma=$((0x2000000))
    initrd_vma=$(((linux_vma + $(stat -Lc %s "$KERNEL") * 1 + 0x1000000) / 0x100000 * 0x100000))
    objcopy \
        --add-section .osrel="$work/osrel" --change-section-vma .osrel=0x20000 \
        --add-section .cmdline="$work/cmdline" --change-section-vma .cmdline=0x30000 \
        --add-section .linux="$KERNEL" --change-section-vma .linux="$(printf '0x%x' $linux_vma)" \
        --add-section .initrd="$ROOTFS" --change-section-vma .initrd="$(printf '0x%x' $initrd_vma)" \
        "$STUB" "$work/beretos.efi"
    ;;
*) die "MODE inconnu : $MODE" ;;
esac

python3 -I -c 'import sys; sys.path.insert(0, sys.argv[1]); import pxe_server as s
bad = s.check_efi(open(sys.argv[2], "rb").read())
sys.exit(f"make_efi: image invalide : {bad}" if bad else 0)' "$HERE" "$work/beretos.efi"

sum=$(sha256sum "$work/beretos.efi" | cut -d' ' -f1)
mv -f "$work/beretos.efi" "$EFI"
echo "$sum  $(basename "$EFI")" >"$EFI.sha256"
echo "$VERSION" >"${EFI%.efi}.version"
echo "$EFI : version $VERSION, $(stat -c %s "$EFI") octets, sha256 $sum"

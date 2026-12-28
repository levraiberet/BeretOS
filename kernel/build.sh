#!/bin/bash
# Construction reproductible du noyau BeretOS (a lancer sur vela-build).
#
#   build.sh                      -> ~/beretos/out/{bzImage,kernel.release,kernel.config,modules.tar.zst}
#   INITRAMFS=x.cpio.zst CMDLINE="..." OUT=dir build.sh   -> noyau avec initramfs et ligne de commande integres
#       (OUT par defaut dans ce cas : ~/beretos/out/integre ; le fichier bzImage produit EST l'image EFI)
#   MARCH=x86-64-v2 build.sh      -> variante pour emulation/CPU generique (defaut : skylake)
#   build.sh --regen              -> regenere beretos.config depuis x86_64_defconfig + beretos.fragment
#
# Sans INITRAMFS ni CMDLINE, le noyau accepte un initramfs externe et une ligne de commande classique.
set -euo pipefail

KVER=6.18.71
KSHA_KEY=647F28654894E3BD457199BE38DBBDC86092693E   # Greg Kroah-Hartman
HERE=$(cd "$(dirname "$0")" && pwd)
BASE=${BASE:-$HOME/beretos}
WORK=${WORK:-$BASE/kernel}
OUT=${OUT:-}
MARCH=${MARCH:-skylake}
INITRAMFS=${INITRAMFS:-}
CMDLINE=${CMDLINE:-}
# Une image avec initramfs/ligne de commande integres ne doit jamais ecraser le bzImage commun.
if [ -z "$OUT" ]; then
    if [ -n "$INITRAMFS$CMDLINE" ]; then OUT=$BASE/out/integre; else OUT=$BASE/out; fi
fi
JOBS=${JOBS:-12}
SRC=$WORK/src/linux-$KVER
# Un repertoire d'objets par variante ; les appels avec INITRAMFS/CMDLINE reutilisent les objets.
O=$WORK/build-$MARCH

export PATH=$BASE/tools/usr/bin:$PATH
export BISON_PKGDATADIR=$BASE/tools/usr/share/bison
export M4=$BASE/tools/usr/bin/m4
# En-tetes libelf fournis hors systeme (pas de sudo).
if [ ! -e /usr/include/libelf.h ]; then
    mkdir -p "$WORK/hostlib"
    ln -sfn /usr/lib/x86_64-linux-gnu/libelf.so.1 "$WORK/hostlib/libelf.so"
    export C_INCLUDE_PATH=$BASE/tools/usr/include
    export LIBRARY_PATH=$WORK/hostlib
fi
export KBUILD_BUILD_TIMESTAMP="Thu Dec 24 00:00:00 UTC 2026"
export KBUILD_BUILD_USER=beretos KBUILD_BUILD_HOST=vela-build KBUILD_BUILD_VERSION=1

if [ ! -d "$SRC" ]; then
    mkdir -p "$WORK/dl" "$WORK/src" "$WORK/gnupg"; chmod 700 "$WORK/gnupg"
    cd "$WORK/dl"
    for f in tar.xz tar.sign; do
        curl -sfSO "https://cdn.kernel.org/pub/linux/kernel/v${KVER%%.*}.x/linux-$KVER.$f"
    done
    export GNUPGHOME=$WORK/gnupg
    gpg --list-keys $KSHA_KEY >/dev/null 2>&1 || gpg --locate-keys gregkh@kernel.org >/dev/null
    xz -cd linux-$KVER.tar.xz | gpg --status-fd 1 --verify linux-$KVER.tar.sign - | grep "VALIDSIG $KSHA_KEY" >/dev/null
    tar xf linux-$KVER.tar.xz -C "$WORK/src"
    rm linux-$KVER.tar.xz
fi

mk() { nice make -C "$SRC" O="$O" KCFLAGS="-march=$MARCH -mtune=$([ "$MARCH" = skylake ] && echo skylake || echo generic)" -j"$JOBS" "$@"; }
mkdir -p "$O" "$OUT"
# Un seul constructeur a la fois par repertoire d'objets (kernel, deploy et tests le partagent).
exec 9>"$O.lock"
flock 9

if [ "${1:-}" = --regen ]; then
    mk x86_64_defconfig >/dev/null
    (cd "$O" && "$SRC/scripts/kconfig/merge_config.sh" -m -O . .config "$HERE/beretos.fragment" >merge.log)
    mk olddefconfig >/dev/null
    cp "$O/.config" "$HERE/beretos.config"
    # Toute option du fragment non retenue est signalee.
    grep -E '^(CONFIG_|# CONFIG_)' "$HERE/beretos.fragment" | while read -r l; do
        case $l in
            '# '*) s=${l#\# }; s=${s% is not set}; grep -qE "^$s=" "$O/.config" && echo "NON APPLIQUE: $l" ;;
            *) grep -qxF "$l" "$O/.config" || echo "NON APPLIQUE: $l" ;;
        esac
    done || true
    exit 0
fi

# Firmware integre au noyau : microcode Kaby Lake (06-8e-09) et DMC i915, copies des paquets signes de l'hote.
FW=$WORK/firmware
mkdir -p "$FW/intel-ucode" "$FW/i915"
cp /lib/firmware/intel-ucode/06-8e-09 "$FW/intel-ucode/"
cp /lib/firmware/i915/kbl_dmc_ver1_04.bin "$FW/i915/"

cp "$HERE/beretos.config" "$O/.config"
"$SRC/scripts/config" --file "$O/.config" \
    --set-str EXTRA_FIRMWARE "intel-ucode/06-8e-09 i915/kbl_dmc_ver1_04.bin" \
    --set-str EXTRA_FIRMWARE_DIR "$FW"

if [ -n "$INITRAMFS" ]; then
    INITRAMFS=$(readlink -f "$INITRAMFS")
    case $INITRAMFS in
        *.cpio.zst) ;;
        *) echo "INITRAMFS doit etre un fichier .cpio.zst" >&2; exit 1 ;;
    esac
    # Prefixe cpio non compresse avec /dev/console : impossible a creer sans root dans l'archive fournie.
    gcc -O2 -o "$O/beretos-gen_init_cpio" "$SRC/usr/gen_init_cpio.c"
    printf 'dir /dev 0755 0 0\nnod /dev/console 0600 0 0 c 5 1\nnod /dev/null 0666 0 0 c 1 3\n' >"$WORK/devnodes.list"
    "$O/beretos-gen_init_cpio" -t 0 "$WORK/devnodes.list" >"$O/beretos-initramfs.cpio.zst"
    truncate -s %512 "$O/beretos-initramfs.cpio.zst"
    cat "$INITRAMFS" >>"$O/beretos-initramfs.cpio.zst"
    "$SRC/scripts/config" --file "$O/.config" --set-str INITRAMFS_SOURCE "$O/beretos-initramfs.cpio.zst"
fi
if [ -n "$CMDLINE" ]; then
    "$SRC/scripts/config" --file "$O/.config" --enable CMDLINE_BOOL --set-str CMDLINE "$CMDLINE"
fi

mk olddefconfig >/dev/null
rm -f "$O/usr/initramfs_inc_data"
mk bzImage modules

cp "$O/arch/x86/boot/bzImage" "$OUT/bzImage"
mk -s kernelrelease | tail -1 >"$OUT/kernel.release"
cp "$O/.config" "$OUT/kernel.config"

# Modules : archive avec lib/modules/<release>/ a la racine.
rm -rf "$WORK/modroot"
mk INSTALL_MOD_PATH="$WORK/modroot" INSTALL_MOD_STRIP=1 DEPMOD=/sbin/depmod modules_install >/dev/null
rm -f "$WORK/modroot"/lib/modules/*/{build,source}
tar -C "$WORK/modroot" --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 -cf - lib | zstd -q -19 -f -o "$OUT/modules.tar.zst"
chmod 644 "$OUT/modules.tar.zst"
ls -l "$OUT/bzImage" "$OUT/modules.tar.zst"
cat "$OUT/kernel.release"

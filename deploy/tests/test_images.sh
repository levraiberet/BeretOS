#!/bin/bash
# Construit sur un PC Linux x86-64 les images de test v1..v4 : vrai noyau BeretOS + busybox de l'hote.
# MODE=builtin (defaut) compile dans ~/beretos/deploy/kwork sans toucher au dossier de l'agent noyau.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
DEPLOY=$(dirname "$HERE")
BASE=${BASE:-$HOME/beretos}
MODE=${MODE:-builtin}
IMG=$DEPLOY/images
mkdir -p "$IMG" "$DEPLOY/kwork"
[ -e "$DEPLOY/kwork/src" ] || ln -s "$BASE/kernel/src" "$DEPLOY/kwork/src"

for spec in v1:ok v2:panic v3:hang; do
    name=${spec%:*}
    root=$(mktemp -d "$DEPLOY/kwork/root.XXXXXX")
    mkdir -p "$root"/{bin,etc,proc,sys,dev}
    cp /usr/bin/busybox "$root/bin/busybox"
    ln -s busybox "$root/bin/sh"
    echo "$name" >"$root/etc/beretos-version"
    echo "${spec#*:}" >"$root/etc/test-mode"
    cat >"$root/udhcpc.sh" <<'EOF'
#!/bin/sh
[ "$1" = bound ] || exit 0
ip addr add "$ip/$mask" dev "$interface"
[ -z "${router:-}" ] || ip route add default via "$router"
echo "$serverid" >/server
echo "BERETOS-TEST bail ip=$ip/$mask serveur=$serverid passerelle=${router:-aucune} dns=${dns:-aucun}"
EOF
    cat >"$root/init" <<'EOF'
#!/bin/sh
/bin/busybox --install -s /bin
mount -t proc proc /proc
mount -t sysfs sys /sys
mount -t devtmpfs dev /dev
exec >/dev/console 2>&1
V=$(cat /etc/beretos-version)
M=$(cat /etc/test-mode)
echo "BERETOS-TEST version=$V mode=$M cmdline=$(cat /proc/cmdline)"
ip link set eth0 up
udhcpc -i eth0 -n -q -t 10 -s /udhcpc.sh
ip addr show eth0
case $M in
    panic) exit 1 ;;
    ok)
        ms=$(awk '{printf "%d", $1 * 1000}' /proc/uptime)
        wget -q -O - --post-data "{\"version\":\"$V\",\"boot_ms\":$ms,\"ok\":true}" "http://$(cat /server):8077/health"
        echo "BERETOS-TEST sante envoyee" ;;
esac
while :; do sleep 3600; done
EOF
    chmod 755 "$root/init" "$root/udhcpc.sh"
    (cd "$root" && find . | cpio -o -H newc -R 0:0 --quiet) | zstd -q -6 >"$IMG/$name.cpio.zst"
    rm -rf "$root"
    ROOTFS=$IMG/$name.cpio.zst EFI=$IMG/$name.efi MODE=$MODE WORK=$DEPLOY/kwork \
        CMDLINE="console=tty0 console=ttyS0,115200 panic=10" bash "$DEPLOY/make_efi.sh"
done
head -c "$(($(stat -c %s "$IMG/v1.efi") / 2))" "$IMG/v1.efi" >"$IMG/v4-tronquee.efi"
(cd "$IMG" && sha256sum v4-tronquee.efi >v4-tronquee.efi.sha256)

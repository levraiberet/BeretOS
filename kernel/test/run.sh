#!/bin/bash
# Tests QEMU du noyau (emulation TCG). A lancer sur un PC Linux x86-64 : ~/beretos/kernel/test/run.sh
# 1) -kernel + initrd externe  2) image EFI a initramfs/cmdline integres, demarree par OVMF.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
KD=$(dirname "$HERE"); BASE=$(dirname "$KD"); W=$KD/testwork
CPU=${CPU:-Skylake-Client}
rm -rf "$W"; mkdir -p "$W/root"/{bin,sbin,proc,sys,dev,run,tmp,usr/bin,usr/sbin,etc} "$W/esp/EFI/BOOT"

cp /usr/bin/busybox "$W/root/bin/"
for a in $(/usr/bin/busybox --list); do [ "$a" = busybox ] || ln -sf busybox "$W/root/bin/$a"; done
for b in /usr/sbin/ip /usr/sbin/nft /usr/sbin/mke2fs /usr/bin/unshare; do
    cp "$b" "$W/root$b"
    for l in $(ldd "$b" | grep -oE '/[^ ]+'); do mkdir -p "$W/root$(dirname "$l")"; cp -L "$l" "$W/root$l"; done
done
cp "$HERE/init" "$W/root/init"; chmod 755 "$W/root/init"
(cd "$W/root" && find . | cpio -o -H newc -R 0:0 --quiet | zstd -q -10) >"$W/test.cpio.zst"

qemu() {
    timeout 600 qemu-system-x86_64 -machine q35 -accel tcg,thread=multi -cpu "$CPU" -smp 4 -m 2048 \
        -nographic -no-reboot \
        -netdev user,id=n0,net=10.0.2.0/24 -device virtio-net-pci,netdev=n0,romfile= \
        -netdev user,id=n1,net=10.0.3.0/24 -device e1000e,netdev=n1,romfile= \
        -drive file="$W/disk.img",if=virtio,format=raw "$@"
}
run() { # nom, arguments qemu...
    local n=$1 s e; shift
    rm -f "$W/disk.img"; truncate -s 256M "$W/disk.img"
    s=$(date +%s.%N); qemu "$@" </dev/null >"$W/$n.log" 2>&1 || true; e=$(date +%s.%N)
    echo "=== $n : duree totale QEMU (firmware + noyau + tests) $(echo "$e - $s" | bc) s"
    sed -n '/BERETOS-TEST init/,$p' "$W/$n.log" | tr -d '\r'
    grep -q 'RESULTAT fail=0' "$W/$n.log"
}

rc=0
run direct -kernel "$BASE/out/bzImage" -initrd "$W/test.cpio.zst" -append "console=ttyS0 panic=10" || rc=1

INITRAMFS=$W/test.cpio.zst CMDLINE="console=ttyS0 panic=10" OUT=$W/efi "$KD/build.sh" >"$W/build-efi.log" 2>&1
cp "$W/efi/bzImage" "$W/esp/EFI/BOOT/BOOTX64.EFI"
ls -l "$W/esp/EFI/BOOT/BOOTX64.EFI"
cp /usr/share/OVMF/OVMF_VARS.fd "$W/vars.fd"
run efi -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE.fd \
    -drive if=pflash,format=raw,file="$W/vars.fd" \
    -drive file=fat:rw:"$W/esp",format=raw,if=ide || rc=1
exit $rc

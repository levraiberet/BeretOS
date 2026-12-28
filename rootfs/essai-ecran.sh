#!/bin/sh
# Ecran d'etat dans QEMU (UEFI, ligne de commande de production) : texte lu dans
# /dev/vcs1, capture d'ecran, cout CPU, extinction et reveil au clavier.
set -u
[ "${1:-}" = inside ] || exec unshare -Urn sh "$0" inside
HERE=$(cd "$(dirname "$0")" && pwd)
T=${HOME:?}/beretos/rootfs/test
ip link set lo up; ip tuntap add tap0 mode tap; ip addr add 169.254.59.240/16 dev tap0; ip link set tap0 up
: > "$T/net.log"
python3 -I "$HERE/testnet.py" tap0 >> "$T/net.log" 2>&1 &
NETPID=$!
qemu-system-x86_64 -machine q35 -accel tcg,thread=multi -cpu max -smp 4 -m 4096 \
	-bios "$HOME/beretos/tools/usr/share/ovmf/OVMF.fd" -kernel "$(cat "$T/kernel")" -initrd "$T/initrd" \
	-append "console=ttyS0,115200 console=tty0 panic=10 quiet" \
	-netdev tap,id=n,ifname=tap0,script=no,downscript=no -device e1000e,netdev=n \
	-device qemu-xhci -device usb-kbd \
	-display none -serial file:"$T/serial-e.log" -monitor unix:"$T/monitor-e",server,nowait \
	-pidfile "$T/qemu-e.pid" -daemonize
mon() { python3 -I -c 'import socket,sys,time; s=socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); time.sleep(0.3); s.send((sys.argv[2]+"\n").encode()); time.sleep(3)' "$T/monitor-e" "$1"; }
v() { timeout 200 ssh -F /dev/null -i "$T/key" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=30 root@169.254.77.2 "$@" 2>&1; }
i=0; while ! grep -q '"ok":true' "$T/net.log" && [ $i -lt 300 ]; do sleep 1; i=$((i + 1)); done
grep POST "$T/net.log"
sleep 30
timeout 300 scp -q -F /dev/null -i "$T/key" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR "$T/alpine.tar" root@169.254.77.2:/tmp/a.tar
v "podman load -q -i /tmp/a.tar && podman run -d --name web alpine sleep 3000"
sleep 40
echo "== /dev/vcs1"
v 'stty -F /dev/tty1 size; cat /dev/vcs1 | fold -w $(stty -F /dev/tty1 size | cut -d" " -f2) | sed "s/ *$//" | head -24'
mon "screendump $T/ecran.ppm"
echo "== CPU du processus d'ecran (enfants inclus) sur 120 s"
v 'p=$(pgrep -o -f beretos/screen.sh); a=$(awk "{print \$14+\$15+\$16+\$17}" /proc/$p/stat); sleep 120; b=$(awk "{print \$14+\$15+\$16+\$17}" /proc/$p/stat); echo "ticks=$((b - a)) sur 12000"'
echo "== extinction (delai ramene a 1 min) puis reveil"
v 'printf "\033[9;1]" > /dev/tty1; sleep 90; cat /sys/class/drm/*/dpms /sys/class/drm/*/enabled 2>/dev/null | tr "\n" " "'
echo; mon "screendump $T/eteint.ppm"
mon "sendkey shift"; mon "sendkey a"; sleep 8
v "cat /sys/class/drm/card*-*/dpms; cat /dev/vcs1 | head -c 700; echo"
mon "screendump $T/reveil.ppm"
python3 -I - "$T" <<'PY'
import struct, sys, zlib
for n in ("ecran", "eteint", "reveil"):
    try:
        f = open(f"{sys.argv[1]}/{n}.ppm", "rb")
    except OSError as e:
        print(n, e); continue
    assert f.readline().strip() == b"P6"
    w, h = map(int, f.readline().split()); f.readline()
    d = f.read()
    print(n, w, h, "pixels allumes:", sum(1 for i in range(0, len(d), 3) if d[i] or d[i+1] or d[i+2]))
    raw = b"".join(b"\0" + d[y*w*3:(y+1)*w*3] for y in range(h))
    c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    open(f"{sys.argv[1]}/{n}.png", "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw, 9)) + c(b"IEND", b""))
PY
kill "$(cat "$T/qemu-e.pid")" "$NETPID"

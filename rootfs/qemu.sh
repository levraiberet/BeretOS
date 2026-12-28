#!/bin/sh
# Essais QEMU (emulation) avec une image de TEST : l'image livree plus un second
# cpio (cle SSH jetable, modules). L'image livree n'est pas modifiee.
# usage : qemu.sh prepare | start | ssh <cmd> | stop
# KERNEL=chemin d'un bzImage (defaut : out/bzImage, sinon Alpine linux-virt)
set -eu
umask 022
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${HOME:?}/beretos/out
T=${HOME:?}/beretos/rootfs/test
SSH="ssh -i $T/key -p 2222 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=40 root@127.0.0.1"

case ${1:-} in
prepare)
	rm -rf -- "${HOME:?}/beretos/rootfs/test/overlay" "${HOME:?}/beretos/rootfs/test/virt"
	mkdir -p "$T/overlay/etc/ssh" "$T/virt"
	[ -f "$T/key" ] || ssh-keygen -q -t ed25519 -N '' -C jetable -f "$T/key"
	cp "$T/key.pub" "$T/overlay/etc/ssh/authorized_keys"
	chmod 600 "$T/overlay/etc/ssh/authorized_keys"
	KERNEL=${KERNEL:-$OUT/bzImage}
	if [ ! -f "$KERNEL" ]; then
		W=${HOME:?}/beretos/rootfs/work
		unshare -Ur "$W/apk/sbin/apk.static" --root "$W/root" --arch x86_64 --keys-dir "$W/mini/etc/apk/keys" \
			--repositories-file "$W/repositories" --cache-dir "$HERE/dl/cache" fetch -o "$T/virt" linux-virt
		tar -xzf "$T"/virt/linux-virt-*.apk -C "$T/virt" 2>/dev/null
		KERNEL=$T/virt/boot/vmlinuz-virt
		mkdir -p "$T/overlay/lib"
		cp -a "$T/virt/lib/modules" "$T/overlay/lib/"
		find "${HOME:?}/beretos/rootfs/test/overlay/lib/modules" -maxdepth 2 -name vmlinuz -delete
	fi
	echo "$KERNEL" > "$T/kernel"
	python3 -I "$HERE/mkcpio.py" "$T/overlay" "$T/overlay.cpio"
	zstd -3 -q -f "$T/overlay.cpio" -o "$T/overlay.cpio.zst"
	cat "$OUT/rootfs.cpio.zst" "$T/overlay.cpio.zst" > "$T/initrd"
	[ -f "$T/disk.img" ] || truncate -s 2G "$T/disk.img"
	;;
start)
	if [ -z "${NOHEALTH:-}" ] && { [ ! -f "$T/health.pid" ] || ! kill -0 "$(cat "$T/health.pid")" 2>/dev/null; }; then
		nohup python3 -I "$HERE/health-server.py" >> "$T/health.log" 2>&1 &
		echo $! > "$T/health.pid"
	fi
	qemu-system-x86_64 -machine q35 -accel tcg,thread=multi -cpu max -smp 4 -m 4096 \
		-kernel "$(cat "$T/kernel")" -initrd "$T/initrd" \
		-append "console=ttyS0 panic=10 ${APPEND:-}" \
		-netdev user,id=n,net=10.77.0.0/24,host=10.77.0.1,dhcpstart=10.77.0.2,dns=10.77.0.3,hostfwd=tcp:127.0.0.1:2222-10.77.0.2:22,hostfwd=tcp:127.0.0.1:18080-10.77.0.2:8080 \
		-device e1000e,netdev=n -global ICH9-LPC.noreboot=false \
		-drive file="$T/disk.img",format=raw,if=none,id=d0,discard=unmap \
		-device "ide-hd,drive=d0,rotation_rate=1,model=KINGSTON SUV500 240G" \
		-rtc base=2009-01-01 \
		-display none -serial file:"$T/serial.log" \
		-monitor unix:"$T/monitor",server,nowait -pidfile "$T/qemu.pid" -daemonize
	;;
ssh) shift; exec $SSH "$@" ;;
powerbutton) echo system_powerdown | python3 -c 'import socket,sys,time; s=socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); s.send(sys.stdin.buffer.read()); time.sleep(1)' "$T/monitor" ;;
stop)
	for f in qemu health; do
		[ -f "$T/$f.pid" ] && kill "$(cat "$T/$f.pid")" 2>/dev/null || true
	done
	;;
*) echo "usage : qemu.sh prepare|start|ssh|powerbutton|stop" >&2; exit 2 ;;
esac

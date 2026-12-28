#!/bin/sh
# Redemarrage sur panne locale : les trois cas (panne, PC absent, sain), delai
# raccourci a 90 s. Prerequis : "qemu.sh prepare". QEMU avec -no-reboot : un
# redemarrage de la machine invitee termine QEMU.
set -u
[ "${1:-}" = inside ] || exec unshare -Urn sh "$0" inside
HERE=$(cd "$(dirname "$0")" && pwd)
T=${HOME:?}/beretos/rootfs/test
OVMF=${OVMF:-$HOME/beretos/tools/usr/share/ovmf/OVMF.fd}
PASS=0 FAIL=0 NETPID= QPID=
ip link set lo up
ip tuntap add tap0 mode tap
ip addr add 169.254.59.240/16 dev tap0
ip link set tap0 up

net() {
	: > "$T/net.log"
	python3 -I "$HERE/testnet.py" tap0 >> "$T/net.log" 2>&1 &
	NETPID=$!
}
boot() { # boot initrd "options noyau"
	qemu-system-x86_64 -machine q35 -accel tcg,thread=multi -cpu max -smp 4 -m 4096 -bios "$OVMF" \
		-kernel "$(cat "$T/kernel")" -initrd "$1" -append "console=ttyS0 panic=10 $2" \
		-netdev tap,id=n,ifname=tap0,script=no,downscript=no -device e1000e,netdev=n \
		-no-reboot -display none -serial file:"$T/serial-r.log" -pidfile "$T/qemu-r.pid" -daemonize
	QPID=$(cat "$T/qemu-r.pid")
}
end() {
	[ -n "$QPID" ] && kill "$QPID" 2>/dev/null
	[ -n "$NETPID" ] && kill "$NETPID" 2>/dev/null
	NETPID= QPID=
	sleep 2
}
result() { # result "nom" code
	if [ "$2" = 0 ]; then PASS=$((PASS + 1)); echo "OK    $1"; else FAIL=$((FAIL + 1)); echo "ECHEC $1"; fi
	grep -hE 'beretos:|Restarting' "$T/serial-r.log" | sed 's/^/        /'
	grep -E 'POST' "$T/net.log" 2>/dev/null | sed 's/^/        /'
}
has() { grep -qE -- "$1" "$2"; }
alive() { kill -0 "$QPID" 2>/dev/null; }

# Image de panne : sshd ne peut pas demarrer (configuration invalide).
mkdir -p "$T/panne/etc/ssh"
echo "Directive invalide" > "$T/panne/etc/ssh/sshd_config"
python3 -I "$HERE/mkcpio.py" "$T/panne" "$T/panne.cpio"
zstd -3 -q -f "$T/panne.cpio" -o "$T/panne.cpio.zst"
cat "$T/initrd" "$T/panne.cpio.zst" > "$T/initrd-panne"

echo "== Panne locale : redemarrage attendu apres 90 s"
net
boot "$T/initrd-panne" beretos.health_deadline=90
i=0; while alive && [ $i -lt 300 ]; do sleep 1; i=$((i + 1)); done
! alive && has 'controles locaux en echec \(sshd\)' "$T/serial-r.log" && has 'Restarting system' "$T/serial-r.log" && has '"ok":false' "$T/net.log"
result "panne locale : ok=false puis redemarrage" $?
end

echo "== Panne locale avec beretos.noreboot"
net
boot "$T/initrd-panne" "beretos.health_deadline=90 beretos.noreboot"
sleep 180
alive && ! has 'redemarrage|Restarting' "$T/serial-r.log" && has '"ok":false' "$T/net.log"
result "noreboot : toujours en marche, ok=false signale" $?
end

echo "== PC absent (ni DHCP ni serveur) pendant 180 s, puis il revient"
: > "$T/net.log"
boot "$T/initrd" beretos.health_deadline=90
sleep 180
alive && has 'systeme sain' "$T/serial-r.log" && ! has 'redemarrage|Restarting' "$T/serial-r.log"
result "PC absent : sain localement, aucun redemarrage" $?
net
i=0; while ! has '"ok":true' "$T/net.log" && [ $i -lt 90 ]; do sleep 1; i=$((i + 1)); done
has '"ok":true' "$T/net.log"
result "PC revenu : bail DHCP puis sante ok=true" $?
end

echo "== Sain, puis sshd casse apres confirmation"
net
boot "$T/initrd" beretos.health_deadline=90
i=0; while ! has '"ok":true' "$T/net.log" && [ $i -lt 200 ]; do sleep 1; i=$((i + 1)); done
timeout 100 ssh -F /dev/null -i "$T/key" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=30 root@169.254.77.2 \
	'echo "Directive invalide" > /etc/ssh/sshd_config; kill $(pgrep -o -f "sshd -D")'
sleep 150
alive && ! has 'redemarrage|Restarting' "$T/serial-r.log" && has 'service sshd termine' "$T/serial-r.log"
result "apres confirmation : sshd relance, pas de redemarrage" $?
end

echo "== $PASS reussis, $FAIL echecs"

#!/bin/sh
# Essai complet hors ligne (mode sans administrateur) avec le noyau BeretOS.
# QEMU sur un tap dans un espace reseau prive : DHCP sans routeur ni DNS, aucun
# Internet. Prerequis : "qemu.sh prepare" et test/alpine.tar (podman save).
set -u
[ "${1:-}" = inside ] || exec unshare -Urn sh "$0" inside
HERE=$(cd "$(dirname "$0")" && pwd)
T=${HOME:?}/beretos/rootfs/test
IP=169.254.77.2
# UEFI (comme le mini PC) : SeaBIOS de QEMU 6.2 reste bloque au redemarrage a chaud.
OVMF=${OVMF:-$HOME/beretos/tools/usr/share/ovmf/OVMF.fd}
PASS=0 FAIL=0 NETPID=

ip link set lo up
ip tuntap add tap0 mode tap
ip addr add 169.254.59.240/16 dev tap0
ip link set tap0 up

net() { # net [retard_dhcp retard_http]
	if [ -n "$NETPID" ]; then kill "$NETPID" 2>/dev/null; wait "$NETPID" 2>/dev/null; fi
	: > "$T/net.log"
	python3 -I "$HERE/testnet.py" tap0 "$@" >> "$T/net.log" 2>&1 &
	NETPID=$!
}
cp "$HOME/beretos/out/kernel.release" "$T/release"
boot() {
	qemu-system-x86_64 -machine q35 -accel tcg,thread=multi -cpu max -smp 4 -m 4096 -bios "$OVMF" \
		-kernel "$(cat "$T/kernel")" -initrd "$T/initrd" -append "console=ttyS0 panic=10" \
		-netdev tap,id=n,ifname=tap0,script=no,downscript=no -device e1000e,netdev=n \
		-global ICH9-LPC.noreboot=false -rtc base=2009-01-01 \
		-drive file="$T/ssd.img",format=raw,if=none,id=d0,discard=unmap \
		-device "ide-hd,drive=d0,rotation_rate=1,model=KINGSTON SUV500 240G" \
		-drive file="$T/nvme.img",format=raw,if=none,id=d1,discard=unmap \
		-device nvme,drive=d1,serial=FUTUR \
		-display none -serial file:"$T/serial.log" \
		-monitor unix:"$T/monitor",server,nowait -pidfile "$T/qemu.pid" -daemonize
	QPID=$(cat "$T/qemu.pid")
	T0=$(date +%s)
}
SSHO="-F /dev/null -i $T/key -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=30"
v() { timeout 300 ssh $SSHO root@$IP "$@" 2>&1; }
posts() { grep -c ' POST ' "$T/net.log"; }
wait_posts() { # wait_posts nombre secondes : attend, puis affiche les echanges
	i=0
	while [ "$(posts)" -lt "$1" ] && [ $i -lt "$2" ]; do sleep 1; i=$((i + 1)); done
	grep -E 'ouvert|DHCP|GET|POST' "$T/net.log" | tail -5
}
wait_off() {
	i=0
	while kill -0 "$QPID" 2>/dev/null && [ $i -lt "$1" ]; do sleep 1; i=$((i + 1)); done
	if kill -0 "$QPID" 2>/dev/null; then echo "toujours allume"; else echo eteint; fi
}
t() { # t "nom" motif commande...
	name=$1 pat=$2
	shift 2
	out=$("$@" 2>&1)
	if printf '%s\n' "$out" | grep -qE -- "$pat"; then
		PASS=$((PASS + 1)); echo "OK    $name"
	else
		FAIL=$((FAIL + 1)); echo "ECHEC $name"
	fi
	printf '%s\n' "$out" | tail -n "${LINES_MAX:-6}" | sed 's/^/        /'
}
one_line() { "$@" 2>&1 | tr '\n' ' '; }
WEB='while :; do printf "HTTP/1.0 200 OK\r\n\r\nbonjour\n" | nc -l -p 80; done'
load_web() {
	timeout 300 scp $SSHO "$T/alpine.tar" root@$IP:/tmp/alpine.tar
	v 'podman load -i /tmp/alpine.tar && rm /tmp/alpine.tar'
}
run_web() { v "podman run -d --name web --restart=always -p 8080:80 alpine sh -c '$WEB'"; }

# Fichier compose de l'essai
cat > "$T/compose.yaml" <<'Y'
services:
  web:
    image: alpine
    command: [sh, -c, "while :; do printf 'HTTP/1.0 200 OK\r\n\r\ncompose-ok\n' | nc -l -p 80; done"]
    ports: ["8081:80"]
Y

rm -f -- "${HOME:?}/beretos/rootfs/test/ssd.img" "${HOME:?}/beretos/rootfs/test/nvme.img"
truncate -s 2G "$T/ssd.img" "$T/nvme.img"

echo "== Demarrage 1 : disques vierges, horloge 2009"
net
boot
t "sante recue (ok, heure du serveur)" '"ok":true,"clock":"pc"' wait_posts 1 300
echo "        duree cote hote jusqu'a la sante : $(($(date +%s) - T0)) s"
t "heure corrigee" '^2026' v 'date -u "+%Y-%m-%d %T"'
t "bail DHCP, sans route par defaut ni DNS" 'routes=0 dns=0 ip=169.254.77.2/16' v 'echo "routes=$(ip route | grep -c default) dns=$(grep -c nameserver /etc/resolv.conf) ip=$(ip -4 -o a show eth0 | awk "{print \$4}")"'
LINES_MAX=40 t "beretos-info" 'Sante +: ok' v beretos-info
LINES_MAX=20 t "memoire au repos" 'MemTotal' v 'sleep 5; grep -E "MemTotal|MemFree|MemAvailable|Shmem:|Slab" /proc/meminfo; df -k / | tail -1; ps -o pid,rss,comm | sort -k2 -n | tail -8'
t "mot de passe refuse" 'Permission denied \(publickey\)' timeout 100 ssh -F /dev/null -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o PubkeyAuthentication=no -o PreferredAuthentications=password,keyboard-interactive root@$IP true
t "podman load hors ligne" 'Loaded image' load_web
t "podman run --rm alpine echo ok" '^ok$' v 'podman run --rm alpine echo ok'
t "docker run (alias)" '^ok$' v 'docker run --rm alpine echo ok'
t "port publie : demarrage du conteneur" '^[0-9a-f]{64}' run_web
sleep 5
t "port publie : depuis le PC en 169.254" 'bonjour' curl -sS -m 30 "http://$IP:8080/"
t "port publie : depuis le mini PC" 'bonjour' v 'wget -q -T 30 -O - http://127.0.0.1:8080/'
t "conteneur vers le serveur du PC" 'rc=0' v 'podman run --rm alpine wget -q -T 20 -O /dev/null http://169.254.59.240:8077/; echo rc=$?'
t "limite memoire lue dans le cgroup" '^67108864$' v 'podman run --rm --memory 64m alpine cat /sys/fs/cgroup/memory.max'
t "limite memoire appliquee (OOM)" 'rc=137' v 'podman run --rm --memory 64m --memory-swap 64m alpine tail /dev/zero >/dev/null 2>&1; echo rc=$?'
t "limites CPU et PIDs" '50000 100000' v 'podman run --rm --cpus 0.5 --pids-limit 32 alpine cat /sys/fs/cgroup/cpu.max /sys/fs/cgroup/pids.max'
v 'mkdir -p /root/c'
timeout 100 scp $SSHO "$T/compose.yaml" root@$IP:/root/c/compose.yaml
t "docker compose up" 'compose-ok' v 'cd /root/c && docker compose up -d 2>&1; sleep 5; wget -q -T 30 -O - http://127.0.0.1:8081/'
t "docker compose down" 'rc=0' v 'cd /root/c && docker compose down >/dev/null 2>&1; echo rc=$?'
t "watchdog materiel arme" 'iTCO' v 'cat /sys/class/watchdog/watchdog0/identity /sys/class/watchdog/watchdog0/state; pidof watchdog'
t "modules du noyau : modprobe wireguard" "^$(cat "$T/release" 2>/dev/null) wireguard" v 'modprobe wireguard && echo "$(uname -r) $(lsmod | grep -o "^wireguard")"'
LINES_MAX=30 t "beretos-disk list" 'SSD, TRIM' v 'beretos-disk list'
LINES_MAX=12 t "init sans --yes : refus, rien d'ecrit" 'ajouter --yes.*rc=1 blkid=\[\]' one_line v 'beretos-disk init /dev/sda; echo "rc=$? blkid=[$(blkid /dev/sda*)]"'
LINES_MAX=20 t "init SSD --yes" 'formatee \(BERETOS_DATA\)' v 'beretos-disk init /dev/sda --yes'
t "second BERETOS_DATA refuse" 'existe deja' v 'beretos-disk init /dev/nvme0n1 --yes'
t "init NVMe --bulk --yes" 'formatee \(BERETOS_BULK\)' v 'beretos-disk init /dev/nvme0n1 --yes --bulk'
v reboot >/dev/null

echo "== Demarrage 2 : disques prepares (commande reboot)"
t "reboot puis sante" '"ok":true' wait_posts 2 300
t "BERETOS_DATA et BERETOS_BULK montees" 'disque.* /data .* /mnt/bulk ' one_line v 'cat /run/beretos/storage; grep -E " /data | /mnt/bulk " /proc/mounts'
load_web >/dev/null
t "conteneur restart=always cree sur disque" '^[0-9a-f]{64}' run_web
KEY1=$(v 'ssh-keygen -lf /data/beretos/ssh/ssh_host_ed25519_key.pub' | awk '{print $2}')
echo "        cle d'hote : $KEY1"

echo "== Bouton power"
echo system_powerdown | python3 -I -c 'import socket,sys,time; s=socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); s.send(sys.stdin.buffer.read()); time.sleep(1)' "$T/monitor"
t "extinction par bouton" '^eteint' wait_off 150
t "extinction propre (journal serie)" 'Power down' grep -E 'beretos: arret|Power down|Unable|EXT4-fs.*error' "$T/serial.log"

echo "== Demarrage 3 : a froid, horloge de nouveau en 2009"
net
boot
t "sante a froid" '"ok":true,"clock":"pc"' wait_posts 1 300
t "systeme de fichiers propre" 'clean' v 'cat /var/log/fsck.log'
t "cle d'hote conservee" 'identique' v "[ \"\$(ssh-keygen -lf /data/beretos/ssh/ssh_host_ed25519_key.pub | awk '{print \$2}')\" = '$KEY1' ] && echo identique"
t "conteneur restart=always relance" 'web Up' v 'sleep 10; podman ps --format "{{.Names}} {{.Status}}"'
t "port publie apres redemarrage" 'bonjour' curl -sS -m 30 "http://$IP:8080/"

echo "== Chien de garde : on gele son processus"
n=$(posts)
v 'kill -STOP $(pidof watchdog)' >/dev/null
t "reinitialisation materielle puis retour sain" "POST" sh -c "i=0; while [ \$(grep -c ' POST ' '$T/net.log') -le $n ] && [ \$i -lt 400 ]; do sleep 1; i=\$((i+1)); done; [ \$(grep -c ' POST ' '$T/net.log') -gt $n ] && grep ' POST ' '$T/net.log' | tail -1; echo attente=\${i}s"
v poweroff >/dev/null
t "extinction par la commande poweroff" '^eteint' wait_off 150

echo "== Demarrage 4 : DHCP absent 45 s, serveur d'heure absent 100 s"
net 45 100
boot
t "DHCP obtenu apres attente, sante avec clock=none" '"ok":true,"clock":"none"' wait_posts 1 400
v poweroff >/dev/null
wait_off 150 >/dev/null

kill "$QPID" 2>/dev/null
kill "$NETPID" 2>/dev/null
echo "== $PASS reussis, $FAIL echecs"

#!/bin/bash
# essai-pc.sh <beretos.efi> [dossier des .exe d'essai] : l'image generale demarre-t-elle comme sur un PC quelconque ?
# Cle USB simulee (FAT, EFI/BOOT/BOOTX64.EFI et authorized_keys), micrologiciel UEFI, sans KVM. Deux demarrages du meme disque :
# Emulation a un seul fil : a plusieurs, QEMU 6.2 se trompe quand le noyau modifie son code (Oops int3), un vrai processeur non.
# Intel de 2008 avec disque SATA et carte e1000, puis AMD EPYC avec disque NVMe et carte virtio.
set -eu
E=$(realpath "$1") X=${2:-} P=${PORT:-2295}
W=$(mktemp -d "${TMPDIR:-/dev/shm}/essai-pc.XXXX"); Q=; trap 'kill $Q 2>/dev/null; rm -rf -- "${W:?}"' EXIT
mkdir -p "$W/cle/EFI/BOOT" "$W/d"; cp "$E" "$W/cle/EFI/BOOT/BOOTX64.EFI"
ssh-keygen -q -t ed25519 -N '' -f "$W/k"; cp "$W/k.pub" "$W/cle/authorized_keys"
/sbin/mke2fs -q -t ext4 -L BERETOS_DATA -E root_owner=0:0 -d "$W/d" "$W/disque" 3G
O=/usr/share/OVMF; cp $O/OVMF_VARS_4M.fd "$W/vars"
s() { ssh -i "$W/k" -p "$P" -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=15 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR root@127.0.0.1 "$@"; }
demarrer() { # processeur carte disque...
	local c=$1 n=$2 t=$SECONDS; shift 2
	qemu-system-x86_64 -machine q35 -accel tcg,thread=single -cpu "$c" -smp 4 -m 3072 -display none -serial "file:$W/serie" -no-reboot \
		-drive "if=pflash,format=raw,readonly=on,file=$O/OVMF_CODE_4M.fd" -drive "if=pflash,format=raw,file=$W/vars" \
		-blockdev "driver=vvfat,node-name=cle,dir=$W/cle,label=BERETOS_USB,rw=off,read-only=on" -device qemu-xhci -device usb-storage,drive=cle,bootindex=0 \
		-drive "file=$W/disque,format=raw,if=none,id=d" "$@" -nic "user,model=$n,hostfwd=tcp:127.0.0.1:$P-:22" 2>> "$W/qemu" & Q=$!
	until s true 2> "$W/err"; do
		kill -0 $Q 2>/dev/null && [ $((SECONDS - t)) -lt 400 ] || { echo "RATE : pas de SSH ($c)"; cat "$W/err"; tail -c 2500 "$W/serie"; exit 1; }
		sleep 1
	done
	echo "== $c, $n : SSH apres $((SECONDS - t)) s (emulation), $(s 'cat /etc/beretos-version')"
}
ko=0
voir() { # nom motif commande : la sortie doit contenir le motif
	local r; r=$(s "$3" 2>&1) || true
	if grep -qE -- "$2" <<< "$r"; then echo "ok   $1 : $(tail -1 <<< "$r" | cut -c1-110)"; else ko=$((ko + 1)); echo "RATE $1 : $(tail -5 <<< "$r")"; fi
}
demarrer Nehalem e1000 -device ide-hd,drive=d
s 'until [ -s /run/beretos/boot_ms ] && [ -e /proc/sys/fs/binfmt_misc/exe ]; do sleep 1; done'
voir "disque de donnees" 'disque' 'cat /run/beretos/storage'
voir "gardien en marche" '[0-9]' 'pgrep -f "^gardien garde"'
voir "base de Podman en memoire" '/run/beretos' 'podman info -f "{{.Store.GraphRoot}}"; ls /run/beretos/podman/db.sql'
voir "option inconnue refusee" 'inconnue' 'beretos-options nimporte oui'
voir "mauvaise valeur refusee" 'valeurs possibles' 'beretos-options son peut-etre'
voir "liste des options" 'veille' 'beretos-options'
voir "acces IA" 'beretos' "echo '{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\"}}' | beretos-mcp"
voir "acces IA coupe par l'option" 'coupe' 'beretos-options ia non; beretos-mcp < /dev/null; beretos-options ia oui'
if [ -n "$X" ]; then
	tar -C "$X" -cf - console.exe attente.exe | s 'mkdir -p /data/exe; tar -C /data/exe -xf -; chmod 755 /data/exe/*; chown -R 1000:1000 /data/exe'
	voir ".exe lance par le noyau" 'arg 2 = \[deux mots\]' 'cd /data/exe; ./console.exe un "deux mots"'
	voir ".exe par find" 'arg 1' 'find /data/exe -name console.exe -exec {} un \;'
	voir ".exe refuse une fois l'option coupee" 'coupe-ok' 'beretos-options exe non; cd /data/exe; busybox env ./console.exe un > /dev/null 2>&1 || echo coupe-ok; beretos-options exe oui'
	voir "attentes de Windows" 'quatre signaux colles : 4' '/data/exe/attente.exe'
fi
voir "conteneur" 'bonjour' 'podman run --rm --network none docker.io/library/alpine echo bonjour'
voir "API Docker" 'ApiVersion' 'curl -s --unix-socket /run/docker.sock http://d/version 2>/dev/null || printf "GET /version HTTP/1.0\r\n\r\n" | nc local:/run/docker.sock 2>/dev/null || python3 -c "import socket;s=socket.socket(1);s.connect(\"/run/docker.sock\");s.sendall(b\"GET /version HTTP/1.0\r\n\r\n\");print(s.recv(4000)[-900:])"'
s 'podman run -d --name toujours --restart always docker.io/library/alpine sleep 100000; podman run -d --name sauf --restart unless-stopped docker.io/library/alpine sleep 100000; podman run -d --name arrete --restart unless-stopped docker.io/library/alpine sleep 100000; podman stop -t 0 arrete; podman run -d --name jamais docker.io/library/alpine sleep 100000' > /dev/null 2>&1
s 'beretos-options profil serveur; reboot' > /dev/null 2>&1 || true
for _ in $(seq 240); do kill -0 $Q 2>/dev/null || break; sleep 1; done
kill -0 $Q 2>/dev/null && { echo "RATE : la machine ne s'arrete pas"; ko=$((ko + 1)); kill $Q; }
demarrer EPYC virtio-net-pci -device nvme,drive=d,serial=essai
s 'i=0; until [ "$(podman ps -q | wc -l)" -ge 2 ] || [ $i -ge 200 ]; do sleep 1; i=$((i + 1)); done; sleep 2'
voir "conteneurs relances apres redemarrage" '^sauf toujours $' 'podman ps --format "{{.Names}}" | sort | tr "\n" " "; echo'
voir "options gardees" '^non' 'beretos-options exe'
voir "exe coupe au demarrage" 'absent' 'sleep 3; [ -e /proc/sys/fs/binfmt_misc/exe ] || echo absent'
voir "bureau coupe" 'absent' 'pidof beretos-bureau || echo absent'
voir "son non charge" 'absent' 'lsmod | grep snd_hda_intel || echo absent'
voir "gardien et sante dorment au repos" '^0$' 'pidof podman > /dev/null && sleep 20; c() { for p in $(pgrep -f "^gardien garde"); do awk "{print \$14 + \$15}" /proc/$p/stat; done; }; a=$(c); sleep 10; b=$(c); [ $((b - a)) -le 1 ] && ! pidof podman > /dev/null && echo 0 || echo "$((b - a)) tics, podman : $(pidof podman)"'
voir "memoire du systeme au repos" 'Mio' "free -m | awk '/^Mem/ {print \$3 \" Mio utilises (deux conteneurs compris)\"}'"
[ $ko = 0 ] && echo "TOUT EST BON" || { echo "$ko rates"; s 'cat /var/log/gardien.log /var/log/restart.log; dmesg | grep beretos: | tail -30'; exit 1; }

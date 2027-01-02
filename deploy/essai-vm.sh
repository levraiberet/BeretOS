#!/bin/bash
# Verifie dans QEMU qu'une racine demarre et accepte une cle SSH (cle jetable ajoutee a la volee).
# Avec LOGICIELS=<logiciels.sqsh> : disque de donnees et carte son en plus ; SUITE=<script> : execute dans la VM
# (dossier du script copie dans /tmp/essai, resultats recuperes dans SORTIE).
# LIGNE=<options du noyau> : les memes que l'image a essayer. SERIE=<fichier> : garde la console.
# Usage : essai-vm.sh <rootfs.cpio.zst> [port]      A lancer sur un PC Linux x86-64 AVANT tout envoi sur le mini PC.
set -eu
R=$(realpath "$1") P=${2:-2291} K=${KERNEL:-$(ls "$HOME"/beretos/out02/bzImage)}
W=$(mktemp -d); trap 'kill $Q 2>/dev/null; [ -z "${SERIE:-}" ] || cp "$W/serie" "$SERIE"; rm -rf -- "${W:?}"' EXIT
ssh-keygen -q -t ed25519 -N '' -f "$W/k"
mkdir -p "$W/x/etc/ssh"; cp "$W/k.pub" "$W/x/etc/ssh/authorized_keys"; chmod 600 "$W/x/etc/ssh/authorized_keys"
(cd "$W/x" && echo etc/ssh/authorized_keys | cpio -o -H newc -R 0:0 --quiet) > "$W/x.cpio"
cp "$R" "$W/initrd"; truncate -s %4 "$W/initrd"; cat "$W/x.cpio" >> "$W/initrd"
X=()
if [ -n "${LOGICIELS:-}" ]; then
	mkdir -p "$W/d/logiciels"; ln "$LOGICIELS" "$W/d/logiciels/logiciels.sqsh" 2>/dev/null || cp "$LOGICIELS" "$W/d/logiciels/logiciels.sqsh"
	/sbin/mke2fs -q -t ext4 -L BERETOS_DATA -E root_owner=0:0 -d "$W/d" "$W/disque" 4G
	X=(-drive "file=$W/disque,format=raw,if=virtio" -audiodev "wav,id=son,path=${SORTIE:-$W}/son.wav" -device intel-hda -device hda-output,audiodev=son)
fi
# Noyau compile pour Skylake : il faut -cpu max. Sans KVM, compter environ une minute.
qemu-system-x86_64 -machine q35 -accel tcg,thread=multi -cpu max,vendor=GenuineIntel,family=6,model=158,stepping=9 -m ${MEMOIRE:-2048} -smp ${COEURS:-2} "${X[@]}" -kernel "$K" -initrd "$W/initrd" -append "console=ttyS0 panic=10 beretos.noreboot ${LIGNE:-}" \
	-nic user,model=e1000e,hostfwd=tcp:127.0.0.1:$P-:22 -display none -serial "file:$W/serie" -no-reboot & Q=$!
s() { ssh -i "$W/k" -p "$P" -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=3 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR root@127.0.0.1 "$@"; }
for _ in $(seq 1 120); do
	if s true 2>"$W/err"; then
		s 'cat /etc/beretos-version /run/beretos/boot_ms; stat -c "racine %a" /; mount | head -3; podman info >/dev/null && echo podman ok; lsmod | wc -l'
		echo "OK : cle SSH acceptee"
		[ -n "${SUITE:-}" ] || exit 0
		tar -C "$(dirname "$SUITE")" -cf - . | s 'mkdir -p /tmp/essai; tar -C /tmp/essai -xf -'
		until s "test -s /run/beretos/boot_ms"; do sleep 2; done
		s "sh /tmp/essai/$(basename "$SUITE")"; r=$?
		s 'tar -C /tmp/essai/sortie -cf - . 2>/dev/null' | tar -C "$SORTIE" -xf - 2>/dev/null || true # une suite peut ne rien laisser
		exit $r
	fi
	kill -0 $Q 2>/dev/null || { echo "RATE : la VM s'est arretee"; tail -c 1500 "$W/serie"; exit 1; }
	sleep 1
done
echo "RATE : $(tail -1 "$W/err")"; tail -5 "$W/serie"; exit 1

#!/bin/bash
# Mise a jour avec essai et retour, en vrai, dans une VM UEFI (OVMF). A lancer sur un PC Linux x86-64 apres construire.sh.
# Quatre cas : signature etrangere refusee ; version qui plante -> l'ancienne revient seule ; bonne version adoptee ; retour arriere.
set -eu
B=$HOME/beretos P=${1:-2297}; T=$B/vm/maj; rm -rf -- "${T:?}"; mkdir -p "$T"; cd "$T"
Q= AVANT=; trap 'kill $Q 2>/dev/null; rm -f -- "$T"/*.efi "$T"/disque "$T"/*.cpio "$T"/initrd*' EXIT
ssh-keygen -q -t ed25519 -N '' -f k; ssh-keygen -q -t ed25519 -N '' -f autre
image() { # image nom version [plante]
	rm -rf x; mkdir -p x/etc/ssh; cp k.pub x/etc/ssh/authorized_keys; chmod 600 x/etc/ssh/authorized_keys; echo "$2" > x/etc/beretos-version
	l="etc/ssh/authorized_keys etc/beretos-version"
	if [ -n "${3:-}" ]; then printf '#!/bin/sh\necho version cassee > /dev/console\nexit 1\n' > x/init; chmod 755 x/init; l="$l init"; fi
	(cd x && printf '%s\n' $l | cpio -o -H newc -R 0:0 --quiet) | zstd -q > x.cpio
	cp "$B/out02/rootfs.cpio.zst" initrd; cat x.cpio >> initrd
	MODE=uki KERNEL=$B/out02/bzImage ROOTFS=$T/initrd EFI=$T/$1.efi CMDLINE="console=ttyS0 panic=10 beretos.noreboot" bash "$B/src02/deploy/make_efi.sh" > $1.log 2>&1 || { tail -5 $1.log; exit 1; }
}
image a 1-ancienne; image c 2-cassee x; image b 3-bonne
truncate -s 3G disque; cp /usr/share/OVMF/OVMF_VARS.fd vars.fd
vm() { # vm [options] : (re)lance ; les redemarrages internes restent dans la meme VM
	[ -z "$Q" ] || { kill $Q 2>/dev/null; wait $Q 2>/dev/null || true; }
	qemu-system-x86_64 -machine q35 -accel tcg,thread=multi -cpu max,vendor=GenuineIntel,family=6,model=158,stepping=9 -m 2048 -smp 4 \
		-drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE.fd -drive if=pflash,format=raw,file=vars.fd \
		-drive file=disque,format=raw,if=virtio -nic user,model=e1000e,hostfwd=tcp:127.0.0.1:$P-:22 -vga none -display none -serial file:serie "$@" & Q=$!
}
s() { ssh -i k -p "$P" -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=3 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR root@127.0.0.1 "$@"; }
attend() { for _ in $(seq 150); do [ -z "$(s "[ \"\$(cat /etc/beretos-version)\" = '$1' ] && [ \"\$(cat /proc/sys/kernel/random/boot_id)\" != '$AVANT' ] && [ -s /run/beretos/boot_ms ] && echo oui" 2>/dev/null)" ] || return 0; sleep 1; done; echo "RATE : $1 n'est pas venue"; tail -c 800 serie; exit 1; }
dit() { echo "$(date +%T) $*"; }
relance() { AVANT=$(s cat /proc/sys/kernel/random/boot_id); s 'sync; (sleep 1; reboot) > /dev/null 2>&1 &' || true; }
envoie() { s 'mkdir -p /data/maj; rm -f /data/maj/*'; ssh-keygen -q -Y sign -f "$2" -n beretos-maj "$1.efi" 2>/dev/null; s "cat > /data/maj/beretos-$1.efi" < $1.efi; s "cat > /data/maj/beretos-$1.efi.sig" < $1.efi.sig; rm -f $1.efi.sig; }
vm -kernel a.efi; attend 1-ancienne; dit "demarrage direct"
s 'beretos-disk init /dev/vda --yes > /dev/null 2>&1 && cat > /tmp/a.efi && beretos-disk install /tmp/a.efi $(sha256sum /tmp/a.efi | cut -d" " -f1)' < a.efi
s sync; vm; attend 1-ancienne; dit "OK demarrage depuis le disque : $(s 'beretos-maj etat' | tr '\n' ' ')"
envoie b autre; if s 'beretos-maj essai'; then dit "RATE signature etrangere acceptee"; exit 1; else dit "OK signature etrangere refusee"; fi
s 'xxd -p /sys/firmware/efi/efivars/BootNext* 2>/dev/null' && dit "RATE BootNext pose malgre le refus"
envoie c k; s 'beretos-maj essai'; relance; attend 1-ancienne
grep -aq "version cassee" serie && dit "OK version cassee essayee, puis l'ancienne est revenue seule" || { dit "RATE la version cassee n'a pas ete essayee"; exit 1; }
envoie b k; dit "etat : $(s 'beretos-maj etat' | tr '\n' ' ')"; s 'beretos-maj essai'; relance; attend 3-bonne; sleep 25
dit "etat : $(s 'beretos-maj etat; ls /data/maj | wc -l' | tr '\n' ' ')"
note() { [ "$(s cat /data/beretos/maj-adoptee)" = "$(sha256sum < $1.efi | cut -d' ' -f1)" ] && dit "OK annonce en attente : $1" || dit "RATE annonce $1"; } # pas de serveur dans la VM
note b
relance; attend 3-bonne; dit "OK bonne version adoptee, encore la au demarrage suivant"
s 'beretos-maj retour'; relance; attend 1-ancienne; sleep 25; note a; dit "OK retour arriere : $(s 'beretos-maj etat' | tr '\n' ' ')"

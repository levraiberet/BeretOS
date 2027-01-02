#!/bin/sh
# Construit ~/beretos/out/rootfs.cpio.zst sans sudo (Alpine + apk.static dans un
# espace de noms utilisateur). Entrees : overlay/, mkcpio.py, authorized_keys
# (cle PUBLIQUE uniquement). Variable : VERSION.
# Les suppressions visent toutes des chemins ancres sous ~/beretos/rootfs/work.
set -eu
umask 022
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-${HOME:?}/beretos/out}
BRANCH=v3.25
MIRROR=https://dl-cdn.alpinelinux.org/alpine/$BRANCH
MINI=alpine-minirootfs-3.25.1-x86_64.tar.gz
APKSTATIC=apk-tools-static-3.0.15-r0.apk
# Cle de signature des versions Alpine (Natanael Copa)
FPR=0482D84022F52DF1C4E7CD43293ACD0907D9495A
VERSION=${VERSION:-0.1.0-$(date -u +%Y%m%d%H%M)}

PACKAGES="alpine-baselayout busybox bash
 podman crun conmon netavark aardvark-dns nftables catatonit podman-compose
 openssh-server openssh-sftp-server openssh-keygen openssh-client-common ca-certificates-bundle
 libdrm wpa_supplicant wireless-regdb e2fsprogs sfdisk blkid lsblk mount nvme-cli smartmontools font-terminus"

W=${HOME:?}/beretos/rootfs/work
DL=${HOME:?}/beretos/rootfs/dl
R=$W/root
mkdir -p "$DL/cache" "$OUT"
rm -rf -- "${HOME:?}/beretos/rootfs/work"
mkdir -p "$R"

get() { [ -s "$DL/$2" ] || { curl -sSfL -o "$DL/$2.tmp" "$1" && mv "$DL/$2.tmp" "$DL/$2"; }; }

# 1. Chaine de confiance : GPG -> minirootfs -> cles APK -> apk.static
get $MIRROR/releases/x86_64/$MINI $MINI
get $MIRROR/releases/x86_64/$MINI.asc $MINI.asc
get $MIRROR/releases/x86_64/$MINI.sha256 $MINI.sha256
get https://alpinelinux.org/keys/ncopa.asc ncopa.asc
get $MIRROR/main/x86_64/$APKSTATIC $APKSTATIC
(cd "$DL" && sha256sum -c $MINI.sha256)
export GNUPGHOME=$W/gnupg
mkdir -m 700 "$GNUPGHOME"
gpg -q --import "$DL/ncopa.asc"
gpg --status-fd 1 --verify "$DL/$MINI.asc" "$DL/$MINI" 2>/dev/null | grep -q "^\[GNUPG:\] VALIDSIG $FPR " ||
	{ echo "signature GPG du minirootfs invalide" >&2; exit 1; }
gpgconf --kill all 2>/dev/null || true
mkdir "$W/mini" "$W/apk"
tar -xzf "$DL/$MINI" -C "$W/mini" ./etc/apk/keys
tar -xzf "$DL/$APKSTATIC" -C "$W/apk" 2>/dev/null
KEY=alpine-devel@lists.alpinelinux.org-6165ee59.rsa.pub
openssl dgst -sha256 -verify "$W/mini/etc/apk/keys/$KEY" \
	-signature "$W/apk/sbin/apk.static.SIGN.RSA.sha256.$KEY" "$W/apk/sbin/apk.static"

[ "${1:-}" != --outils ] || exit 0 # les autres scripts ont besoin d'apk.static avant la premiere image

# 2. Installation (apk verifie les signatures des index et des paquets)
printf '%s\n' $MIRROR/main $MIRROR/community > "$W/repositories"
apk() {
	unshare -Ur "$W/apk/sbin/apk.static" --root "$R" --arch x86_64 --keys-dir "$W/mini/etc/apk/keys" \
		--repositories-file "$W/repositories" --cache-dir "$DL/cache" "$@"
}
# Seule erreur toleree : le changement de proprietaire impossible sans vrai root.
apk --initdb add $PACKAGES > "$W/apk.log" 2>&1 || true
if grep -E '^(ERROR|WARNING)' "$W/apk.log" | grep -v 'failed to preserve .*: owner'; then
	echo "echec apk, voir $W/apk.log" >&2; exit 1
fi
apk info -v | sort > "$W/packages.txt"
for p in $PACKAGES; do
	grep -q "^$p-[0-9]" "$W/packages.txt" || { echo "paquet absent : $p" >&2; exit 1; }
done


# 4. Elagage : outils inutiles en root seul, puis bibliotheques orphelines
(
	cd "${HOME:?}/beretos/rootfs/work/root"
	cp ./lib/firmware/regulatory.db "$W/"; rm -rf ./boot ./lib/firmware; mkdir -p ./lib/firmware; mv "$W/regulatory.db" ./lib/firmware/
	rm -f ./sbin/eapol_test ./sbin/wpa_passphrase
	rm -f ./usr/libexec/podman/rootlessport ./usr/bin/passt* ./usr/bin/pasta* ./usr/bin/pesto \
		./usr/bin/gpg* ./usr/bin/dirmngr* ./usr/bin/pinentry* ./usr/bin/kbxutil ./usr/bin/watchgnupg \
		./usr/sbin/smartd ./usr/sbin/update-smart-drivedb
	rm -rf ./usr/libexec/keyboxd ./usr/libexec/scdaemon ./usr/libexec/gpg-* ./usr/share/gnupg ./usr/share/man \
		./usr/lib/girepository-1.0 ./usr/share/apk ./etc/apk ./lib/apk ./usr/lib/apk ./var/cache/apk \
		./usr/lib/python3*/ensurepip ./usr/lib/python3*/idlelib ./usr/lib/python3*/tkinter \
		./usr/lib/python3*/turtledemo ./usr/lib/python3*/pydoc_data ./usr/lib/python3*/venv \
		./usr/lib/python3*/config-* ./usr/lib/engines-3 ./usr/lib/ossl-modules
	find . -name __pycache__ -type d -prune -exec rm -rf {} +
	# Une seule police, grande, pour l'ecran d'etat.
	zcat ./usr/share/consolefonts/ter-132b.psf.gz > ./ter-132b.psf
	rm -rf ./usr/share/consolefonts ./usr/share/fonts
	mkdir -p ./usr/share/consolefonts
	mv ./ter-132b.psf ./usr/share/consolefonts/
)
# Bureau (bureau/build.sh), avant l'elagage pour garder les bibliotheques qu'il utilise.
install -D -m 755 "$OUT/bureau/beretos-bureau" "$R/usr/bin/beretos-bureau"
install -m 755 "$OUT/conteneurs/gardien" "$R/usr/bin/gardien" # conteneurs/build.sh
install -m 755 "$OUT/conteneurs/beretos-mcp" "$R/usr/bin/beretos-mcp" # ia/mcp.c
install -D -m 755 "$OUT/conteneurs/beretos-bios" "$R/usr/sbin/beretos-bios" # bios/bios.c
install -m 755 "$OUT/conteneurs/beretos-flamme" "$R/usr/sbin/beretos-flamme" # mesure/flamme.c
install -m 755 "$OUT/conteneurs/borne" "$R/usr/bin/borne" # services sans droits (conteneurs/borne.c)
install -m 755 "$OUT/bureau/passerelle" "$R/usr/bin/passerelle" # programmes Windows (passerelle/build.sh)
install -m 755 "$OUT/bureau/passerelle32" "$R/usr/bin/passerelle32" # les memes en 32 bits, dont la plupart des installateurs
[ ! -f "$OUT/bureau/passerelle-gl" ] || install -D -m 755 "$OUT/bureau/passerelle-gl" "$R/usr/lib/beretos/passerelle-gl" # variante 3D (Mesa des logiciels)
install -D -m 755 "$OUT/bureau/passerelle-tls" "$R/usr/lib/beretos/passerelle-tls" # HTTPS de la passerelle, avec la libssl du systeme
mkdir -p "$R/usr/share/beretos"
install -m 644 "$OUT"/bureau/*.ttf "$OUT"/bureau/clavier.xkb "$OUT"/bureau/icones.bin "$R/usr/share/beretos/"
python3 -I "$HERE/prune_libs.py" "$R"

# 5. Fichiers BeretOS
cp -a "$HERE/overlay/." "$R/"
# Plages d'identifiants pour --userns=auto
for f in subuid subgid; do echo containers:2147483647:2147483648 > "$R/etc/$f"; done
mkdir -p "$R/etc/containers/containers.conf.d"
chmod 755 "$R"/usr/lib/beretos/time.sh "$R/init" "$R/sbin/beretos-init" "$R"/usr/lib/beretos/*.sh "$R/usr/sbin/beretos-disk" "$R/usr/sbin/beretos-maj" "$R/usr/sbin/beretos-affichage" "$R/usr/sbin/beretos-veille" "$R/usr/sbin/beretos-led" "$R/usr/sbin/beretos-acces" "$R/usr/sbin/beretos-options" "$R/usr/sbin/beretos-ia" "$R/usr/sbin/beretos-parefeu" "$R/usr/sbin/wifi" "$R/usr/bin/atelier" "$R/usr/bin/beretos" \
	"$R/usr/bin/beretos-info" "$R/usr/bin/docker-compose" "$R/etc/acpi/PWRF/00000080"
ln -sf podman "$R/usr/bin/docker"
echo "$VERSION" > "$R/etc/beretos-version"
echo beretos > "$R/etc/hostname"
date -u +%F > "$R/etc/beretos-build-date"
# Horloge en retard au demarrage : e2fsck ne doit pas s'arreter pour autant.
printf '[options]\nbroken_system_clock = 1\n' > "$R/etc/e2fsck.conf"
printf '127.0.0.1 localhost beretos\n::1 localhost\n' > "$R/etc/hosts"
cp "$W/packages.txt" "$R/etc/beretos-packages"
sed -i 's|^\(root:.*\):/bin/sh$|\1:/bin/bash|' "$R/etc/passwd"
sed -i 's|^root:[^:]*:|root:*:|' "$R/etc/shadow"
chmod 640 "$R/etc/shadow"
if [ "${PROFIL:-pc}" = pc ]; then
	: > "$W/authorized_keys" # image publique : aucune cle, l'utilisateur pose la sienne sur la cle USB
else
	cp "$HERE/authorized_keys" "$W/authorized_keys" 2>/dev/null || { echo "Il manque rootfs/authorized_keys : y copier VOTRE cle publique SSH (voir README.md)." >&2; exit 1; }
	grep -q '^ssh-' "$W/authorized_keys" && ! grep -q PRIVATE "$W/authorized_keys"
fi
install -m 600 "$W/authorized_keys" "$R/etc/ssh/authorized_keys"
chmod 700 "$R/root"
rm -f "$R/var/log/apk.log"
mkdir -p "$R/data" "$R/mnt/bulk" "$R/newroot" "$R/var/empty" "$R/var/tmp"
: > "$R/etc/motd"
# Micrologiciel de la carte Wi-Fi Intel 8265 et 8260 seulement (le paquet complet pese 140 Mo).
apk fetch -o "$DL/cache" linux-firmware-intel >/dev/null
mkdir -p "$R/lib/firmware"
for f in 8265-36 8000C-36; do
	tar -xzOf "$(ls -t "$DL"/cache/linux-firmware-intel-*.apk | head -1)" "lib/firmware/intel/iwlwifi/iwlwifi-$f.ucode.zst" 2>/dev/null |
		zstd -dcq > "$R/lib/firmware/iwlwifi-$f.ucode"
	[ -s "$R/lib/firmware/iwlwifi-$f.ucode" ]
done
# Modules du noyau BeretOS (livres par kernel/build.sh).
if [ -f "$OUT/modules.tar.zst" ]; then
	zstd -dcq "$OUT/modules.tar.zst" | tar -x -C "$R"
	# Modules et noyau doivent etre de la meme version.
	if [ -f "$OUT/kernel.release" ] && [ ! -f "$R/lib/modules/$(cat "$OUT/kernel.release")/modules.dep" ]; then
		echo "modules.tar.zst ne correspond pas a kernel.release" >&2; exit 1
	fi
fi
chmod -R u+rwX "$R"
# Jamais d'ecriture pour le groupe (sshd le refuse), sauf dossiers sticky.
find "$R" ! -type l -perm /022 ! -perm -1000 -exec chmod go-w {} +

# Une fin de ligne Windows dans un script empeche le demarrage ("sh: applet not found") : on refuse l'image.
CR=$(grep -rlI "$(printf '\r')\$" "$HERE/overlay" || true)
[ -z "$CR" ] || { echo "fins de ligne Windows : $CR" >&2; exit 1; }

# 6. Archive : /usr, modules et micrologiciels dans une image compressee, montee par /init
mv "$R/lib/modules" "$R/lib/firmware" "$R/usr/lib/"
ln -s ../usr/lib/modules "$R/lib/modules"; ln -s ../usr/lib/firmware "$R/lib/firmware"
mksquashfs "$R/usr" "$R/usr.sqsh" -comp zstd -Xcompression-level 19 -b 256K -all-root -noappend -no-progress -quiet
rm -rf "${R:?}/usr"; mkdir "$R/usr"
python3 -I "$HERE/mkcpio.py" "$R" "$W/rootfs.cpio"
zstd -19 -T${JOBS:-4} -q -f "$W/rootfs.cpio" -o "$OUT/rootfs.cpio.zst"
mv "$W/rootfs.cpio" "$OUT/rootfs.cpio"
echo "$VERSION" > "$OUT/rootfs.version"
cp "$W/packages.txt" "$OUT/rootfs.packages"
(cd "$OUT" && sha256sum rootfs.cpio.zst > rootfs.cpio.zst.sha256)
echo "version $VERSION"
du -sh "$R"
ls -l "$OUT"/rootfs.cpio*

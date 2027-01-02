#!/bin/bash
# Sur un PC Linux x86-64 : construit logiciels.sqsh (outils de developpement, Firefox), lu a la demande depuis le SSD du mini PC.
set -e
D=$(cd "$(dirname "$0")" && pwd) A=${HOME:?}/beretos/atelier W=${HOME:?}/beretos/rootfs/work
mkdir -p "$A"; cd "$A"; R=$A/racine
if ! cmp -s "$D/paquets.txt" fait.txt; then
	rm -rf -- "${R:?}"
	unshare -Ur "$W/apk/sbin/apk.static" --arch x86_64 --root "$R" --keys-dir "$W/mini/etc/apk/keys" --repositories-file "$W/repositories" \
		--cache-dir "$HOME/beretos/bureau/dl" --initdb add $(cat "$D/paquets.txt") > apk.log 2>&1 || true # scripts sans chroot : erreurs benignes
	! grep -E "unable to select|BAD" apk.log
	cp "$D/paquets.txt" fait.txt
fi
cp "$W/repositories" "$R/etc/apk/repositories"
# Seule erreur : proprietaire "games" des scores d'Emacs, impossible sans root. Sans cela "apk add" afficherait "1 error" a chaque fois.
sed -i '/^f:/d' "$(ls "$R"/usr/lib/apk/db/installed "$R"/lib/apk/db/installed 2>/dev/null | head -1)"
ln -sf firefox-esr "$R/usr/bin/firefox"
mkdir -p "$R/usr/lib/firefox-esr/distribution/extensions" "$R/data" "$R/run" "$R/mnt/ancien" "$R/mnt/bulk"
cp -r "$D/racine/." "$R/"
chmod 755 "$R"/usr/local/bin/*
for c in podman docker docker-compose podman-compose beretos beretos-info beretos-disk wifi atelier reboot poweroff halt; do ln -sf hote "$R/usr/local/bin/$c"; done
grep -q beretos "$R/etc/vim/vimrc" || echo 'source /etc/vim/vimrc.beretos' >> "$R/etc/vim/vimrc"
grep -q '^beret:' "$R/etc/passwd" || { echo 'beret:x:1000:1000:beret:/data/firefox:/bin/sh' >> "$R/etc/passwd"; echo 'beret:x:1000:' >> "$R/etc/group"; }
# Firefox en francais : module officiel de la meme version, empreinte publiee par Mozilla.
V=$(sed -n 's/^Version=//p' "$R/usr/lib/firefox-esr/application.ini") M=https://archive.mozilla.org/pub/firefox/releases
if [ ! -s "fr-$V.xpi" ]; then
	curl -sSf -o fr.tmp "$M/${V}esr/linux-x86_64/xpi/fr.xpi"
	h=$(curl -sSf "$M/${V}esr/SHA256SUMS" | awk '$2 == "linux-x86_64/xpi/fr.xpi" {print $1}')
	echo "$h  fr.tmp" | sha256sum -c --quiet; mv fr.tmp "fr-$V.xpi"
fi
cp "fr-$V.xpi" "$R/usr/lib/firefox-esr/distribution/extensions/langpack-fr@firefox.mozilla.org.xpi"
# uBlock Origin : fichier signe d'addons.mozilla.org, version et empreinte epinglees. La politique l'installe,
# Firefox le met ensuite a jour tout seul.
if [ ! -s ublock-1.78.2.xpi ]; then
	curl -sSfL -o ublock.tmp https://addons.mozilla.org/firefox/downloads/file/5456990/ublock_origin-1.78.2.xpi
	echo "8e2ab7a53250b3543318fe5bf98c5017333296b5d24d6070add67142818d10fe  ublock.tmp" | sha256sum -c --quiet; mv ublock.tmp ublock-1.78.2.xpi
fi
cp ublock-1.78.2.xpi "$R/usr/lib/firefox-esr/distribution/ublock-origin.xpi"
cp "$D/politique-firefox.json" "$R/usr/lib/firefox-esr/distribution/policies.json"
rm -f "${R:?}"/usr/share/fonts/noto/NotoSerifCJK-*.ttc # 52 Mo : la version sans empattement couvre les memes caracteres
rm -f logiciels.sqsh
[ "${1:-}" = racine ] || mksquashfs "$R" logiciels.sqsh -comp zstd -Xcompression-level 15 -b 256K -all-root -noappend -no-progress -e essai -e tmp > squashfs.log
ls -l logiciels.sqsh 2>/dev/null || true

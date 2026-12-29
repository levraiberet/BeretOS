# 0.8 dans la VM : programmes Windows (C++, cmd, 3D dans les logiciels du SSD), boutique, reprise des essais utiles de la 0.7.
v() { echo "--- $*"; }
until [ -e /run/beretos/storage.ready ]; do sleep 1; done
F=/tmp/essai/fichiers; T=/data/essai; mkdir -p $T /tmp/essai/sortie; cp -r $F/* $T/; chown -R 1000:1000 $T; cd $T # les .exe tournent sous le compte 1000
v version; cat /etc/beretos-version /run/beretos/boot_ms; ls -l /usr/bin/passerelle /usr/bin/passerelle32 /usr/lib/beretos/passerelle-gl
v C++ comme Windows
for f in msvc/*.exe; do
	n=$(basename $f .exe); case $n in *32*) p=passerelle32;; *) p=passerelle;; esac
	timeout 120 $p $f 2>/tmp/err < ${ENTREE:-$T/msvcp.entree} | tr -d '\r' > /tmp/s; tr -d '\r' < msvc/$n.attendu | cmp -s - /tmp/s && echo "ok $n" || { echo "RATE $n"; head -3 /tmp/err; }
done
v generaux; for f in console fils excpp seh interprete systeme securite ini; do [ -f e64/$f.exe ] || continue; timeout 120 passerelle e64/$f.exe > /tmp/s 2>&1; echo "$f code $? : $(tail -1 /tmp/s | cut -c1-90)"; done
v .msi; atelier true; mkdir -p /data/windows; chown 1000:1000 /data/windows; chmod -R a+rX $T
atelier chroot --userspec=1000:1000 --groups=1000 --skip-chdir / /usr/local/bin/msi installer $T/putty.msi; ls "/data/windows/Program Files/PuTTY" | wc -l
v 3D par le relais; mkdir -p $T/trois && chmod 777 $T/trois; cd $T/trois
for n in gl d3d9 d3d11; do timeout 200 passerelle $T/$n.exe > /tmp/s 2>&1; echo "$n code $?"; tail -3 /tmp/s; done; ls -l $T/trois $T/*.bmp 2>/dev/null; cp $T/trois/*.bmp $T/*.bmp /tmp/essai/sortie/ 2>/dev/null
v boutique; C=/usr/local/share/magasin; atelier sh -c "wc -l < $C/catalogue; ls $C/icones | wc -l; ls $C; sh -n /usr/local/bin/magasin && echo script ok; magasin liste | head -3"
v bureau; beretos-bureau --version 2>&1 | head -2; tail -3 /var/log/bureau.log
v sante; cat /run/beretos/health; dmesg | grep -iE "oops|bug:|call trace|segfault" | head; free -m | head -2

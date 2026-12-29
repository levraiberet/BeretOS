# 0.7 dans la VM : fichiers confies au bureau, .msi, archives, sous les vrais comptes. Les .msi viennent de fichiers/.
v() { echo "--- $*"; }
until [ -e /run/beretos/storage.ready ]; do sleep 1; done
O=/tmp/essai/sortie; mkdir -p $O; T=/data/Téléchargements; mkdir -p $T
v version; cat /etc/beretos-version /run/beretos/boot_ms
atelier true; cp /tmp/essai/fichiers/* $T/; chown -R 1000:1000 $T
v comptes; atelier chroot --userspec=1000:1000 --groups=1000 --skip-chdir / /usr/bin/id -u
v pont; ls -l /run/beretos/wl/
u() { atelier chroot --userspec=1000:1000 --groups=1000 --skip-chdir / env WAYLAND_DISPLAY=/run/beretos/wl/wayland-0 "$@"; }
j() { python3 -I /tmp/essai/shot.py "$1" 2>/dev/null || atelier python3 -I /tmp/essai/shot.py "$1"; }
v exe; u gio open "file://$T/sqlite3.exe"; sleep 25; j 1-exe
v msi; u ouvrir $T/putty.msi; sleep 25; j 2-msi
v installation msi; mkdir -p /data/windows; chown 1000:1000 /data/windows
u /usr/local/bin/msi installer $T/putty.msi; ls -ln "/data/windows/Program Files/PuTTY" | head -4
v refus hors dossiers; u ouvrir /etc/passwd; sleep 2; j 3-refus
v refus bac a sable; atelier setpriv --reuid=1000 --regid=1000 --clear-groups --no-new-privs env WAYLAND_DISPLAY=/run/beretos/wl/wayland-0 ouvrir $T/note16.txt; sleep 2; j 4-refus
v archive; cd /tmp; mkdir -p z; echo salut > z/été.txt; atelier archive zip $T/a.zip /tmp z; atelier archive extraire $T/a.zip $T/sorti; echo "code $?"; ls -lnR $T/sorti
printf 'x\n' | gzip > $T/s.txt.gz; atelier archive extraire $T/s.txt.gz $T/s; echo "code $?"; cat $T/s/s.txt
echo rate > $T/faux.zip; atelier archive extraire $T/faux.zip $T/f; echo "code $?"
v bureau; ps | grep '[b]eretos-bureau'; grep VmRSS /proc/$(pidof beretos-bureau)/status; tail -5 /var/log/bureau.log
v sante; cat /run/beretos/health; dmesg | grep -iE "oops|bug:|call trace|segfault" | head

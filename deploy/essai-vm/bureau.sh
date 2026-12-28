# Dans la VM : bureau sans ecran (compile pour processeur generique), vrai Firefox du SSD, son joue et enregistre par QEMU.
v() { echo "--- $*"; }
until [ -e /run/beretos/storage.ready ]; do sleep 1; done
S=/tmp/essai/sortie; mkdir -p $S; cp /tmp/essai/son.html /data/
killall -q beretos-bureau bureau.sh screen.sh
( /tmp/essai/beretos-bureau --essai > $S/bureau.log 2>&1; echo "bureau termine : $?" >> $S/bureau.log ) > /dev/null 2>&1 &
sleep 5
c() { atelier python3 -c 'import socket,sys; s=socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM); s.connect("/run/beretos/bureau.sock"); s.send(sys.argv[1].encode())' "$*"; }
v conf son; cat /run/beretos/asound.conf; ls -l /dev/snd
v apk; atelier apk add alsa-utils 2>&1 | tail -8
v controles; atelier amixer -c0 contents | grep -A3 -iE "beretos|master" | head -12
v lecture directe; atelier timeout 60 speaker-test -D default -c 2 -t sine -f 440 -l 1 2>&1 | tail -2; atelier amixer -c0 contents | grep -A4 BeretOS
v en utilisateur 1000; atelier timeout 60 chroot --userspec=1000:1000 --groups= --skip-chdir / speaker-test -D default -c 2 -t sine -f 880 -l 1 2>&1 | tail -3
v firefox; date +%T; sleep 3; c click 1035 1056
i=0; until [ "$(pidof firefox-esr firefox-esr-bin | wc -w)" -gt 1 ] || [ $i -gt 40 ]; do sleep 2; i=$((i+1)); done; date +%T
sleep 70; c shot $S/a.ppm; sleep 1
c key 29+38; sleep 2; for k in 33 23 38 18 42+52 42+52 42+52 32 16 20 16 42+52 31 24 49 42+51 35 20 50 38 28; do c key $k; done
sleep 40; c shot $S/b.ppm; c click 960 500; sleep 30; c shot $S/c.ppm; sleep 1
ps -o pid,user,args | grep -i '[f]irefox' | cut -c1-110 | head
v memoire; free -m | head -2; tail -5 /tmp/essai/sortie/bureau.log

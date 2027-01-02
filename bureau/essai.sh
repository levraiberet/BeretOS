#!/bin/bash
# Essai sans ecran sur un PC Linux x86-64 : rejoue des actions et prend des captures PNG.
# Usage : essai.sh <scenario.txt> <dossier de sortie>   (une commande par ligne, "wait <s>" pour attendre)
set -eu
SDK=${HOME:?}/beretos/bureau/sdk${ESPACE:+-$ESPACE} M=/tmp/maison${ESPACE:+-$ESPACE} OUT=$(realpath -m "$2") SC=$(realpath "$1")
mkdir -p "$OUT" "$SDK/essai"
cp "$SDK/src/icones.bin" "$SDK/polices/"
rm -rf -- "${HOME:?}"/beretos/atelier/racine$M "${SDK:?}"/essai/* "${SDK:?}/tmp/z" # les essais au hasard y laissent des copies
cp "$SC" "$SDK/essai/scenario"
cp "$(dirname "$0")"/essai-*.py "$SDK/essai/"
mkdir -p "$SDK/src/decode"; cp "$(dirname "$0")/decode/decode.c" "$SDK/src/decode/"; [ -f "$HOME/beretos/v.mp4" ] && { ln -f "$HOME/beretos/v.mp4" "$SDK/essai/v.mp4" 2>/dev/null || cp "$HOME/beretos/v.mp4" "$SDK/essai/v.mp4"; }
unshare -Ur --map-root-user chroot "$SDK" gcc -O2 -o /essai/decode /src/decode/decode.c -l:libturbojpeg.a
if [ "${3:-}" = essai-chaos.py ] || [ "${3:-}" = essai-gel.py ] || [ "${3:-}" = essai-fuite.py ] || [ "${3:-}" = essai-cache.py ] || [ "${3:-}" = essai-suggestion.py ]; then # le client Wayland deraisonnable
	cp "$(dirname "$0")/decode/essai-wl.c" "$SDK/src/decode/"
	unshare -Ur --map-root-user chroot "$SDK" sh -c 'cd /src/decode && X=/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml && wayland-scanner client-header $X xdg-shell-c.h && wayland-scanner private-code $X xdg-shell-c.c && D=/usr/share/wayland-protocols/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml && wayland-scanner client-header $D deco-c.h && wayland-scanner private-code $D deco-c.c && gcc -g -Wall -Wextra -o /essai/essai-wl essai-wl.c xdg-shell-c.c deco-c.c -lwayland-client'
fi
if [ "${3:-}" = essai-suggestion.py ]; then # un vrai bash, celui des logiciels (atelier)
	R=${HOME:?}/beretos/atelier/racine; cp "$R/bin/bash" "$SDK/essai/"; cp "$R"/usr/lib/libreadline.so.8 "$R"/usr/lib/libncursesw.so.6 "$SDK/usr/lib/"
fi
cat > "$SDK/essai/run.py" <<'P'
import os, socket, struct, subprocess, sys, time, zlib
env = dict(os.environ, ASAN_OPTIONS="log_path=/essai/asan:detect_leaks=1", UBSAN_OPTIONS="log_path=/essai/asan:print_stacktrace=1", BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran", BUREAU_WL="/essai/wl/wayland-0", PATH="/essai:/usr/bin:/bin")
p = subprocess.Popen(["/src/beretos-bureau", "--essai"], env=env)
import atexit; atexit.register(p.kill)
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
for _ in range(50):
    try: s.connect("/essai/s"); break
    except OSError: time.sleep(0.1)
# "type texte" : frappe en AZERTY francais (codes evdev)
AZ = {**dict(zip("azertyuiop", range(16, 26))), **dict(zip("qsdfghjklm", range(30, 40))), **dict(zip("wxcvbn", range(44, 50))), " ": 57, ",": 50, ":": 52, "=": 13, "-": 7, "+": "42+13", "*": 43, "_": 9, "(": 6, ")": 12, "é": 3, "è": 8, "ç": 10, "à": 11}
def taper(t):
    for c in t:
        k = "42+52" if c == "/" else "42+51" if c == "." else f"42+{int(c) + 1 if c != '0' else 11}" if c.isdigit() else f"42+{AZ[c.lower()]}" if c.isupper() else str(AZ[c])
        s.send(f"key {k}".encode()); time.sleep(0.02)
def png(ppm, out):
    d = open(ppm, "rb").read(); _, wh, _, px = d.split(b"\n", 3); w, h = map(int, wh.split())
    raw = b"".join(b"\0" + px[y*w*3:(y+1)*w*3] for y in range(h))
    c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    open(out, "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw, 6)) + c(b"IEND", b""))
for l in open("/essai/scenario"):
    l = l.strip()
    if not l or l[0] == "#": continue
    if l.startswith("wait "): time.sleep(float(l[5:])); continue
    if p.poll() is not None: sys.exit(f"PLANTE (code {p.returncode}) avant : {l}")
    if l.startswith("type "): taper(l[5:]); continue
    if l.startswith("sh "): print("$", l[3:], "->", subprocess.run(l[3:], shell=True, capture_output=True, text=True, env=env).stdout.strip()); continue
    if l.startswith("shot "):
        n = l[5:]; s.send(f"shot /essai/{n}.ppm".encode()); time.sleep(0.4)
        for _ in range(500):
            if os.path.exists(f"/essai/{n}.ppm") or p.poll() is not None: break
            time.sleep(0.02)
        png(f"/essai/{n}.ppm", f"/essai/{n}.png"); continue
    s.send(l.encode()); time.sleep(0.03)
time.sleep(0.2)
if p.poll() is not None: sys.exit(f"PLANTE (code {p.returncode})")
st = open(f"/proc/{p.pid}/status").read()
print([x for x in st.split("\n") if x.startswith(("VmRSS", "RssAnon"))])
t = open(f"/proc/{p.pid}/stat").read().split(); print("cpu ticks", int(t[13]) + int(t[14]))
s.send(b"quit"); print("sortie", p.wait(5))
P
[ -f "$(dirname "$0")/faux-podman" ] && install -m 755 "$(dirname "$0")/faux-podman" "$SDK/essai/podman"
rm -f "$SDK/tmp/wifi-ok"; install -m 755 "$(dirname "$0")/faux-wifi" "$SDK/essai/wifi"
install -m 755 "$(dirname "$0")/faux-maj" "$SDK/essai/beretos-maj"
A=${HOME:?}/beretos/atelier/racine # logiciels du SSD, pour Firefox et les autres
cat > "$SDK/essai/atelier" <<X
#!/bin/sh
exec /usr/sbin/chroot /atelier /usr/bin/env HOME=$M XDG_RUNTIME_DIR=/tmp WAYLAND_DISPLAY=/essai/wl/wayland-0 GDK_BACKEND=wayland MOZ_ENABLE_WAYLAND=1 MOZ_DISABLE_WAYLAND_PROXY=1 MOZ_CRASHREPORTER_DISABLE=1 LANG=fr_FR.UTF-8 PATH=/usr/local/bin:/usr/bin:/bin "\$@" 2>/essai/atelier.log
X
chmod 755 "$SDK/essai/atelier"; cp "$(dirname "$0")"/essai-*.html "$SDK/essai/" 2>/dev/null || true
MAGR= NET=
case ${SC##*/} in essai-boutique-*) # la boutique : ses scripts dans la racine d'essai, faux-atelier a la place de l'atelier
	R=$(dirname "$0")/../atelier/racine/usr/local
	mkdir -p "$SDK/usr/local/bin" "$SDK/usr/local/share" "$SDK/data"
	rm -rf -- "${SDK:?}/usr/local/share/magasin" "${SDK:?}/data/magasin" "${SDK:?}/data/Téléchargements"
	mkdir -p "$SDK/data/magasin" "$SDK/data/Téléchargements"
	cp -r "$R/share/magasin" "$SDK/usr/local/share/"; cp "$R/bin/magasin" "$R/bin/ouvrir" "$SDK/usr/local/bin/"
	install -m 755 "$(dirname "$0")/faux-atelier" "$SDK/essai/atelier"; install -m 755 "$(dirname "$0")/faux-atelier" "$SDK/essai/passerelle"
	case ${SC##*/} in *horsligne*) NET=-n;; esac
	# MAG : vraies applications (installees par essai-boutique-reel.sh) lancees dans le bureau d'essai.
	# Leur dossier personnel va aussi en memoire (Discord y telecharge 650 Mo au premier lancement).
	# pivot_root et non chroot alors : un processus "chroote" n'a pas le droit de creer les espaces de noms du lancement.
	if [ -n "${MAG:-}" ]; then MAGR=$MAG; : > "$SDK/essai/reel"; mkdir -p "$SDK/run/beretos/wl" "$SDK/essai/wl" "$SDK/mnt"; fi;;
esac
mkdir -p "$A/etc"; touch "$A/etc/resolv.conf"
mkdir -p "$SDK/atelier" "$A/essai" "$A$M" "$A/dev/shm" "$SDK/proc" "$SDK/sys" "$SDK/dev" "$SDK/root"
# /dev/shm propre a l'essai : des scenarios le vident, celui de la machine ne doit jamais etre touche
SHM=1g; ! grep -q "tmpfs de 2 Mo" "$SC" || SHM=2m
# processus a part : un « Fin de tache » dans un essai ne touche jamais ceux des autres
unshare -Urmpf --mount-proc --kill-child $NET --map-root-user sh -ec '[ -z "$5" ] || { mount --rbind "$1" "$1"; mount --bind "$5" "$1/data/magasin"; mkdir -p "$5/maison" "$1/data/maison"; mount --bind "$5/maison" "$1/data/maison"; mount --bind "$1/essai/wl" "$1/run/beretos/wl"; touch "$1/etc/resolv.conf"; mount --bind /etc/resolv.conf "$1/etc/resolv.conf"; }; mount --rbind /proc "$1/proc"; mount --rbind /sys "$1/sys"; mount --rbind /dev "$1/dev"; mount -t tmpfs -o size="$4",mode=1777 essai "$1/dev/shm"; mount --bind "$3" "$1/atelier"; mount --bind "$1/essai" "$1/atelier/essai"; mount --rbind /proc "$1/atelier/proc"; mount --rbind /dev "$1/atelier/dev"; mount --bind "$1/dev/shm" "$1/atelier/dev/shm"; mount --bind /etc/resolv.conf "$1/atelier/etc/resolv.conf"; [ -n "$5" ] || exec chroot "$1" /usr/bin/python3 -I "/essai/$2"; cd "$1"; pivot_root . mnt; umount -l /mnt; cd /; exec /usr/bin/python3 -I "/essai/$2"' _ "$SDK" "${3:-run.py}" "$A" "$SHM" "$MAGR"
cp "$SDK"/essai/*.png "$SDK"/essai/*.flux "$SDK"/essai/*.ppm "$SDK"/essai/atelier.log "$SDK"/essai/asan* "$SDK"/essai/bureau.log "$OUT/" 2>/dev/null || true

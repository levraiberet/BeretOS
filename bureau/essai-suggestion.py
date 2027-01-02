# Terminal : la suite grisee (historique, fichiers, beretos), Tab, fleche droite, reglage. Et une fenetre recouverte se repose.
# Lancer : essai.sh essai-3.txt <dossier> essai-suggestion.py
import os, socket, struct, subprocess, sys, time, zlib
open("/essai/hist", "w").write("echo premiere commande\nls /polices\necho seconde fois\n")
open("/essai/options", "w").write("led=auto\n")
open("/essai/beretos", "w").write('#!/bin/sh\necho "$*" >> /essai/appels\ncase "$*" in "__complete 1 fl") echo flame;; "__complete 2 flame ") echo memory; echo disk;; esac\n'); os.chmod("/essai/beretos", 0o755)
open("/essai/beretos-options", "w").write('#!/bin/sh\necho "$1=$2" > /essai/options\n'); os.chmod("/essai/beretos-options", 0o755)
open("/essai/rc", "w").write("PS1='\\[\\e[1;34m\\]\\w\\[\\e[0m\\] \\[\\e[$(($? ? 31 : 32))m\\]❯\\[\\e[0m\\] \\[\\e]133;B\\a\\]'; PS0='\\e]133;C\\a'; cd /src\n")
open("/essai/atelier", "w").write('#!/bin/sh\n[ "$1" = --terminal ] || exec /essai/essai-wl fixe recouverte >>/essai/client.log 2>&1\nexec bash --rcfile /essai/rc -i\n'); os.chmod("/essai/atelier", 0o755)
env = dict(os.environ, ASAN_OPTIONS="log_path=/essai/asan:detect_leaks=1", UBSAN_OPTIONS="log_path=/essai/asan:print_stacktrace=1", BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran",
    BUREAU_WL="/essai/wl/wayland-0", WAYLAND_DISPLAY="/essai/wl/wayland-0", PATH="/essai:/usr/bin:/bin", BUREAU_CG="/essai/pas-de-groupe", BUREAU_HISTORIQUE="/essai/hist", BERETOS_OPTIONS="/essai/options", LANG="C.UTF-8", LC_ALL="C.UTF-8")
p = subprocess.Popen(["/src/beretos-bureau", "--essai"], env=env, stderr=open("/essai/bureau.log", "w"))
import atexit; atexit.register(p.kill)
time.sleep(0.8)
ctl = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); ctl.connect("/essai/s")
def cmd(s, t=0.04): ctl.send(s.encode()); time.sleep(t)
AZ = {**dict(zip("azertyuiop", range(16, 26))), **dict(zip("qsdfghjklm", range(30, 40))), **dict(zip("wxcvbn", range(44, 50))), " ": "57", "/": "42+52", ".": "42+51", ">": "42+86", "-": "7"}
def tape(t):
    for c in t: cmd(f"key {AZ[c]}", 0.03)
    time.sleep(0.25)
def shot(n):
    cmd(f"shot /essai/{n}.ppm", 0.6)
    d = open(f"/essai/{n}.ppm", "rb").read(); _, wh, _, px = d.split(b"\n", 3); w, h = map(int, wh.split())
    c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    open(f"/essai/{n}.png", "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(b"".join(b"\0" + px[y*w*3:(y+1)*w*3] for y in range(h)), 6)) + c(b"IEND", b""))
ko = 0
def dit(ok, quoi):
    global ko
    print("OK  " if ok else "RATE", quoi); ko += not ok
def sortie(n): return open(f"/essai/{n}").read().strip() if os.path.exists(f"/essai/{n}") else None
TAB, DROITE, ENTREE, MAJTAB = "key 15", "key 106", "key 28", "key 42+15"
cmd("ouvre terminal", 1.2)
tape("echo s"); shot("sugg-1"); cmd(TAB); tape(" > /essai/a"); cmd(ENTREE, 0.3); dit(sortie("a") == "seconde fois", "historique + Tab : " + str(sortie("a")))
tape("echo p"); cmd(DROITE); tape(" > /essai/b"); cmd(ENTREE, 0.3); dit(sortie("b") == "premiere commande", "historique + fleche droite : " + str(sortie("b")))
tape("echo theme."); cmd(TAB); tape(" > /essai/c"); cmd(ENTREE, 0.3); dit(sortie("c") in ("theme.c", "theme.o"), "fichier du dossier : " + str(sortie("c")))
tape("beretos fl"); time.sleep(0.3); shot("sugg-2"); cmd(TAB); tape(" "); time.sleep(0.3); cmd(TAB); cmd(ENTREE, 0.3); dit("flame memory" in open("/essai/appels").read().split("\n"), "beretos : sous-commande puis mot suivant")
tape("echo s"); cmd(MAJTAB, 0.3); tape(" > /essai/d"); cmd(ENTREE, 0.3); dit(sortie("d") == "s" or (sortie("d") or "").startswith("s"), "Maj+Tab : le Tab de bash : " + str(sortie("d")))
tape("echo z"); cmd("key 105"); shot("sugg-3"); cmd("key 29+46"); # curseur au milieu : rien
open("/essai/options", "w").write("suggestions=non\n"); cmd(ENTREE, 0.3)
tape("echo p"); cmd(DROITE); tape(" > /essai/e"); cmd(ENTREE, 0.3); dit(sortie("e") == "p", "reglage coupe : " + str(sortie("e")))
open("/essai/options", "w").write(""); cmd(ENTREE, 0.2)
tape("false"); cmd(ENTREE, 0.3); shot("sugg-4")
if os.path.exists("/visuel.sh"): # captures a relire, si on les veut
    for i in (1, 2):
        open("/essai/v", "w").write(f"sh /visuel.sh {i}\n"); os.chmod("/essai/v", 0o755); cmd("key 125+103", 0.5); tape("clear"); cmd(ENTREE, 0.3); tape("/essai/v"); cmd(ENTREE, 1); shot(f"visuel-{i}"); cmd("key 125+108", 0.5)
# fenetre recouverte par le terminal agrandi : presque plus d'images demandees
cmd("key 56+62", 0.5); cmd("ouvre firefox", 1.5)
def images():
    a = sum("image" in l for l in open("/essai/client.log")); time.sleep(2); return (sum("image" in l for l in open("/essai/client.log")) - a) / 2
v = images(); cmd("ouvre terminal", 0.6); cmd("key 125+103", 0.8); shot("sugg-5"); r = images()
dit(v > 30 and r <= 4, f"images par seconde : visible {v}, recouverte {r}")
cmd("key 125+108", 0.5); cmd("key 125+108", 0.8); v = images(); dit(v > 30, f"de nouveau visible : {v}")
dit(p.poll() is None, "bureau en vie"); cmd("quit", 0); print("sortie", p.wait(20)); sys.exit(ko > 0)

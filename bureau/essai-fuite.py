# Fuites et repos : 200 fenetres d'application ouvertes et fermees, 50 PC distants ; rythme d'affichage ; glisser-deposer.
# Lancer : essai.sh essai-3.txt <dossier> essai-fuite.py
import os, socket, struct, subprocess, sys, time
env = dict(os.environ, ASAN_OPTIONS="log_path=/essai/asan:detect_leaks=1", UBSAN_OPTIONS="log_path=/essai/asan:print_stacktrace=1", BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran",
    BUREAU_WL="/essai/wl/wayland-0", WAYLAND_DISPLAY="/essai/wl/wayland-0", PATH="/essai:/usr/bin:/bin", BUREAU_CG="/essai/pas-de-groupe")
def mode(m): open("/essai/atelier", "w").write(f"#!/bin/sh\nexec /essai/essai-wl fixe {m} >>/essai/client.log 2>&1\n"); os.chmod("/essai/atelier", 0o755)
p = subprocess.Popen(["/src/beretos-bureau", "--essai"], env=env, stderr=open("/essai/bureau.log", "w"))
import atexit; atexit.register(p.kill)
time.sleep(0.8)
ctl = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); ctl.connect("/essai/s")
def cmd(s, t=0.04): ctl.send(s.encode()); time.sleep(t)
bad = 0
def check(nom, ok, detail=""):
    global bad; bad += not ok; print("OK  " if ok else "RATE", nom, detail)
def etat():
    rss = [l.split()[1] for l in open(f"/proc/{p.pid}/status") if l.startswith("RssAnon")][0]
    return len(os.listdir(f"/proc/{p.pid}/fd")), int(rss)
def ticks(): return sum(int(x) for x in open(f"/proc/{p.pid}/stat").read().split()[13:15])
def repos(nom):
    a = ticks(); time.sleep(10); v = (ticks() - a) / 10
    check(f"au repos ({nom}) : {v:.1f} % d'un coeur", v < 2)
cmd("key 56+62", 0.5)
repos("au depart")
mode("cadence"); cmd("ouvre firefox", 7)
print(open("/essai/client.log").read().strip())
cmd("key 56+62", 0.5)
mode("")
def fenetre():
    cmd("ouvre firefox", 0.15); cmd("key 56+62", 0.1)
def pc():
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); s.connect("/essai/ecran")
    s.send(b"s" + struct.pack("<IHH", 4, 0, 0)); s.settimeout(1)
    try: s.recv(1 << 16)
    except OSError: pass
    s.close(); time.sleep(0.05)
for i in range(20): fenetre()
for i in range(5): pc()
time.sleep(1); a = etat()
for i in range(100): fenetre()
for i in range(20): pc()
time.sleep(1); b = etat()
for i in range(100): fenetre()
for i in range(30): pc()
time.sleep(1); c = etat()
ouvertes = open("/essai/bureau.log").read()
check(f"descripteurs : {a[0]} puis {b[0]} puis {c[0]}", c[0] <= a[0] + 1)
check(f"memoire : {a[1]} puis {b[1]} puis {c[1]} Ko", c[1] - b[1] < 3000)
repos("apres 220 fenetres et 55 PC")
# glisser-deposer a l'interieur d'une application (fenetre de 500x400 au centre)
open("/essai/client.log", "w").close()
mode("glisse"); cmd("ouvre firefox", 1)
cmd("move 900 500", 0.2); cmd("down", 0.3); cmd("move 940 520", 0.1); cmd("move 1000 560", 0.2); cmd("up", 1.5)
check("glisser-deposer : le texte arrive", "depot : chaos" in open("/essai/client.log").read(), open("/essai/client.log").read().strip())
cmd("move 900 500", 0.2); cmd("down", 0.2); cmd("move 100 100", 0.2); cmd("up", 0.5); cmd("click 900 500", 0.3)
check("lache hors de l'application : rien ne casse", p.poll() is None)
cmd("key 56+62", 0.5)
mode("cadence"); open("/essai/client.log", "w").close()
cmd("ouvre firefox", 7); print(open("/essai/client.log").read().strip())
cmd("quit", 0)
print("sortie", p.wait(20))
sys.exit(bad > 0)

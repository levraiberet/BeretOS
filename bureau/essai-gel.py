# Applications figees (gel.c) avec une application d'essai (essai-wl fixe). A lancer dans un groupe de controle delegue :
#   U=/sys/fs/cgroup/user.slice/user-$(id -u).slice/user@$(id -u).service; mkdir -p $U/solide-gel/applis
#   BUREAU_CG=$U/solide-gel/applis systemd-run --user --scope -q bash essai.sh essai-3.txt <dossier> essai-gel.py
import os, signal, socket, struct, subprocess, sys, time
cg = os.environ["BUREAU_CG"]
env = dict(os.environ, ASAN_OPTIONS="log_path=/essai/asan:detect_leaks=1", UBSAN_OPTIONS="log_path=/essai/asan:print_stacktrace=1", BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran",
    BUREAU_WL="/essai/wl/wayland-0", WAYLAND_DISPLAY="/essai/wl/wayland-0", PATH="/essai:/usr/bin:/bin", BUREAU_GEL_S="0.3", BUREAU_ASOUND="/essai/asound", BUREAU_NETDEV="/essai/netdev")
os.makedirs("/essai/asound/card0/pcm0p/sub0", exist_ok=True)
def son(etat): open("/essai/asound/card0/pcm0p/sub0/status", "w").write(etat + "\n")
son("closed")
def recu(n): open("/essai/netdev", "w").write(f"entete\nentete\n  eth0: {n} 0 0 0\n")
recu(0)
def mode(m): open("/essai/atelier", "w").write(f"#!/bin/sh\nexec /essai/essai-wl fixe {m}\n"); os.chmod("/essai/atelier", 0o755)
def bureau():
    p = subprocess.Popen(["/src/beretos-bureau", "--essai"], env=env, stderr=open("/essai/bureau.log", "a"))
    time.sleep(0.8)
    c = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); c.connect("/essai/s")
    return p, c
p, ctl = bureau()
import atexit; atexit.register(lambda: p.kill())
def cmd(s, t=0.05): ctl.send(s.encode()); time.sleep(t)
bad = 0
def check(nom, ok, detail=""):
    global bad; bad += not ok; print("OK  " if ok else "RATE", nom, detail)
def groupes(): return [d for d in os.listdir(cg) if os.path.isdir(f"{cg}/{d}")]
def lire(g, f):
    try: return open(f"{cg}/{g}/{f}").read()
    except OSError: return ""
def figee(): return any("frozen 1" in lire(g, "cgroup.events") for g in groupes())
def attendre(f, t):
    a = time.time()
    while time.time() - a < t:
        if f(): return time.time() - a
        time.sleep(0.002)
    return None
def lance(m):
    mode(m); cmd("ouvre firefox", 1.0)
def reduire(): cmd("key 125+108")
def montrer(): cmd("ouvre firefox", 0)
def fermer():
    cmd("ouvre firefox", 0.3); cmd("key 56+62", 0.5)
    check("fermeture : le groupe disparait", attendre(lambda: not groupes(), 5) is not None, str(groupes()))

lance("")
check("l'application a son groupe, avec ses processus", len(groupes()) == 1 and lire(groupes()[0], "cgroup.procs").strip() != "", str(groupes()))
time.sleep(2); check("visible : jamais figee", not figee())
reduire(); d = attendre(figee, 6)
check("reduite : figee", d is not None, f"apres {d:.1f} s" if d else open("/essai/bureau.log").read()[-500:])
def us(): return int(lire(groupes()[0], "cpu.stat").split()[1])
a = us(); time.sleep(1); check("figee : processeur a zero", us() - a == 0)
# 200 cycles : reveil au clic, puis gel a nouveau
reveils, rate = [], 0
for i in range(200):
    t0 = time.time(); montrer()
    if attendre(lambda: not figee(), 2) is None: rate += 1; break
    reveils.append((time.time() - t0) * 1000)
    time.sleep(0.02); reduire()
    if attendre(figee, 5) is None: rate += 1; break
reveils.sort()
check("200 gels et reveils", rate == 0 and len(reveils) == 200, f"reveil median {reveils[len(reveils)//2]:.1f} ms, pire {reveils[-1]:.1f} ms" if reveils else "")
# figee : ecran redimensionne, souris, clavier en pagaille ; elle doit rester connectee et figee
for i in range(150):
    cmd(f"screen {1100 + i % 7 * 100} {700 + i % 5 * 80}", 0); cmd(f"move {i * 11 % 1000} {i * 7 % 600}", 0); cmd("key 30", 0.002)
cmd("screen 1920 1080", 0.3)
check("toujours figee apres 150 changements d'ecran", figee())
montrer(); time.sleep(0.5); check("reveillee : toujours connectee", not figee() and len(groupes()) == 1 and lire(groupes()[0], "cgroup.procs").strip() != "")
# cachee par une fenetre agrandie par-dessus
cmd("ouvre suivi", 0.3); cmd("key 125+103", 0.3)
check("entierement couverte : figee", attendre(figee, 6) is not None)
cmd("key 56+62", 0.1); check("decouverte : reveillee", attendre(lambda: not figee(), 2) is not None)
# reglage
reduire(); attendre(figee, 6); cmd("gel 0", 0.3); check("gel=0 : reveillee", not figee()); time.sleep(1.5); check("gel=0 : pas de nouveau gel", not figee()); cmd("gel 1")
check("gel=1 : de nouveau figee", attendre(figee, 6) is not None)
# le son
montrer(); time.sleep(0.2); son("state: RUNNING"); reduire(); time.sleep(3); check("son en cours : pas figee", not figee())
son("closed"); check("son arrete : figee", attendre(figee, 6) is not None)
montrer(); time.sleep(0.2); reduire()
for i in range(12): recu((i + 1) * 500000); time.sleep(0.25)
check("telechargement (hors TCP) : pas figee", not figee())
check("fini : figee", attendre(figee, 6) is not None)
fermer()
for m, quoi in (("calcule", "processeur occupe"), ("ecrit", "ecritures sur disque"), ("reseau", "reseau actif"), ("copie", "proprietaire du presse-papiers")):
    lance(m); time.sleep(0.5); reduire(); time.sleep(4)
    check(f"{quoi} : pas figee", len(groupes()) == 1 and not figee())
    for g in groupes(): open(f"{cg}/{g}/cgroup.kill", "w").write("1") if os.path.exists(f"{cg}/{g}/cgroup.kill") else [os.kill(int(x), 9) for x in lire(g, "cgroup.procs").split()]
    attendre(lambda: not groupes(), 5)
# travail laisse en route, meme calme : un terminal, puis un processus nomme claude
import shutil
shutil.copy("/essai/essai-wl", "/essai/claude")
for quoi, debut in (("terminal ouvert", "python3 -c 'import pty; pty.spawn([\"sleep\", \"60\"])' < /dev/null > /dev/null 2>&1 &"), ("claude en marche", "")):
    open("/essai/atelier", "w").write(f"#!/bin/sh\n{debut}\nexec /essai/{'essai-wl' if debut else 'claude'} fixe\n"); os.chmod("/essai/atelier", 0o755)
    cmd("ouvre firefox", 1.5); reduire(); time.sleep(4)
    check(f"{quoi} : pas figee", len(groupes()) == 1 and not figee(), str(groupes()))
    for g in groupes(): [os.kill(int(x), 9) for x in lire(g, "cgroup.procs").split()]
    attendre(lambda: not groupes(), 5)
# relance d'une instance figee : reveillee avant
lance(""); reduire(); attendre(figee, 6)
# arret propre du bureau : tout est degele
cmd("quit", 0); p.wait(10); check("bureau quitte : plus rien de fige", not figee())
time.sleep(0.5)
# bureau tue pendant un gel, puis relance
p, ctl = bureau(); lance(""); reduire()
check("figee avant de tuer le bureau", attendre(figee, 6) is not None)
p.send_signal(signal.SIGKILL); p.wait(); time.sleep(0.3); check("bureau tue : le groupe reste fige", figee())
p, ctl = bureau()
check("bureau relance : degele et nettoye", attendre(lambda: not figee() and not groupes(), 5) is not None, str(groupes()))
cmd("quit", 0)
print("sortie", p.wait(10))
sys.exit(bad > 0)

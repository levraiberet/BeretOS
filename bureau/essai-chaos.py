# Chaos : un client Wayland deraisonnable (essai-wl.c), un PC distant qui envoie n'importe quoi, et une souris et un
# clavier au hasard, tous en meme temps. Le bureau doit survivre, sans fuite de descripteurs.
# Lancer : essai.sh essai-3.txt <dossier> essai-chaos.py   (le scenario n'est pas lu ; GRAINE, TOURS facultatifs)
import os, random, socket, struct, subprocess, sys, threading, time
env = dict(os.environ, ASAN_OPTIONS="log_path=/essai/asan:detect_leaks=1", UBSAN_OPTIONS="log_path=/essai/asan:print_stacktrace=1", BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran", BUREAU_WL="/essai/wl/wayland-0", WAYLAND_DISPLAY="/essai/wl/wayland-0", PATH="/essai:/usr/bin:/bin")
graine, tours = int(os.environ.get("GRAINE", "1")), int(os.environ.get("TOURS", "12"))
p = subprocess.Popen(["/src/beretos-bureau", "--essai"], env=env, stderr=open("/essai/bureau.log", "w"))
import atexit; atexit.register(p.kill)
time.sleep(1)
for _ in range(100):  # avec ASan, le demarrage peut durer plus d'une seconde
    if os.path.exists("/essai/ecran"): break
    time.sleep(0.1)
ctl = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
ctl.connect("/essai/s")
R = random.Random(graine)
last = []
def cmd(s):
    last.append(s); del last[:-30]
    ctl.send(s.encode())
def etat():
    rss = [l.split()[1] for l in open(f"/proc/{p.pid}/status") if l.startswith("VmRSS")][0]
    return len(os.listdir(f"/proc/{p.pid}/fd")), int(rss) // 1024
def vivant(ou):
    if p.poll() is not None:
        print(f"PLANTE (code {p.returncode}) pendant {ou} ; dernieres commandes : {last}")
        print(open("/essai/bureau.log").read()[-3000:]); sys.exit(1)
X, Y = 1920, 1080
def point():
    k = R.random()
    if k < 0.15: return R.choice((0, 1, X // 2, X - 2, X - 1)), R.choice((0, 1, Y - 49, Y - 24, Y - 1))
    if k < 0.3: return R.randrange(X), R.randrange(Y - 48, Y)
    return R.randrange(200, 1700), R.randrange(50, 1000)
def action():
    k = R.random()
    if k < 0.28: cmd("move %d %d" % point())
    elif k < 0.38: cmd("click %d %d" % point())
    elif k < 0.40: cmd("rclick %d %d" % point())
    elif k < 0.48: cmd(R.choice(("down", "down", "up", "up")))
    elif k < 0.51: cmd(R.choice(("bdown", "bup")) + " %d" % R.randrange(3))
    elif k < 0.56: cmd("wheel %d" % R.randrange(-40, 41))
    elif k < 0.58: cmd("wheelf %d" % R.randrange(-2000, 2001))
    elif k < 0.75:
        cmd("key " + R.choice(("1", "15", "28", "14", "57", "103", "108", "105", "106", "104", "109", "56+15", "56+62", "125", "125+103", "125+108", "125+105", "125+106", "125+32", "87", "111",
            "29+38", "29+46", "29+47", "29+30", "29+45", "29+20", "29+17", "29+31", "42+15", "29+42+1", "99", "113", "114", "115", "56+42+15", "26", "42+26", str(R.randrange(1, 126)))))
    elif k < 0.79: cmd("kdown %d" % R.choice((29, 42, 56, 125, 30, 15, R.randrange(1, 126))))
    elif k < 0.85: cmd("kup %d" % R.choice((29, 42, 56, 125, 30, 15, R.randrange(1, 126))))
    elif k < 0.90: cmd("ouvre " + R.choice(("suivi", "conteneurs", "fichiers", "terminal", "editeur", "calculatrice", "journal", "systeme", "wifi", "visionneuse", "magasin", "regl")))
    elif k < 0.901: cmd("screen %d %d" % (R.randrange(1024, 2560), R.randrange(600, 1440)))
    elif k < 0.905: cmd("shot /essai/hasard.ppm")
    else: time.sleep(R.random() * 0.01)
class Pc:  # un PC distant, direct sur le socket, qui lit ce qu'on lui envoie (ou pas)
    def __init__(s):
        s.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); s.s.connect("/essai/ecran"); s.s.setblocking(False); s.b = bytearray()
    def raw(s, d):
        try: s.s.send(d)
        except OSError: pass
    def send(s, t, d=b""): s.raw(t.encode() + struct.pack("<I", len(d)) + d)
    def lire(s, ack):
        try:
            while True:
                d = s.s.recv(1 << 20)
                if not d: return
                s.b += d
                o = 0
                while len(s.b) - o >= 5:
                    n = struct.unpack_from("<I", s.b, o + 1)[0]
                    if len(s.b) - o < 5 + n: break
                    if s.b[o] == ord("F") and ack: s.send("a")
                    o += 5 + n
                del s.b[:o]
        except OSError: pass
def pc_action(pc):
    k = R.random(); h = lambda *v: struct.pack("<%dH" % len(v), *v)
    if k < 0.02: pc.s.close(); return None
    if k < 0.04: pc.raw(os.urandom(R.randrange(1, 40))); return pc
    if k < 0.05: pc.raw(b"k" + struct.pack("<I", R.choice((2, 3, 1 << 20, 1 << 21, 0xffffffff)))); return pc
    if k < 0.06: pc.send(R.choice("mbwfskatzZ"), os.urandom(R.randrange(0, 9))); return pc
    if k < 0.09: pc.send("s", h(R.choice((0, 1, 1024, 1366, 1920, 2560, 3840, 65535, R.randrange(1000, 3000))), R.choice((0, 1, 600, 768, 1080, 2400, 65535, R.randrange(500, 1600))))); return pc
    if k < 0.3: pc.send("m", h(R.randrange(65536 if R.random() < 0.05 else 1920), R.randrange(1080)))
    elif k < 0.4: pc.send("b", bytes((R.randrange(4), R.randrange(2))))
    elif k < 0.45: pc.send("w", struct.pack("<b", R.randrange(-128, 128)))
    elif k < 0.48: pc.send("f", struct.pack("<h", R.randrange(-32768, 32768)))
    elif k < 0.6: pc.send("k", bytes((R.choice((29, 42, 56, 125, 30, 15, 28, 1, R.randrange(256))), R.randrange(2))))
    elif k < 0.62: pc.send("t", os.urandom(R.randrange(0, 5000)))
    else: pc.lire(R.random() < 0.95)
    return pc
base = etat()
print("au depart : %d descripteurs, %d Mo" % base)
codes = {}
for tour in range(tours):
    wl = [subprocess.Popen(["/essai/essai-wl", str(graine * 1000 + tour * 3 + i), str(R.randrange(200, 2500))], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) for i in range(1 + tour % 3)]
    pc = None
    fin = time.time() + float(os.environ.get("DUREE", "12"))
    while time.time() < fin and any(w.poll() is None for w in wl):
        for _ in range(20):
            action()
            if pc: pc = pc_action(pc)
            elif R.random() < 0.1:
                try: pc = Pc()
                except OSError: pass
        vivant(f"tour {tour}")
        time.sleep(0.002)
    for w in wl:
        if R.random() < 0.3 or w.poll() is None: w.kill()
        out = w.communicate()[0].decode("utf-8", "replace").strip()
        codes[w.returncode] = codes.get(w.returncode, 0) + 1
        if out: print(out[-200:])
    if pc and R.random() < 0.5: pc.s.close()
    vivant(f"fin du tour {tour}")
# retour au calme : tout relacher, fermer les fenetres
for k in (29, 42, 56, 125, 30, 15): cmd(f"kup {k}")
for b in range(3): cmd(f"bup {b}")
Pc().s.close()
for _ in range(60): cmd("key 56+62"); time.sleep(0.03)
time.sleep(1)
vivant("le retour au calme")
fin = etat()
if fin[0] > base[0]:
    print("descripteurs en plus :", [os.readlink(f"/proc/{p.pid}/fd/{f}") for f in os.listdir(f"/proc/{p.pid}/fd")])
t = lambda: sum(int(x) for x in open(f"/proc/{p.pid}/stat").read().split()[13:15])
a = t(); time.sleep(5)
print("clients Wayland (code : nombre) :", codes)
print("a la fin : %d descripteurs, %d Mo ; au repos %.1f %% d'un coeur" % (*fin, (t() - a) / 5))
cmd("shot /essai/fin.ppm"); time.sleep(0.5)
cmd("quit")
try: code = p.wait(20)
except subprocess.TimeoutExpired: code = "bloque"
print("sortie", code)
err = open("/essai/bureau.log").read()
if err.strip(): print(err[-3000:])
sys.exit(code != 0 or fin[0] > base[0] + 4)

# Essai de l'ecran a distance : pilote le bureau par le protocole, enregistre le flux et l'image finale attendue.
# Lancer : essai.sh essai-5.txt <dossier> essai-distant.py   (le scenario n'est pas lu)
import os, socket, struct, subprocess, sys, time
env = dict(os.environ, ASAN_OPTIONS="log_path=/essai/asan:detect_leaks=1", UBSAN_OPTIONS="log_path=/essai/asan:print_stacktrace=1", BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran", PATH="/essai:/usr/bin:/bin", BUREAU_SON="/essai/son.fifo")
if os.path.exists("/essai/son.fifo"): os.unlink("/essai/son.fifo")
os.mkfifo("/essai/son.fifo")
p = subprocess.Popen(["/src/beretos-bureau", "--essai"], env=env)
import atexit; atexit.register(p.kill)
time.sleep(0.6)
bad = 0
def check(nom, ok):
    global bad; bad += not ok; print("OK  " if ok else "RATE", nom)
import threading
class Son:  # joue dans le tube, au rythme reel ; chaque echantillon porte son numero
    def __init__(s): s.ecrit = []; s.t0 = None; s.mute = False; s.stop = False; threading.Thread(target=s.go, daemon=True).start()
    def go(s):
        f = open("/essai/son.fifo", "wb", 0); s.t0 = time.time(); n = 0
        while not s.stop:
            d = s.t0 + (n + 480) / 48000 - time.time()
            if d > 0: time.sleep(d)
            s.ecrit.append(time.time())  # le retard se compte depuis l'ecriture reelle : un essai lui-meme en retard ne compte pas
            f.write(b"\0" * 1920 if s.mute else b"".join(struct.pack("<hh", (k & 0x3fff) + 1, (k >> 14) + 1) for k in range(n, n + 480)))
            n += 480
def son_bilan(recus, son):  # recus : [(heure, donnees)]
    lat = []; trous = 0; prochain = None
    for t, d in recus:
        for o in range(0, len(d), 1920):
            g, r = struct.unpack_from("<hh", d, o)
            if not r: continue
            i = (r - 1) << 14 | (g - 1)
            if prochain is not None and i != prochain: trous += 1
            prochain = i + len(d[o:o + 1920]) // 4
        lat.append((t - son.ecrit[(prochain - 1) // 480]) * 1000)
    if os.environ.get("BILAN"): print([round(x) for x in lat])
    lat.sort(); ecarts = sorted((b[0] - a[0]) * 1000 for a, b in zip(recus, recus[1:]))
    return trous, lat[len(lat) // 2], lat[len(lat) * 99 // 100], lat[-1], ecarts[-1]
class Client:
    def __init__(s):  # par le pont, comme sshd
        s.p = subprocess.Popen(["/src/beretos-bureau", "--pont"], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        os.set_blocking(s.p.stdout.fileno(), False); s.b = bytearray(); s.log = bytearray(); s.frames = 0; s.seen = []; s.son = []; s.send("s", struct.pack("<HH", 0, 0))
    def send(s, t, d=b""): s.p.stdin.write(t.encode() + struct.pack("<I", len(d)) + d); s.p.stdin.flush()
    def run(s, dur, ack=True):
        end = time.time() + dur
        while time.time() < end:
            try: d = os.read(s.p.stdout.fileno(), 1 << 20)
            except BlockingIOError: time.sleep(0.0005); continue
            if not d: return False
            s.b += d; s.log += d
            o = 0
            while len(s.b) - o >= 5:
                n = struct.unpack_from("<I", s.b, o + 1)[0]
                if len(s.b) - o < 5 + n: break
                t = chr(s.b[o])
                if t == "A": s.son.append((time.time(), bytes(s.b[o+5:o+5+n])))
                s.seen.append((t, bytes(s.b[o+5:o+5+n]) if t in "SCT" else n)); o += 5 + n
                if t == "F":
                    s.frames += 1
                    if ack: s.send("a")
            del s.b[:o]
        return True
    def move(s, x, y): s.send("m", struct.pack("<HH", x, y))
    def btn(s, d, b=0): s.send("b", bytes((b, d)))
    def key(s, c, d=None):
        for v in ((1, 0) if d is None else (d,)): s.send("k", bytes((c, v)))
    def click(s, x, y): s.move(x, y); s.btn(1); s.btn(0)
c = Client(); c.run(1)
full = sum(n for t, n in c.seen if t in "RJ")
check(f"taille annoncee, premiere image complete en {full / 1e3:.0f} Ko (brute : 6221 Ko)", c.seen[0] == ("S", struct.pack("<HH", 1920, 1080)) and c.frames >= 1)
c.log0 = len(c.log)
c.move(700, 224); c.btn(1)
f0, t0, l0 = c.frames, time.time(), len(c.log)
for i in range(120): c.move(700 + i * 4, 224 + i); c.run(0.008)
c.btn(0); c.run(0.1)
print(f"deplacement de fenetre : {c.frames - f0} images en {time.time() - t0:.2f} s, {(len(c.log) - l0) / max(1, c.frames - f0) / 1e3:.0f} Ko par image")
c.click(1087, 1056); c.run(0.5)
c.key(29, 1); c.key(16); c.key(29, 0); c.key(14)  # le texte du passage precedent
for k in (48, 24, 49, 36): c.key(k)
c.run(0.3)
c.key(29, 1); c.key(30, 0); c.key(16); c.key(46); c.key(29, 0); c.run(0.3)
check("frappe a distance, puis presse-papiers recu", ("T", b"bonj") in c.seen)
c.send("t", "é collé".encode()); c.key(29, 1); c.key(47); c.key(16); c.key(46); c.key(29, 0); c.run(0.3)
check("presse-papiers envoye", ("T", "é collé".encode()) in c.seen)
c.click(1776, 1056); c.run(0.4)
c.move(400, 400); c.run(1.5)
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); s.connect("/essai/s")
open("/essai/session.flux", "wb").write(c.log)
s.send(b"shot /essai/attendu.ppm"); time.sleep(0.4)
bad += subprocess.run(["/essai/decode", "/essai/session.flux", "/essai/attendu.ppm"]).returncode
# client muet : sans accuse de reception, le bureau n'empile rien
n0 = c.frames
for i in range(60): c.move(900 + 46 * (i % 9), 1056); c.run(0.02, ack=False)
check(f"client lent : {c.frames - n0} images d'avance au plus", c.frames - n0 <= 2)
# coupure touche enfoncee, puis retour
c.key(29, 1); c.key(42, 1); c.run(0.05, ack=False); c.p.kill(); c.p.wait(); time.sleep(0.3)
c = Client(); check("reconnexion", c.run(0.6) and c.frames >= 1)
c.key(1); c.click(1087, 1056); c.click(1087, 1056); c.run(0.3); c.key(48); c.key(29, 1); c.key(16); c.key(46); c.key(29, 0); c.run(0.3)
last = [d for t, d in c.seen if t == "T"]
check("Ctrl et Maj relaches apres la coupure", bool(last) and last[-1].endswith(b"b"))
d = Client(); d.run(0.3); check("un deuxieme PC prend la main", d.frames >= 1 and not c.run(0.3))
x = Client(); x.run(0.2); x.p.stdin.write(b"k\xff\xff\xff\xff"); x.p.stdin.flush(); x.run(0.2); check("message invalide : client ecarte, bureau intact", p.poll() is None)
z = Client(); z.send("s", struct.pack("<HH", 1536, 864)); z.run(1.5); z.send("s", struct.pack("<HH", 1700, 1000)); z.run(1.5)
check("bureau a la taille de la fenetre du PC", [d for t, d in z.seen if t == "S"][-1] == struct.pack("<HH", 1700, 1000))
# le son : source factice, PC d'abord muet (ancienne version), puis pret
def cpu(): t = open(f"/proc/{p.pid}/stat").read().split(); return int(t[13]) + int(t[14])
def reveils(): return sum(int(l.split()[1]) for f in os.listdir(f"/proc/{p.pid}/task") for l in open(f"/proc/{p.pid}/task/{f}/status") if l.startswith("voluntary"))
son = Son(); q = Client(); q.run(1); check("un PC qui n'annonce rien ne recoit pas de son", not q.son)
q.send("p", b"\1"); q.run(2); q.son.clear(); q.run(3)
tr, med, p99, mx, ec = son_bilan(q.son, son)
check(f"son au calme : {tr} trou, retard median {med:.1f} ms, 99 % {p99:.1f} ms, max {mx:.1f} ms", tr == 0 and p99 < 30)
q.send("p", b"\1"); q.send("s", struct.pack("<HH", 1920, 1080)); q.run(0.3); q.son.clear(); f0 = q.frames
q.move(700, 224); q.btn(1)
for i in range(400): q.move(700 + (i % 100) * 4, 224 + i % 100); q.run(0.008)
q.btn(0); q.run(0.2)
tr, med, p99, mx, ec = son_bilan(q.son, son)
check(f"son pendant {q.frames - f0} images : {tr} trou, retard median {med:.1f} ms, max {mx:.1f} ms, plus grand ecart {ec:.1f} ms", tr == 0 and mx < 60)
# client qui ne lit plus : le son ne doit pas bloquer le bureau, les messages restent entiers
time.sleep(2); check("PC qui ne lit plus : bureau vivant", p.poll() is None); q.son.clear(); q.run(1.5)
check("puis le flux reprend, intact", bool(q.son) and not q.p.poll())
son.mute = True; q.run(1); q.son.clear(); a, w, t0 = cpu(), reveils(), time.time(); q.run(5)
check(f"silence : {len(q.son)} paquets, {(cpu() - a) / 5:.1f} % d'un coeur, {(reveils() - w) / 5:.0f} reveils/s (source factice)", not q.son)
q.son.clear(); son.mute = False; q.run(3); tr, med, p99, mx, ec = son_bilan(q.son, son)
check(f"le son revient apres le silence sans retard accumule : {tr} trou, median {med:.1f} ms, max {mx:.1f} ms", tr == 0 and med < 15)
q.son.clear(); a = cpu(); q.run(5); print(f"son en cours, ecran immobile : {(cpu() - a) / 5:.1f} % d'un coeur, {len(q.son) / 5:.0f} paquets/s")
son.mute = True
t = open(f"/proc/{p.pid}/stat").read().split(); a = int(t[13]) + int(t[14]); e = Client(); e.run(5)
t = open(f"/proc/{p.pid}/stat").read().split(); print(f"PC connecte, ecran immobile : {(int(t[13]) + int(t[14]) - a) / 5:.1f} % d'un coeur")
print([l for l in open(f"/proc/{p.pid}/status") if l.startswith("VmRSS")][0].strip())
sys.exit(bad > 0)

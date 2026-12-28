# Firefox vu a distance : video 1080p et defilement. Images par seconde, debit, processeur, image finale exacte.
# Lancer : essai.sh essai-5.txt <dossier> essai-flux.py   (il faut essai/v.mp4)
import os, socket, struct, subprocess, sys, time
env = dict(os.environ, ASAN_OPTIONS="log_path=/essai/asan:detect_leaks=1", UBSAN_OPTIONS="log_path=/essai/asan:print_stacktrace=1", BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran", BUREAU_WL="/essai/wl/wayland-0", PATH="/essai:/usr/bin:/bin", BUREAU_SON="/essai/son.fifo")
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
ctl = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); ctl.connect("/essai/s")
def ticks(): t = open(f"/proc/{p.pid}/stat").read().split(); return int(t[13]) + int(t[14])
def taper(t):
    AZ = {**dict(zip("azertyuiop", range(16, 26))), **dict(zip("qsdfghjklm", range(30, 40))), **dict(zip("wxcvbn", range(44, 50))), ":": 52, "-": 7}
    for ch in t: ctl.send(("key " + str("42+52" if ch == "/" else "42+51" if ch == "." else AZ[ch])).encode()); time.sleep(0.02)
def mesure(nom, dur, f=None):
    f0, l0, a, t0 = c.frames, len(c.log), ticks(), time.time(); n0 = len(c.seen)
    if f: f()
    else: c.run(dur)
    d = time.time() - t0; n = max(1, c.frames - f0); k = {x: sum(1 for t, _ in c.seen[n0:] if t == x) for x in "MJR"}
    print(f"{nom} : {n / d:.0f} images/s, {(len(c.log) - l0) / n / 1e3:.0f} Ko par image, {(len(c.log) - l0) / d / 1e6:.1f} Mo/s, bureau {(ticks() - a) / d:.0f} % d'un coeur {k}")
c = Client(); c.run(1)
ctl.send(b"key 56+62"); ctl.send(b"ouvre firefox"); c.run(16); ctl.send(b"key 125+103"); c.run(1)
def page(u): ctl.send(b"key 29+38"); c.run(1); taper(u); ctl.send(b"key 28"); c.run(3)
page("file:///essai/essai-video.html")
son = Son(); c.send("p", b"\1"); c.run(1); c.son.clear()
mesure("video 1080p", 6)
tr, med, p99, mx, ec = son_bilan(c.son, son)
check(f"son pendant la video : {tr} trou, retard median {med:.1f} ms, 99 % {p99:.1f} ms, max {mx:.1f} ms, plus grand ecart {ec:.1f} ms", tr == 0 and mx < 60)
ctl.send(b"shot /essai/video.ppm"); c.run(0.5)
page("file:///essai/essai-page.html"); c.move(900, 600); c.run(0.5)
def fil():
    for i in range(90): c.send("f", struct.pack("<h", -40)); c.run(0.016)
c.son.clear(); mesure("defilement", 0, fil)
tr, med, p99, mx, ec = son_bilan(c.son, son)
check(f"son pendant le defilement : {tr} trou, retard median {med:.1f} ms, max {mx:.1f} ms", tr == 0 and mx < 60)
son.mute = True
c.run(2)
open("/essai/session.flux", "wb").write(c.log); ctl.send(b"shot /essai/attendu.ppm"); time.sleep(0.4)
bad += subprocess.run(["/essai/decode", "/essai/session.flux", "/essai/attendu.ppm"]).returncode
sys.exit(bad > 0)

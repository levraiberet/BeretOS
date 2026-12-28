# Essai du bureau par le protocole a distance, pour ce qu'un scenario ne sait pas faire : Alt maintenu
# (Alt+Tab), etapes d'une animation, notification. Lancer : essai.sh essai-10.txt <dossier> essai-design.py
import os, socket, struct, subprocess, time, zlib
env = dict(os.environ, BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran", PATH="/essai:/usr/bin:/bin")
p = subprocess.Popen(["/src/beretos-bureau", "--essai"], env=env)
import atexit; atexit.register(p.kill)
time.sleep(0.6)
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); s.connect("/essai/s")
def cmd(c, t=0.05): s.send(c.encode()); time.sleep(t)
def shot(n):
    cmd(f"shot /essai/{n}.ppm", 0.5)
    d = open(f"/essai/{n}.ppm", "rb").read(); _, wh, _, px = d.split(b"\n", 3); w, h = map(int, wh.split())
    raw = b"".join(b"\0" + px[y*w*3:(y+1)*w*3] for y in range(h))
    c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    open(f"/essai/{n}.png", "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw, 6)) + c(b"IEND", b""))
c = subprocess.Popen(["/src/beretos-bureau", "--pont"], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
def send(t, d=b""): c.stdin.write(t.encode() + struct.pack("<I", len(d)) + d); c.stdin.flush()
os.set_blocking(c.stdout.fileno(), False)
def pump(dur):
    end = time.time() + dur
    while time.time() < end:
        try:
            if os.read(c.stdout.fileno(), 1 << 20): send("a")
        except BlockingIOError: time.sleep(0.005)
send("s", struct.pack("<HH", 0, 0)); pump(0.5)
for a in ("fichiers", "terminal", "calculatrice", "editeur"): cmd(f"ouvre {a}", 0.3); pump(0.2)
send("k", bytes((56, 1))); send("k", bytes((15, 1))); send("k", bytes((15, 0))); pump(0.3)
shot("tab")
send("k", bytes((56, 0))); pump(0.3)
c.kill(); c.wait(); time.sleep(0.3)
for n, (w, h) in (("petit", (1024, 600)), ("portable", (1366, 768))):
    c = subprocess.Popen(["/src/beretos-bureau", "--pont"], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    os.set_blocking(c.stdout.fileno(), False); send("s", struct.pack("<HH", w, h)); pump(0.8)
    shot(n)
    cmd("key 125", 0.1); pump(0.4); shot(n + "-menu")
    cmd("key 1", 0.1); cmd(f"click {w - 144} {h - 24}", 0.1); pump(0.4); shot(n + "-reglages")
    cmd("key 1", 0.1); pump(0.3); c.kill(); c.wait(); time.sleep(0.3)
print([x for x in open(f"/proc/{p.pid}/status").read().split("\n") if x.startswith(("VmRSS", "VmHWM"))])
s.send(b"quit"); print("sortie", p.wait(5))

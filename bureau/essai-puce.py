# L'aide JPEG absente ou defaillante : le bureau continue, avec libturbojpeg, sans attendre ni fuir.
# Lancer : essai.sh essai-3.txt <dossier> essai-puce.py
import os, socket, struct, subprocess, sys, time
subprocess.run(["gcc", "-O2", "-static", "-Wall", "-o", "/essai/fausse", "/src/aide/fausse.c", "-l:libturbojpeg.a"], check=True)
bad = 0
def check(nom, ok):
    global bad; bad += not ok; print("OK  " if ok else "RATE", nom, flush=True)
def proc(mot):
    r = []
    for d in os.listdir("/proc"):
        try:
            if d.isdigit() and open(f"/proc/{d}/cmdline", "rb").read().split(b"\0")[0].endswith(mot): r.append(int(d))
        except OSError: pass
    return r
def zombies(pid):
    n = 0
    for d in os.listdir("/proc"):
        try: s = open(f"/proc/{d}/stat").read(); t = s[s.rindex(")") + 2:].split(); n += t[0] == "Z" and int(t[1]) == pid
        except (OSError, ValueError): pass
    return n
class Client:
    def __init__(s):
        s.c = socket.socket(socket.AF_UNIX); s.c.connect("/essai/ecran"); s.c.setblocking(False)
        s.b = bytearray(); s.log = bytearray(); s.frames = 0; s.last = time.time(); s.send("s", struct.pack("<HH", 0, 0))
    def send(s, t, d=b""): s.c.sendall(t.encode() + struct.pack("<I", len(d)) + d)
    def run(s, dur):
        end = time.time() + dur
        while time.time() < end:
            try: d = s.c.recv(1 << 20)
            except BlockingIOError: time.sleep(0.001); continue
            if not d: return False
            s.b += d; s.log += d; o = 0
            while len(s.b) - o >= 5:
                t, n = chr(s.b[o]), struct.unpack_from("<I", s.b, o + 1)[0]
                if len(s.b) - o < 5 + n: break
                o += 5 + n
                if t == "F": s.frames += 1; s.last = time.time(); s.send("a")
            del s.b[:o]
        return True
def essai(mode, programme="/essai/fausse"):
    open("/essai/mode", "w").write(mode); open("/essai/fausse.log", "w").close()
    env = dict(os.environ, BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran", BUREAU_SON="non",
               BUREAU_JPEG=programme, BUREAU_JPEG_MIN="4096", PATH="/essai:/usr/bin:/bin")
    err = open("/essai/bureau.err", "w")
    p = subprocess.Popen(["/src/beretos-bureau", "--essai"], env=env, stderr=err)
    time.sleep(0.6)
    ctl = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); ctl.connect("/essai/s")
    c = Client(); c.run(0.6)
    pire = 0
    def bascule(n):  # une fenetre s'ouvre et se ferme : de grandes zones du fond (une photo) sont a renvoyer
        nonlocal pire
        for i in range(n):
            for cmd in (b"ouvre fichiers", b"key 56+62"):
                f0, t0 = c.frames, time.time(); ctl.send(cmd)
                while c.frames == f0 and time.time() - t0 < 2: c.run(0.002)
                pire = max(pire, time.time() - t0); c.run(0.25)
    bascule(2); fd0 = len(os.listdir(f"/proc/{p.pid}/fd")); bascule(6); fd1 = len(os.listdir(f"/proc/{p.pid}/fd"))
    log = open("/essai/fausse.log").read(); travaux = log.count("travail"); dit = open("/essai/bureau.err").read()
    ctl.send(b"ouvre fichiers"); c.run(1.5)
    ctl.send(b"shot /essai/attendu.ppm"); time.sleep(0.4)
    open("/essai/session.flux", "wb").write(c.log)
    exact = subprocess.run(["/essai/decode", "/essai/session.flux", "/essai/attendu.ppm"], capture_output=True, text=True).stdout
    return p, c, ctl, travaux, pire, fd0, fd1, dit, exact, log
def fin(p):
    p.kill(); p.wait()
    for x in proc(b"fausse"): os.kill(x, 9)
for mode, attendu in (("absente", None), ("sortie", "aide indisponible"), ("muette", "aide muette"), ("figee", "100 ms"), ("morte", "plant"), ("courte", "plant"),
                      ("enorme", "refus"), ("refus", "refus"), ("tronquee", "abim"), ("abimee", "abim"), ("taille", "abim"), ("noire", "abim"), ("ok", None)):
    p, c, ctl, travaux, pire, fd0, fd1, dit, exact, log = essai(mode, "/essai/nexiste" if mode == "absente" else "/essai/fausse")
    if mode == "muette": c.run(14); ctl.send(b"key 56+62"); c.run(0.5); ctl.send(b"ouvre fichiers"); c.run(0.5); dit = open("/essai/bureau.err").read()
    f0 = c.frames; ctl.send(b"key 56+62"); c.run(0.5)
    vivant = p.poll() is None and c.frames > f0
    ok = vivant and "OK " in exact and fd1 == fd0 and pire < 0.6 and (attendu is None or attendu in dit)
    check(f"{mode:9} : {travaux:2} travaux confies, pire attente d'une image {pire * 1000:4.0f} ms, descripteurs {fd0} -> {fd1}, zombies {zombies(p.pid)}, image finale {'exacte' if 'OK ' in exact else 'FAUSSE'}", ok)
    if not ok: print(dit, exact, log)
    if mode == "ok":
        check(f"ok : des zones passent bien par l'aide ; elle n'herite que de {log.split()[2]} descripteurs (0 a 3)", travaux >= 4 and log.split()[2] == "4")
        for i in range(30):  # 30 connexions : l'aide est arretee et relancee a chaque fois
            c.c.close(); c = Client(); c.run(0.15); ctl.send(b"ouvre fichiers"); c.run(0.15); ctl.send(b"key 56+62"); c.run(0.15)
        time.sleep(0.3); c.run(0.3)
        n = len(os.listdir(f"/proc/{p.pid}/fd"))
        check(f"30 reconnexions : descripteurs {fd0} -> {n}, aides en vie {len(proc(b'fausse'))}, zombies {zombies(p.pid)}, lancements {open('/essai/fausse.log').read().count('lancee')}",
              n <= fd0 + 1 and len(proc(b"fausse")) <= 1 and zombies(p.pid) <= 1 and p.poll() is None)
        c.c.close(); time.sleep(0.5)
        check(f"PC parti : aides en vie {len(proc(b'fausse'))}", not proc(b"fausse"))
    fin(p)
sys.exit(bad > 0)

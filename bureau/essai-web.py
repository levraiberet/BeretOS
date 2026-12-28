# Banc du navigateur : vrai serveur Wayland du bureau (wl_shm), client a distance branche (comme l'utilisateur), 4 fils.
# Lance par essai-web.sh. Les pages locales renvoient leurs chiffres au serveur HTTP d'ici (meme banc pour Firefox et Chromium).
#   demarrage|defilement|video|memoire|bench|sites <config.json> [repetitions]
import json, os, re, shutil, signal, socket, struct, subprocess, sys, threading, time, zlib
import http.server, socketserver, functools, random
env = dict(os.environ, BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran", BUREAU_WL="/essai/wl/wayland-0", PATH="/essai:/usr/bin:/bin")
now = time.monotonic
# ---------- serveur local : pages et balises ----------
os.makedirs("/essai/www", exist_ok=True)
os.link("/essai/v.mp4", "/essai/www/v.mp4")
random.seed(7)
W = "image réseau mémoire calcul fenêtre bureau rapide léger vidéo page texte ligne".split()
def article():  # page de presse factice : en-tete fixe, texte, images SVG, ombres
    h = []
    for i in range(150):
        p = " ".join(random.choice(W) for _ in range(90))
        h.append(f'<h2>Partie {i}</h2><img src="i{i%12}.svg" width=300 height=170 style="float:right;border-radius:12px;box-shadow:0 4px 18px #0004"><p>{p}</p>')
    return "".join(h)
for i in range(12):
    open(f"/essai/www/i{i}.svg", "w").write(f'<svg xmlns="http://www.w3.org/2000/svg" width="300" height="170"><defs><linearGradient id="g"><stop stop-color="hsl({i*30},70%,60%)"/><stop offset="1" stop-color="hsl({i*70},60%,35%)"/></linearGradient></defs><rect width="300" height="170" fill="url(#g)"/><circle cx="{60+i*15}" cy="90" r="50" fill="#fff6"/></svg>')
BALISE = "const B=o=>fetch('/b',{method:'POST',body:JSON.stringify(o),keepalive:true});"
open("/essai/www/page.html", "w").write(f"""<!doctype html><meta charset=utf-8><title>Page</title><body style="font:16px sans-serif;margin:0 40px;max-width:1500px"><div style="position:fixed;top:0;left:0;right:0;height:60px;background:#234;color:#fff;padding:20px;box-shadow:0 2px 12px #0006">En-tête fixe</div><div style="height:100px"></div>{article()}
<script>{BALISE}
let t=[],n=0;const boucle=x=>{{t.push([x,scrollY]);requestAnimationFrame(boucle)}};requestAnimationFrame(boucle);
addEventListener('load',()=>requestAnimationFrame(()=>requestAnimationFrame(()=>B({{quoi:'affichee',dcl:performance.getEntriesByType('navigation')[0].domContentLoadedEventEnd,fcp:(performance.getEntriesByName('first-contentful-paint')[0]||{{}}).startTime}}))));
addEventListener('keydown',e=>{{if(e.key=='r')t=[];if(e.key=='b'){{let d=[],m=0;for(let i=1;i<t.length;i++)if(t[i][1]!=t[i-1][1]){{d.push(t[i][0]-t[i-1][0]);m++}}d.sort((a,b)=>a-b);B({{quoi:'raf',n:m,med:d[m>>1],p95:d[m*95/100|0],max:d[m-1],y:scrollY}})}}}});</script>""")
open("/essai/www/video.html", "w").write(f"""<!doctype html><meta charset=utf-8><title>Vidéo</title><body style="margin:0;background:#000"><video id=v src=v.mp4 muted autoplay loop style="width:100vw;height:96vh"></video><script>{BALISE}
let a;v.addEventListener('playing',()=>{{if(a)return;a=1;setTimeout(()=>{{let q=v.getVideoPlaybackQuality(),n=q.totalVideoFrames,p=q.droppedVideoFrames,c=performance.now(),m=v.currentTime;setTimeout(()=>{{let r=v.getVideoPlaybackQuality();B({{quoi:'video',images:r.totalVideoFrames-n,perdues:r.droppedVideoFrames-p,duree:(performance.now()-c)/1000,l:v.videoWidth,h:v.videoHeight}})}},8000)}},1500)}},{{}});</script>""")
recu, arrive = [], threading.Event()
class H(http.server.SimpleHTTPRequestHandler):
    def log_message(s, *a): pass
    def do_GET(s):
        if s.path == "/page.html": recu.append({"quoi": "demande", "t": now()}); arrive.set()
        super().do_GET()
    def do_POST(s):
        o = json.loads(s.rfile.read(int(s.headers["Content-Length"]))); o["t"] = now(); recu.append(o); arrive.set()
        s.send_response(204); s.end_headers()
class S(socketserver.ThreadingMixIn, http.server.HTTPServer): daemon_threads = True; allow_reuse_address = True
srv = S(("127.0.0.1", 0), functools.partial(H, directory="/essai/www"))
threading.Thread(target=srv.serve_forever, daemon=True).start()
BASE = f"http://127.0.0.1:{srv.server_address[1]}/"
def balise(quoi, delai=60, depuis=0):
    fin = now() + delai
    while now() < fin:
        for o in recu[depuis:]:
            if o["quoi"] == quoi: return o
        arrive.wait(0.05); arrive.clear()
# ---------- bureau et client a distance ----------
def png(ppm, out):
    d = open(ppm, "rb").read(); _, wh, _, px = d.split(b"\n", 3); w, h = map(int, wh.split())
    raw = b"".join(b"\0" + px[y*w*3:(y+1)*w*3] for y in range(h))
    c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    open(out, "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw, 6)) + c(b"IEND", b""))
bureau = subprocess.Popen(["/src/beretos-bureau", "--essai"], env=env, stdout=subprocess.DEVNULL, stderr=open("/essai/bureau.log", "w"))
import atexit; atexit.register(bureau.kill)
ctl = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
for _ in range(100):
    try: ctl.connect("/essai/s"); break
    except OSError: time.sleep(0.05)
def shot(n):
    ctl.send(f"shot /essai/{n}.ppm".encode()); time.sleep(0.5); png(f"/essai/{n}.ppm", f"/essai/{n}.png"); os.unlink(f"/essai/{n}.ppm")
class Client:
    def __init__(s):
        s.p = subprocess.Popen(["/src/beretos-bureau", "--pont"], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        s.frames = 0; s.octets = 0; threading.Thread(target=s.lire, daemon=True).start(); s.verrou = threading.Lock(); s.send("s", struct.pack("<HH", 0, 0))
    def lire(s):
        b = bytearray()
        while True:
            d = s.p.stdout.read1(1 << 20)
            if not d: return
            b += d; s.octets += len(d); o = 0
            while len(b) - o >= 5:
                n = struct.unpack_from("<I", b, o + 1)[0]
                if len(b) - o < 5 + n: break
                if b[o] == ord("F"): s.frames += 1; s.send("a")
                o += 5 + n
            del b[:o]
    def send(s, t, d=b""):
        with s.verrou if hasattr(s, "verrou") else threading.Lock():
            s.p.stdin.write(t.encode() + struct.pack("<I", len(d)) + d); s.p.stdin.flush()
# ---------- navigateur ----------
def arbre(pid):
    enfants = {}
    for p in os.listdir("/proc"):
        if p.isdigit():
            try: s = open(f"/proc/{p}/stat").read()
            except OSError: continue
            enfants.setdefault(int(s.rsplit(") ", 1)[1].split()[1]), []).append(int(p))
    out, todo = [], [pid]
    while todo: p = todo.pop(); out.append(p); todo += enfants.get(p, [])
    return out
TCK = os.sysconf("SC_CLK_TCK")
def cpu(pid):  # secondes de processeur de tout l'arbre (fils morts compris via cutime)
    n = 0
    for p in arbre(pid):
        try: f = open(f"/proc/{p}/stat").read().rsplit(") ", 1)[1].split()
        except OSError: continue
        n += sum(int(x) for x in f[11:15])
    return n / TCK
def memoire(pid):
    tot = {"Pss": 0, "Private_Dirty": 0, "n": 0}
    for p in arbre(pid):
        try: s = open(f"/proc/{p}/smaps_rollup").read()
        except OSError: continue
        for k in ("Pss", "Private_Dirty"):
            m = re.search(rf"^{k}:\s+(\d+)", s, re.M)
            if m: tot[k] += int(m[1]) / 1024
        tot["n"] += 1
    return tot
class Nav:
    def __init__(s, cfg, url=None, trace=False, profil=None, extra=()):
        s.cfg = cfg; m = "/tmp/maison-web"
        if profil is None: profil = m + "/p"; shutil.rmtree("/atelier" + m, ignore_errors=True); os.makedirs("/atelier" + profil)
        e = dict(HOME=m, XDG_RUNTIME_DIR="/tmp", WAYLAND_DISPLAY="/essai/wl/wayland-0", GDK_BACKEND="wayland", MOZ_ENABLE_WAYLAND="1", MOZ_DISABLE_WAYLAND_PROXY="1", MOZ_CRASHREPORTER_DISABLE="1", NO_AT_BRIDGE="1", LANG="fr_FR.UTF-8", PATH="/usr/bin:/bin", **cfg.get("env", {}))
        if trace: e["WAYLAND_DEBUG"] = "1"
        if cfg.get("nav") == "chromium":
            args = ["/usr/bin/chromium-browser", "--ozone-platform=wayland", "--disable-gpu", "--no-sandbox", "--no-first-run", "--no-default-browser-check", "--password-store=basic", "--lang=fr", "--user-data-dir=" + profil, *cfg.get("args", []), *extra]
        else:
            if cfg.get("prefs") is not None:
                open("/atelier" + profil + "/user.js", "w").write("".join(f"user_pref({json.dumps(k)}, {json.dumps(v)});\n" for k, v in cfg["prefs"].items()))
            args = ["/usr/bin/firefox-esr", "--name", "firefox", "-no-remote", "-profile", profil, *cfg.get("args", []), *extra]
        if url: args.append(url)
        pol = "/atelier/usr/lib/firefox-esr/distribution/policies.json"  # une politique par configuration, au besoin
        if cfg.get("politique") and cfg.get("nav") != "chromium": os.unlink(pol); shutil.copy("/atelier" + cfg["politique"], pol)
        s.t0 = now(); s.image = None; s.journal = []
        s.p = subprocess.Popen(["/usr/sbin/chroot", "/atelier", "/usr/bin/env", "-i"] + [f"{k}={v}" for k, v in e.items()] + cfg.get("devant", []) + args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, start_new_session=True)
        threading.Thread(target=s.lire, daemon=True).start()
    def lire(s):
        for l in s.p.stderr:
            t = now()
            if l.startswith(b"["):
                if s.image is None and b"wl_surface" in l and b".attach(wl_buffer" in l: s.image = t - s.t0
            elif len(s.journal) < 400: s.journal.append(l.decode(errors="replace"))
    def fin(s, doux=True):
        if doux:
            try: os.killpg(s.p.pid, signal.SIGTERM)
            except OSError: pass
        try: s.p.wait(8)
        except subprocess.TimeoutExpired: pass
        for p in arbre(s.p.pid):
            try: os.kill(p, signal.SIGKILL)
            except OSError: pass
        try: os.killpg(s.p.pid, signal.SIGKILL)
        except OSError: pass
        s.p.wait()
        open("/essai/nav.log", "w").write("".join(s.journal))
def fils(pid, n=24):  # processeur par fil (processus / fil), pour savoir ou il passe
    T = {}
    for p in arbre(pid):
        try:
            cl = open(f"/proc/{p}/cmdline", "rb").read().split(b"\0"); nom = cl[-2].decode() if b"-contentproc" in cl else cl[0].decode().rsplit("/", 1)[-1]
            for t in os.listdir(f"/proc/{p}/task"):
                c, f = open(f"/proc/{p}/task/{t}/stat").read().split("(", 1)[1].rsplit(") ", 1); f = f.split()
                v = (int(f[11]) + int(f[12])) / TCK; k = f"{nom}:{p}/{re.sub(' ?#?[0-9]+$', '', c)}"; T[k] = T.get(k, 0) + v
        except OSError: pass
    print("  fils :", " | ".join(f"{k} {v:.2f}" for k, v in sorted(T.items(), key=lambda x: -x[1])[:n]), flush=True)
def repos(pid, seuil=0.08, delai=40):  # attend que le navigateur ne fasse presque plus rien
    fin = now() + delai; a = cpu(pid); calme = 0
    while now() < fin and calme < 3:
        time.sleep(0.5); b = cpu(pid); calme = calme + 1 if (b - a) / 0.5 < seuil else 0; a = b
def vider(racine="/atelier"):  # sort du cache du noyau les fichiers du navigateur ("a froid")
    os.sync()
    for d in ("usr/lib/firefox-esr", "usr/lib/chromium", "usr/share/fonts", "usr/share/icons", "tmp/maison-web"):
        for r, _, fs in os.walk(f"{racine}/{d}"):
            for f in fs:
                try: fd = os.open(os.path.join(r, f), os.O_RDONLY); os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_DONTNEED); os.close(fd)
                except OSError: pass
def q(v):
    v = sorted(x for x in v if x is not None)
    return f"{v[len(v)//2]:.2f} [{v[0]:.2f}-{v[-1]:.2f}]" if v else "-"
def resume(nom, L):
    cles = sorted({k for r in L for k, v in r.items() if isinstance(v, (int, float))})
    print(f"{nom} n={len(L)} : " + " ; ".join(f"{k} {q([r.get(k) for r in L])}" for k in cles), flush=True)
# ---------- mesures ----------
def roder(cfg, profil, attente=0):  # premier lancement d'un profil, ferme proprement (comme l'utilisateur ferme la fenetre)
    port = random.SystemRandom().randrange(20000, 60000); m = profil
    shutil.rmtree("/atelier/tmp/maison-web", ignore_errors=True); os.makedirs("/atelier" + m)
    k = len(recu); n = Nav(dict(cfg, prefs=dict(cfg.get("prefs") or {}, **{"marionette.port": port, "remote.prefs.recommended": False})), BASE + "page.html", profil=m, extra=["--marionette"])
    balise("affichee", depuis=k); repos(n.p.pid); time.sleep(attente)
    Marionette(port).cmd("Marionette:Quit", {"flags": ["eForceQuit"]}); n.p.wait(30); n.fin(False); time.sleep(0.5)
def demarrage(cfg):
    """neuf : profil neuf ; chaud : profil existant ; froid : profil existant, fichiers hors cache ; accueil : sans URL."""
    r = {}
    for sorte in cfg.get("sortes", ["neuf", "chaud", "froid"]):
        if sorte != "neuf":
            if cfg.get("nav") == "chromium": n = Nav(cfg, BASE + "page.html"); balise("affichee"); repos(n.p.pid); n.fin()
            else: roder(cfg, "/tmp/maison-web/p")
        if sorte == "froid": vider()
        k = len(recu)
        url = None if cfg.get("sans_url") else BASE + "page.html"
        c2, extra = cfg, ()
        if cfg.get("quitter"):  # fin propre par Marionette : le profileur n'ecrit son fichier qu'a une vraie fermeture
            port = random.SystemRandom().randrange(20000, 60000); extra = ["--marionette"]
            c2 = dict(cfg, prefs=dict(cfg.get("prefs") or {}, **{"marionette.port": port, "remote.prefs.recommended": False}))
        n = Nav(c2, url, trace=True, profil=None if sorte == "neuf" else "/tmp/maison-web/p", extra=extra)
        o = balise("affichee", 40, k) if url else None
        fin = now() + 30
        while n.image is None and now() < fin: time.sleep(0.02)
        r[sorte + "_fenetre"] = n.image
        if o: r[sorte + "_page"] = o["t"] - n.t0; d = balise("demande", 1, k); r[sorte + "_demande"] = d["t"] - n.t0 if d else None
        repos(n.p.pid); r[sorte + "_cpu"] = cpu(n.p.pid); r[sorte + "_calme"] = now() - n.t0 - 1.5
        if cfg.get("shot"): shot("demarrage-" + sorte)
        if cfg.get("fils"): fils(n.p.pid)
        if cfg.get("quitter"): Marionette(port).cmd("Marionette:Quit", {"flags": ["eForceQuit"]}); n.p.wait(30); n.fin(False)
        else: n.fin()
    return r
def ouvrir(cfg, url):
    n = Nav(cfg, url); time.sleep(0.5); return n
def defilement(cfg):
    k = len(recu); n = ouvrir(cfg, BASE + "page.html"); balise("affichee", 40, k); repos(n.p.pid)
    c = Client(); time.sleep(0.5); ctl.send(b"key 125+103"); time.sleep(1.5); c.send("m", struct.pack("<HH", 900, 600)); c.send("b", bytes((0, 1))); c.send("b", bytes((0, 0))); time.sleep(0.8)
    ctl.send(b"key 19"); time.sleep(0.3)  # r : remise a zero des images comptees
    f0, o0, a, b, t0 = c.frames, c.octets, cpu(n.p.pid), cpu(bureau.pid), now()
    for i in range(cfg.get("crans", 45)): c.send("f", struct.pack("<h", -120)); time.sleep(0.1)  # 10 crans de molette par seconde
    time.sleep(0.8); d = now() - t0
    r = {"ips_distant": (c.frames - f0) / d, "cpu_nav_s": cpu(n.p.pid) - a, "cpu_bureau_s": cpu(bureau.pid) - b, "Mo": (c.octets - o0) / 1e6}
    k = len(recu); ctl.send(b"key 48"); o = balise("raf", 8, k)  # b : bilan
    if o: r.update(images=o["n"], ips=1000 / o["med"] if o["med"] else 0, img_p95_ms=o["p95"], img_max_ms=o["max"], pixels=o["y"])
    if cfg.get("shot"): shot("defilement")
    c.p.kill(); n.fin(); return r
def video(cfg):
    k = len(recu); n = ouvrir(cfg, BASE + "video.html"); c = Client(); time.sleep(2.5); ctl.send(b"key 125+103"); time.sleep(1.5)
    f0, a, b, t0 = c.frames, cpu(n.p.pid), cpu(bureau.pid), now()
    time.sleep(5); d = now() - t0
    r = {"ips_distant": (c.frames - f0) / d, "cpu_nav_pct": (cpu(n.p.pid) - a) / d * 100, "cpu_bureau_pct": (cpu(bureau.pid) - b) / d * 100}
    o = balise("video", 30, k)
    if o: r.update(ips_video=o["images"] / o["duree"], perdues=o["perdues"])
    if cfg.get("shot"): shot("video")
    c.p.kill(); n.fin(); return r
def mem(cfg):
    r = {}
    n = Nav(cfg, BASE + "page.html"); balise("affichee"); time.sleep(10); repos(n.p.pid); m = memoire(n.p.pid); r.update(pss_1=m["Pss"], proc_1=m["n"])
    a = cpu(n.p.pid); time.sleep(10); r["cpu_repos_pct"] = (cpu(n.p.pid) - a) * 10
    n.fin(); return r
def speedometer(cfg):
    """Speedometer 3 local (dans /atelier/opt/speedo, balise ajoutee a index.html), fenetre agrandie."""
    if not os.path.exists("/essai/www/speedo"):
        shutil.copytree("/atelier/opt/speedo", "/essai/www/speedo", ignore=shutil.ignore_patterns(".git*", "node_modules", "*.md"))
        open("/essai/www/speedo/index.html", "a").write("<script>" + BALISE + "let fait;setInterval(()=>{const r=document.getElementById('result-number');if(!fait&&r&&r.textContent.trim()){fait=1;B({quoi:'score',score:parseFloat(r.textContent)})}},1000)</script>")
    k = len(recu); n = ouvrir(cfg, BASE + "speedo/index.html?iterationCount=" + str(cfg.get("tours", 3))); time.sleep(1.5); ctl.send(b"key 125+103"); time.sleep(1)
    n2 = now(); a = cpu(n.p.pid)
    ctl.send(b"key 1"); o = None
    c = Client(); time.sleep(0.5); c.send("m", struct.pack("<HH", 960, cfg.get("y", 620))); c.send("b", bytes((0, 1))); c.send("b", bytes((0, 0)))
    time.sleep(2); c.p.kill(); o = balise("score", 400, k)
    r = {"score": o["score"] if o else None, "duree_s": now() - n2}
    if cfg.get("shot"): shot("speedometer")
    n.fin(); return r
exec(open("/essai/essai-web-sites.py").read()) if os.path.exists("/essai/essai-web-sites.py") else None
MESURES = dict(demarrage=demarrage, defilement=defilement, video=video, memoire=mem, speedometer=speedometer, **globals().get("PLUS", {}))
quoi, cfgs = sys.argv[1], json.loads(sys.argv[2]); rep = int(sys.argv[3]) if len(sys.argv) > 3 else 5
res = {nom: [] for nom in cfgs}
for i in range(rep):  # les configurations alternent : la charge des voisins touche tout le monde
    for nom, cfg in (list(cfgs.items())[::-1] if i % 2 else cfgs.items()):
        try: x = MESURES[quoi](dict(cfg, _nom=nom))
        except Exception as e: import traceback; traceback.print_exc(); x = {}
        res[nom].append(x); print(f"  [{i}] {nom} {json.dumps({k: round(v, 2) if isinstance(v, float) else v for k, v in x.items()})}", flush=True)
        recu.clear()
for nom in cfgs: resume(nom, res[nom])
json.dump(res, open(f"/essai/{quoi}.json", "w"))
ctl.send(b"quit")

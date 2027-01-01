# Vrais sites (Internet du serveur de construction) pilotes par Marionette : temps, octets, processeur, memoire. Charge par essai-web.py.
# Chaque mesure part d'une copie du meme profil deja rode (listes d'uBlock compilees, cache HTTP sans le site).
# Aucun compte, aucun contournement : on clique seulement "Tout refuser" quand le site le propose.
class Marionette:
    def __init__(s, port):
        fin = now() + 40
        while True:
            try: s.s = socket.create_connection(("127.0.0.1", port), 2); break
            except OSError:
                if now() > fin: raise
                time.sleep(0.2)
        s.s.settimeout(90); s.b = b""; s.n = 0; s.lire(); s.cmd("WebDriver:NewSession", {"pageLoadStrategy": "normal"})
    def lire(s):
        while True:
            i = s.b.find(b":")
            if i > 0 and len(s.b) - i - 1 >= int(s.b[:i]):
                n = int(s.b[:i]); m = s.b[i+1:i+1+n]; s.b = s.b[i+1+n:]; return json.loads(m)
            d = s.s.recv(1 << 16)
            if not d: raise OSError("Marionette ferme")
            s.b += d
    def cmd(s, nom, p={}):
        s.n += 1; m = json.dumps([0, s.n, nom, p]).encode(); s.s.sendall(str(len(m)).encode() + b":" + m); r = s.lire()
        if r[2]: raise RuntimeError(r[2]["message"][:300])
        return r[3]
    def js(s, code, *a, chrome=False):
        s.cmd("Marionette:SetContext", {"value": "chrome" if chrome else "content"})
        return s.cmd("WebDriver:ExecuteScript", {"script": code, "args": list(a), "sandbox": "system" if chrome else "default"}).get("value")
COMPTE = """const w=Services.wm.getMostRecentWindow('navigator:browser'); w.__n={o:0,n:0,h:{}};
if(!w.__obs){w.__obs={observe(c){try{c.QueryInterface(Ci.nsIHttpChannel); w.__n.o+=c.transferSize; w.__n.n++; w.__n.h[c.URI.host]=(w.__n.h[c.URI.host]||0)+c.transferSize}catch(e){}}};
Services.obs.addObserver(w.__obs,'http-on-stop-request')}"""
CLIC = """const re=new RegExp(arguments[0],'i');
for(const b of document.querySelectorAll('button,[role=button],a,span[class*=continue]')){const t=(b.textContent||b.getAttribute('aria-label')||'').replace(/\\s+/g,' ').trim().replace(/ ?→$/,'');if(t.length<40&&re.test(t)&&b.getClientRects().length){b.click();return t}}return null"""
CHOIX = dict(refuser="^(tout refuser|refuser tout|continuer sans accepter|reject all|tout rejeter|refuser$)", accepter="^(tout accepter|accepter tout|accepter et continuer|accepter & continuer|accepter|accepter et fermer|accepter & fermer|j.accepte|accept all)")
def consentir(m, choix):  # la banniere est souvent dans un cadre
    x = m.js(CLIC, CHOIX[choix])
    if x: return x
    for i in range(min(m.js("return document.querySelectorAll('iframe').length"), 12)):
        try:
            m.cmd("WebDriver:SwitchToFrame", {"id": i}); x = m.js(CLIC, CHOIX[choix])
        except RuntimeError: pass
        finally: m.cmd("WebDriver:SwitchToFrame", {"id": None})
        if x: return x
def profil_rode(cfg, nom):
    m = "/tmp/rode-web/" + nom
    if not os.path.isdir("/atelier" + m):
        roder(cfg, m, cfg.get("rodage", 40))
    d = "/tmp/maison-web/p"; shutil.rmtree("/atelier" + d, ignore_errors=True); shutil.copytree("/atelier" + m, "/atelier" + d, symlinks=True, ignore_dangling_symlinks=True)
    for f in ("lock", ".parentlock"):
        try: os.unlink(f"/atelier{d}/{f}")
        except OSError: pass
    return d
def piloter(cfg, nom):
    d = profil_rode(cfg, nom); port = random.SystemRandom().randrange(20000, 60000)
    cfg = dict(cfg, prefs=dict(cfg.get("prefs") or {}, **{"marionette.port": port, "remote.prefs.recommended": False}))
    n = Nav(cfg, BASE + "page.html", profil=d, extra=["--marionette", "-remote-allow-system-access"]); return n, Marionette(port)
def sites(cfg):
    r = {}
    for court, url in cfg["sites"].items():
        n, m = piloter(cfg, cfg["_nom"])
        try:
            repos(n.p.pid, delai=20); m.cmd("WebDriver:SetWindowRect", {"width": 1600, "height": 1000}); m.js(COMPTE, chrome=True); m.cmd("Marionette:SetContext", {"value": "content"})
            m.cmd("WebDriver:SetTimeouts", {"pageLoad": 60000, "script": 30000})
            a, t0 = cpu(n.p.pid), now()
            try: m.cmd("WebDriver:Navigate", {"url": url})
            except RuntimeError as e: print("  ", court, e)
            r[court + "_charge_s"] = now() - t0
            fcp = m.js("return (performance.getEntriesByName('first-contentful-paint')[0]||{}).startTime||null"); r[court + "_fcp_s"] = fcp / 1000 if fcp else None
            time.sleep(3); refus = consentir(m, cfg.get("consentement", "refuser")); time.sleep(3)
            if cfg.get("recharger"): m.js(COMPTE, chrome=True); m.cmd("Marionette:SetContext", {"value": "content"}); a, t0 = cpu(n.p.pid), now(); m.cmd("WebDriver:Refresh"); r[court + "_recharge_s"] = now() - t0
            time.sleep(10)
            oct = m.js("const w=Services.wm.getMostRecentWindow('navigator:browser');return w.__n", chrome=True)
            r[court + "_Mo"] = oct["o"] / 1e6; r[court + "_req"] = oct["n"]; r[court + "_cpu_s"] = cpu(n.p.pid) - a; r[court + "_Mio"] = memoire(n.p.pid)["Pss"]
            a = cpu(n.p.pid); time.sleep(5); r[court + "_cpu_apres_pct"] = (cpu(n.p.pid) - a) * 20
            if "youtube" in court:
                v = "const v=document.querySelector('video');return v?[v.currentTime,v.paused,v.videoHeight,v.getVideoPlaybackQuality().droppedVideoFrames,!!document.querySelector('.ad-showing')]:null"
                x = m.js("const v=document.querySelector('video');if(v){v.muted=true;v.play()}return 1"); time.sleep(3); x = m.js(v); time.sleep(5); y = m.js(v)
                if x and y: r[court + "_avance_s"] = y[0] - x[0]; r[court + "_hauteur"] = y[2]; r[court + "_pub"] = int(y[4]); r[court + "_perdues"] = y[3] - x[3]
            if cfg.get("shot"): shot(f"{court}-{cfg['_nom']}")
            print("  ", court, "refus:", refus, "| hotes les plus lourds:", sorted(oct["h"].items(), key=lambda x: -x[1])[:5], flush=True)
        except Exception as e: print("  ", court, "ECHEC", repr(e)[:200])
        finally: n.fin()
    return r
PLUS = dict(sites=sites)

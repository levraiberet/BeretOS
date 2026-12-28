# Lit un profil du profileur de Firefox (MOZ_PROFILER_STARTUP) : longs marqueurs et grands trous du fil principal.
#   python3 essai-web-profil.py prof.json [seuil_ms] [fin_ms]
import json, sys
p = json.load(open(sys.argv[1])); seuil = float(sys.argv[2]) if len(sys.argv) > 2 else 40; fin = float(sys.argv[3]) if len(sys.argv) > 3 else 6000
base = p["meta"]["startTime"]
def procs(x):
    yield x
    for c in x.get("processes", []): yield from procs(c)
L = []
for pr in procs(p):
    d = pr["meta"]["startTime"] - base
    for t in pr["threads"]:
        m = t["markers"]; S = {k: i for i, k in enumerate(m["schema"])}; noms = t["stringTable"]; qui = f'{t.get("processType")}:{t.get("pid")}/{t["name"]}'
        ouverts = {}
        for row in m["data"]:
            nom = noms[row[S["name"]]]; a, b, ph = row[S["startTime"]], row[S["endTime"]], row[S["phase"]]
            data = row[S["data"]] if len(row) > S["data"] else None
            info = json.dumps({k: v for k, v in (data or {}).items() if k != "stack"}, ensure_ascii=False)[:150]
            if ph == 2: ouverts[nom] = a; continue
            if ph == 3: a = ouverts.pop(nom, None)
            if a is None: continue
            dur = (b - a) if ph in (1, 3) and b is not None else 0
            a += d
            if a < fin and (dur >= seuil or (ph == 0 and t["name"] == "GeckoMain" and any(k in nom for k in ("Paint", "Startup", "startup", "profile-", "sessionstore", "browser-delayed", "final-ui", "Navigation", "DOMContent", "Load")))): L.append((a, dur, qui, nom, info))
for a, dur, qui, nom, info in sorted(L): print(f"{a:7.0f} {dur:7.0f} {qui:45.45} {nom} {info}")

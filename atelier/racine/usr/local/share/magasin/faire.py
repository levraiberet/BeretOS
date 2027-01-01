#!/usr/bin/python3 -I
# faire.py <dossier des APKINDEX et cache apk> <catalogue> : ecrit dans le catalogue les tailles, la licence et la
# version lues dans l'index signe des depots Alpine. A relancer sur un PC Linux x86-64, pas sur le mini PC. Les paquets sont
# resolus par "apk add --simulate" : taille installee et telechargement = ce qui s'ajoute a la base commune.
# APK="commande apk avec --root, --keys-dir, --repositories-file et --cache-dir" (voir l'en-tete du catalogue).
import glob, os, re, shlex, subprocess, sys, tarfile
from concurrent.futures import ThreadPoolExecutor
cache, catalogue = sys.argv[1:3]
APK = shlex.split(os.environ["APK"])
P = {}
for f in glob.glob(cache + "/APKINDEX*.gz"):
    for bloc in tarfile.open(f, "r:gz").extractfile("APKINDEX").read().decode().split("\n\n"):
        r = dict(l.split(":", 1) for l in bloc.split("\n") if ":" in l)
        if "P" in r: P[r["P"]] = r
ici = os.path.dirname(os.path.realpath(__file__))
APKBASE, NETBASE = [b.split() for b in re.findall(r"add --initdb (.*?) \|\|", open(ici + "/../../bin/magasin", encoding="utf-8").read().replace("\\\n", " "), re.S)]  # la base commune, puis celle de .NET
def pose(paquets):
    r = subprocess.run(APK + ["add", "--simulate"] + paquets, capture_output=True, text=True)
    if r.returncode: sys.exit("apk refuse %s : %s" % (paquets, r.stderr))
    return set(re.findall(r"Installing (\S+) ", r.stdout))
BASE = {"apk": APKBASE, "net": NETBASE}
deja = {s: pose(b) for s, b in BASE.items()}
def une(ligne):
    c = ligne.split("|")
    if ligne.startswith("#") or len(c) < 16 or c[4] not in BASE: return ligne
    pk = c[5].split()
    for p in pk:
        if p not in P: sys.exit("paquet absent de l'index : " + p)
    plus = pose(BASE[c[4]] + pk) - deja[c[4]]
    c[9] = str(max(1, round(sum(int(P[p]["I"]) for p in plus) / 1e6)))
    lic = P[pk[0]].get("L", "")
    c[13] = lic if lic != "custom" else "Voir le site de l'éditeur"
    c[14] = str(max(1, round(sum(int(P[p]["S"]) for p in plus) / 1e6)))
    c[15] = re.sub(r"-r\d+$", "", P[pk[0]]["V"])
    return "|".join(c)
lignes = open(catalogue, encoding="utf-8").read().rstrip("\n").split("\n")
with ThreadPoolExecutor(8) as ex: lignes = list(ex.map(une, lignes))
open(catalogue, "w", encoding="utf-8", newline="\n").write("\n".join(lignes) + "\n")
print(sum(1 for l in lignes if not l.startswith("#")), "applications")

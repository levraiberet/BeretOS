# Racine Debian stable minimale : l'image officielle debian:trixie-slim, chaque couche verifiee par son empreinte.
import hashlib, json, os, subprocess, sys, urllib.request
R, H = sys.argv[1], "https://registry-1.docker.io/v2/library/debian"
def lire(url, entetes={}): return urllib.request.urlopen(urllib.request.Request(url, headers=entetes), timeout=60)
jeton = json.load(lire("https://auth.docker.io/token?service=registry.docker.io&scope=repository:library/debian:pull"))["token"]
E = {"Authorization": "Bearer " + jeton, "Accept": "application/vnd.oci.image.index.v1+json, application/vnd.oci.image.manifest.v1+json, application/vnd.docker.distribution.manifest.list.v2+json, application/vnd.docker.distribution.manifest.v2+json"}
def verifie(url, empreinte):
    d = lire(url, E).read()
    if "sha256:" + hashlib.sha256(d).hexdigest() != empreinte: sys.exit("empreinte fausse")
    return d
index = json.load(lire(H + "/manifests/trixie-slim", E))
m = next(m for m in index["manifests"] if m["platform"]["architecture"] == "amd64" and m["platform"]["os"] == "linux")
for c in json.loads(verifie(H + "/manifests/" + m["digest"], m["digest"]))["layers"]:
    subprocess.run(["tar", "-xzf", "-", "-C", R, "--no-same-owner" if os.environ.get("MAGASIN_ESSAI") else "--numeric-owner"], input=verifie(H + "/blobs/" + c["digest"], c["digest"]), check=True)

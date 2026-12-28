#!/usr/bin/env python3
"""Télécharge les images de test (Docker Hub), vérifie chaque sha256 et fige les digests."""
import hashlib
import json
import sys
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
LOCK = HERE / "images.lock.json"
IMAGES = {"library/alpine": "3.22"}
ACCEPT = ", ".join([
    "application/vnd.oci.image.index.v1+json",
    "application/vnd.docker.distribution.manifest.list.v2+json",
    "application/vnd.oci.image.manifest.v1+json",
    "application/vnd.docker.distribution.manifest.v2+json"])


def get(url, headers=None):
    with urllib.request.urlopen(urllib.request.Request(url, headers=headers or {}), timeout=60) as r:
        return r.read()


def main(cache):
    cache = Path(cache)
    blobs = cache / "blobs"
    blobs.mkdir(parents=True, exist_ok=True)
    lock = json.loads(LOCK.read_text()) if LOCK.exists() else {}
    index = {}
    for repo, tag in IMAGES.items():
        tok = json.loads(get(f"https://auth.docker.io/token?service=registry.docker.io&scope=repository:{repo}:pull"))["token"]
        h = {"Authorization": f"Bearer {tok}", "Accept": ACCEPT}
        base = f"https://registry-1.docker.io/v2/{repo}"
        digest = lock.get(repo, {}).get("digest")
        if not digest:
            idx = json.loads(get(f"{base}/manifests/{tag}", h))
            digest = next(m["digest"] for m in idx["manifests"]
                          if m["platform"].get("architecture") == "amd64" and m["platform"].get("os") == "linux")

        def fetch(kind, d):
            path = blobs / d.split(":")[1]
            data = path.read_bytes() if path.exists() else get(f"{base}/{kind}/{d}", h)
            if "sha256:" + hashlib.sha256(data).hexdigest() != d:
                sys.exit(f"somme incorrecte pour {repo}@{d}")
            path.write_bytes(data)
            return data

        man = json.loads(fetch("manifests", digest))
        for part in [man["config"], *man["layers"]]:
            fetch("blobs", part["digest"])
        index[repo] = {"tag": tag, "digest": digest, "mediaType": man["mediaType"]}
        lock[repo] = {"tag": tag, "digest": digest}
    (cache / "index.json").write_text(json.dumps(index, indent=1))
    if not LOCK.exists():
        LOCK.write_text(json.dumps(lock, indent=1) + "\n")
    print(json.dumps(index, indent=1))


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else HERE / "cache" / "registry")

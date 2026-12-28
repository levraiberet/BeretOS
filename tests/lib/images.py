"""Archives OCI (pour `podman load`) construites depuis le cache vérifié : rien ne vient d'Internet."""
import io
import json
import tarfile
from pathlib import Path

BASE = "localhost/bt/base:1"


def oci_archive(cache, repo="library/alpine", name=BASE):
    cache = Path(cache)
    img = json.loads((cache / "index.json").read_text())[repo]
    man_hex = img["digest"].split(":")[1]
    man_bytes = (cache / "blobs" / man_hex).read_bytes()
    man = json.loads(man_bytes)
    index = {"schemaVersion": 2, "manifests": [{
        "mediaType": img["mediaType"], "digest": img["digest"], "size": len(man_bytes),
        "annotations": {"org.opencontainers.image.ref.name": name}}]}
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w") as tar:
        def add(path, data):
            ti = tarfile.TarInfo(path)
            ti.size = len(data)
            tar.addfile(ti, io.BytesIO(data))

        add("oci-layout", b'{"imageLayoutVersion":"1.0.0"}')
        add("index.json", json.dumps(index).encode())
        for d in [img["digest"], man["config"]["digest"], *[layer["digest"] for layer in man["layers"]]]:
            h = d.split(":")[1]
            add(f"blobs/sha256/{h}", (cache / "blobs" / h).read_bytes())
    return buf.getvalue()

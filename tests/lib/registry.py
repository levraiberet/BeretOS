"""Registre OCI en lecture seule, servi depuis le cache local : mêmes images partout, sans Internet."""
import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


class _Handler(BaseHTTPRequestHandler):
    root = None

    def log_message(self, *a):
        pass

    def _send(self, body, ctype, digest=None, head=False):
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Docker-Distribution-Api-Version", "registry/2.0")
        if digest:
            self.send_header("Docker-Content-Digest", digest)
        self.end_headers()
        if not head:
            self.wfile.write(body)

    def _route(self, head):
        p = self.path.split("?")[0].strip("/").split("/")
        if p == ["v2"]:
            return self._send(b"{}", "application/json", head=head)
        index = json.loads((self.root / "index.json").read_text())
        if len(p) >= 4 and p[0] == "v2" and p[-2] in ("manifests", "blobs"):
            repo, ref = "/".join(p[1:-2]), p[-1]
            img = index.get(repo)
            if img:
                if p[-2] == "manifests" and (ref == img["tag"] or ref == img["digest"]):
                    ref = img["digest"]
                blob = self.root / "blobs" / ref.replace("sha256:", "")
                if ref.startswith("sha256:") and blob.is_file():
                    data = blob.read_bytes()
                    ctype = "application/octet-stream"
                    if p[-2] == "manifests":
                        ctype = img["mediaType"]
                    return self._send(data, ctype, ref, head)
        self.send_error(404)

    def do_GET(self):
        self._route(False)

    def do_HEAD(self):
        self._route(True)


def serve(root, port=0):
    handler = type("H", (_Handler,), {"root": Path(root)})
    srv = ThreadingHTTPServer(("127.0.0.1", port), handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv

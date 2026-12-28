"""Faux PC : heure (en-tête Date) et santé sur 8077, registres local et TLS."""
import json
import ssl
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from . import registry


class PCServer:
    def __init__(self, port=8077):
        posts = self.posts = []

        class H(BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def do_GET(self):
                self.send_response(200)  # ajoute l'en-tête Date
                self.send_header("Content-Length", "0")
                self.end_headers()

            def do_POST(self):
                body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
                try:
                    posts.append((time.monotonic(), json.loads(body)))
                except ValueError:
                    posts.append((time.monotonic(), {"invalide": body.decode(errors="replace")}))
                self.send_response(200)
                self.send_header("Content-Length", "0")
                self.end_headers()

        self.srv = ThreadingHTTPServer(("127.0.0.1", port), H)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def close(self):
        self.srv.shutdown()


def tls_registry(root, workdir, ips):
    """Registre HTTPS avec une AC jetable (valide à partir d'aujourd'hui)."""
    w = Path(workdir)
    w.mkdir(parents=True, exist_ok=True)
    san = ",".join(f"IP:{ip}" for ip in ips)
    (w / "ext.cnf").write_text(f"subjectAltName={san}\nextendedKeyUsage=serverAuth\nbasicConstraints=CA:FALSE\n")

    def ossl(*a):
        subprocess.run(["openssl", *a], cwd=w, check=True, capture_output=True)

    ossl("req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", "ca.key", "-out", "ca.crt",
         "-days", "30", "-subj", "/CN=BeretOS test CA")
    ossl("req", "-newkey", "rsa:2048", "-nodes", "-keyout", "srv.key", "-out", "srv.csr", "-subj", "/CN=registre")
    ossl("x509", "-req", "-in", "srv.csr", "-CA", "ca.crt", "-CAkey", "ca.key", "-CAcreateserial",
         "-out", "srv.crt", "-days", "30", "-extfile", "ext.cnf")
    srv = registry.serve(root)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(w / "srv.crt", w / "srv.key")
    srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    return srv, (w / "ca.crt").read_bytes()

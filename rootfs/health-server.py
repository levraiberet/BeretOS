#!/usr/bin/env python3
"""Faux serveur du PC pour les essais : en-tete Date sur GET /, journal des POST."""
import http.server, time

class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.end_headers()
        print(f"{time.strftime('%T')} GET {self.path}", flush=True)

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        print(f"{time.strftime('%T')} {self.path} {self.headers.get('Content-Type')} {body.decode()}", flush=True)
        self.send_response(200)
        self.end_headers()

    def log_message(self, *a):
        pass

http.server.HTTPServer(("127.0.0.1", 8077), H).serve_forever()

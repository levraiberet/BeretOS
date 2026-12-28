#!/usr/bin/env python3
"""Faux PC en mode sans administrateur : DHCP (sans routeur ni DNS) et serveur
8077 (en-tete Date, POST de sante). A lancer dans l'espace reseau de essai.sh.
usage : testnet.py <interface> [retard_dhcp_s retard_http_s]"""
import http.server, socket, struct, sys, threading, time

IFACE = sys.argv[1]
DHCP_DELAY = float(sys.argv[2]) if len(sys.argv) > 2 else 0
HTTP_DELAY = float(sys.argv[3]) if len(sys.argv) > 3 else 0
SERVER, CLIENT, MASK = "169.254.59.240", "169.254.77.2", "255.255.0.0"

def say(msg):
    print(f"{time.strftime('%T')} {msg}", flush=True)

def dhcp():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BINDTODEVICE, IFACE.encode())
    time.sleep(DHCP_DELAY)
    s.bind(("0.0.0.0", 67))
    say("DHCP ouvert")
    while True:
        p = s.recv(4096)
        if len(p) < 240 or p[0] != 1:
            continue
        i, opts = 240, {}
        while i < len(p) and p[i] != 255:
            if p[i] == 0:
                i += 1
                continue
            opts[p[i]] = p[i + 2:i + 2 + p[i + 1]]
            i += 2 + p[i + 1]
        kind = opts.get(53, b"\0")[0]
        if kind not in (1, 3):
            continue
        r = bytearray(240)
        r[:4] = 2, 1, 6, 0
        r[4:8] = p[4:8]
        r[10:12] = p[10:12]
        r[16:20] = socket.inet_aton(CLIENT)
        r[28:44] = p[28:44]
        r[236:240] = p[236:240]
        for code, val in ((53, bytes([2 if kind == 1 else 5])), (54, socket.inet_aton(SERVER)),
                          (51, struct.pack("!I", 3600)), (1, socket.inet_aton(MASK))):
            r += bytes([code, len(val)]) + val
        r.append(255)
        r += bytes(max(0, 300 - len(r)))
        s.sendto(r, ("255.255.255.255", 68))
        say(f"DHCP {kind} -> {CLIENT}")

class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.end_headers()
        say(f"GET {self.path}")

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        self.send_response(200)
        self.end_headers()
        say(f"POST {self.path} {body.decode()}")

    def log_message(self, *a):
        pass

threading.Thread(target=dhcp, daemon=True).start()
time.sleep(HTTP_DELAY)
say("HTTP 8077 ouvert")
http.server.ThreadingHTTPServer((SERVER, 8077), H).serve_forever()

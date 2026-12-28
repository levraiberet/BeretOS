# icone.py <image.png|svg> <sortie.bico> [...] : icones toutes pretes pour le bureau (meme format que icones.bin, une seule entree).
import base64, os, struct, subprocess, sys, zlib
from concurrent.futures import ThreadPoolExecutor
SIZES = (16, 20, 24, 28, 32, 40, 48, 64, 96)
def png(b): # RGBA 8 bits, non entrelace -> BGRA premultiplie
    w, h = struct.unpack(">II", b[16:24]); d = b""; p = 8
    assert b[24:26] == b"\x08\x06" and b[28] == 0
    while p < len(b):
        n, t = struct.unpack(">I4s", b[p:p + 8])
        if t == b"IDAT": d += b[p + 8:p + 8 + n]
        p += 12 + n
    d = zlib.decompress(d); s = w * 4; prev = bytearray(s); out = bytearray()
    for y in range(h):
        f = d[y * (s + 1)]; r = bytearray(d[y * (s + 1) + 1:(y + 1) * (s + 1)])
        for i in range(s):
            a = r[i - 4] if i > 3 else 0; u = prev[i]; c = prev[i - 4] if i > 3 else 0
            q = a + u - c; e = min((abs(q - a), 0, a), (abs(q - u), 1, u), (abs(q - c), 2, c))[2]
            r[i] = (r[i] + (0, a, u, (a + u) // 2, e)[f]) & 255
        out += r; prev = r
    o = bytearray()
    for i in range(0, len(out), 4):
        r, g, b_, a = out[i:i + 4]; o += bytes(((b_ * a + 127) // 255, (g * a + 127) // 255, (r * a + 127) // 255, a))
    return bytes(o)
def une(paire):
    entree, sortie = paire
    src = open(entree, "rb").read()
    body = b""
    for s in SIZES:
        svg = src
        if src[:4] == b"\x89PNG":
            svg = b'<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="%d" height="%d"><image width="%d" height="%d" xlink:href="data:image/png;base64,%s"/></svg>' % (s, s, s, s, base64.b64encode(src))
        body += png(subprocess.run(["rsvg-convert", "-w", str(s), "-h", str(s), "-f", "png"], input=svg, capture_output=True, check=True).stdout)
    with open(sortie + ".new", "wb") as o:
        o.write(b"BICO" + struct.pack("<II%dI" % len(SIZES), 1, len(SIZES), *SIZES) + b"appli".ljust(16, b"\0") + body)
    os.replace(sortie + ".new", sortie)
def essayer(p):  # une icone abimee n'empeche pas les autres
    try: une(p)
    except Exception as e: print(p[0], e, file=sys.stderr)
paires = list(zip(sys.argv[1::2], sys.argv[2::2]))
if len(paires) == 1: une(paires[0])
else:
    with ThreadPoolExecutor(4) as ex: list(ex.map(essayer, paires))

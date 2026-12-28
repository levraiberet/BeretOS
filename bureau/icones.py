# Icones : SVG -> images toutes pretes (BGRA premultiplie) a chaque taille affichee. Lance par build.sh dans la racine Alpine.
import glob, os, struct, subprocess, zlib
SIZES = (16, 20, 24, 28, 32, 40, 48, 64, 96)
def png(b): # RGBA 8 bits, non entrelace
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
        r, g, b, a = out[i:i + 4]; o += bytes(((b * a + 127) // 255, (g * a + 127) // 255, (r * a + 127) // 255, a))
    return bytes(o)
files = {os.path.basename(f)[:-4]: f for f in glob.glob("/src/icones/*.svg")}
head = b"BICO" + struct.pack("<II", len(files), len(SIZES)) + struct.pack("<%dI" % len(SIZES), *SIZES); names = body = b""
for n, f in sorted(files.items()):
    names += n.encode().ljust(16, b"\0")
    for s in SIZES: body += png(subprocess.run(["rsvg-convert", "-w", str(s), "-h", str(s), "-f", "png", f], capture_output=True, check=True).stdout)
open("/src/icones.bin", "wb").write(head + names + body)

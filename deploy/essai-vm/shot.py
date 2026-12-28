import os, socket, struct, sys, time, zlib
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); s.connect("/run/beretos/bureau.sock"); n = sys.argv[1]; p = f"/tmp/{n}.ppm"
s.send(f"shot {p}".encode())
for _ in range(100):
    if os.path.exists(p): break
    time.sleep(0.1)
d = open(p, "rb").read(); os.unlink(p); _, wh, _, px = d.split(b"\n", 3); w, h = map(int, wh.split())
raw = b"".join(b"\0" + px[y*w*3:(y+1)*w*3] for y in range(h)); c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
open(f"/tmp/essai/sortie/{n}.png", "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw, 3)) + c(b"IEND", b""))

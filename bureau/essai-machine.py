#!/usr/bin/env python3
"""Rejoue un scenario sur le bureau du mini PC (lance par SSH) : essai-machine.py scenario dossier
Lignes : commandes du bureau (click, key, shot nom...), "wait s", "sh commande", "attend <texte>|<commande>"."""
import os, re, socket, struct, subprocess, sys, time, zlib
out = sys.argv[2]; os.makedirs(out, exist_ok=True)
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); s.connect("/run/beretos/bureau.sock")
sh = lambda c: subprocess.run(c, shell=True, capture_output=True, text=True).stdout.strip()
pid0, bad = sh("pidof beretos-bureau"), 0
# "type texte" : frappe en AZERTY francais (codes evdev)
AZ = {**dict(zip("azertyuiop", range(16, 26))), **dict(zip("qsdfghjklm", range(30, 40))), **dict(zip("wxcvbn", range(44, 50))), " ": 57, ",": 50, ":": 52, "=": 13, "-": 7, "+": "42+13", "*": 43, "_": 9, "(": 6, ")": 12, "é": 3, "è": 8, "ç": 10, "à": 11}
def taper(t):
    for c in t:
        k = "42+52" if c == "/" else "42+51" if c == "." else f"42+{int(c) + 1 if c != '0' else 11}" if c.isdigit() else f"42+{AZ[c.lower()]}" if c.isupper() else str(AZ[c])
        s.send(f"key {k}".encode()); time.sleep(0.02)
def png(ppm, dst):
    d = open(ppm, "rb").read(); os.unlink(ppm); _, wh, _, px = d.split(b"\n", 3); w, h = map(int, wh.split())
    raw = b"".join(b"\0" + px[y*w*3:(y+1)*w*3] for y in range(h))
    c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    open(dst, "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw, 3)) + c(b"IEND", b""))
for l in open(sys.argv[1]):
    l = l.strip()
    if not l or l[0] == "#": continue
    if l.startswith("wait "): time.sleep(float(l[5:]))
    elif l.startswith("type "): taper(l[5:])
    elif l.startswith("sh "): print("$", l[3:], "->", sh(l[3:]))
    elif l.startswith("attend "):
        want, cmd = l[7:].split("|", 1); got = ""
        for _ in range(40):
            got = sh(cmd)
            if re.fullmatch(want, got): break
            time.sleep(0.25)
        ok = bool(re.fullmatch(want, got)); bad += not ok
        print("OK  " if ok else "RATE", cmd, "->", got)
    elif l.startswith("shot "): s.send(f"shot /tmp/{l[5:]}.ppm".encode()); time.sleep(0.5); png(f"/tmp/{l[5:]}.ppm", f"{out}/{l[5:]}.png")
    else: s.send(l.encode()); time.sleep(0.04)
if sh("pidof beretos-bureau") != pid0: bad += 1; print("RATE le bureau a redemarre")
sys.exit(bad > 0)

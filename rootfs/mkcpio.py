#!/usr/bin/env python3
"""Archive cpio "newc", tout a root:root, avec les noeuds /dev.
usage : mkcpio.py <racine> <sortie.cpio>"""
import os, stat, sys

root, out = sys.argv[1], sys.argv[2]
ino = 0

def entry(f, name, mode, data=b"", nlink=1, rmaj=0, rmin=0):
    global ino
    ino += 1
    n = name.encode() + b"\0"
    fields = (ino, mode, 0, 0, nlink, 0, len(data), 0, 0, rmaj, rmin, len(n), 0)
    f.write(b"070701" + b"".join(b"%08X" % v for v in fields) + n)
    f.write(b"\0" * (-(110 + len(n)) % 4))
    f.write(data + b"\0" * (-len(data) % 4))

paths = []
for d, dirs, files in os.walk(root):
    for x in dirs + files:
        paths.append(os.path.relpath(os.path.join(d, x), root))

with open(out, "wb") as f:
    for p in sorted(paths):
        full = os.path.join(root, p)
        st = os.lstat(full)
        if stat.S_ISLNK(st.st_mode):
            entry(f, p, 0o120777, os.readlink(full).encode())
        elif stat.S_ISDIR(st.st_mode):
            entry(f, p, st.st_mode, nlink=2)
        elif stat.S_ISREG(st.st_mode):
            with open(full, "rb") as src:
                entry(f, p, st.st_mode, src.read())
    if "dev" in paths:
        entry(f, "dev/console", 0o020600, rmaj=5, rmin=1)
        entry(f, "dev/null", 0o020666, rmaj=1, rmin=3)
    entry(f, "TRAILER!!!", 0)

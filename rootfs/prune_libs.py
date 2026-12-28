#!/usr/bin/env python3
"""Retire les bibliotheques qu'aucun binaire conserve n'utilise (NEEDED, recursif)."""
import os, subprocess, sys

root = sys.argv[1]

def needed(path):
    out = subprocess.run(["readelf", "-d", path], capture_output=True, text=True,
                         env={**os.environ, "LC_ALL": "C"}).stdout
    return [l.split("[")[1].rstrip("]") for l in out.splitlines() if "(NEEDED)" in l]

libs, todo = {}, []
for d, _, files in os.walk(root):
    rel = os.path.relpath(d, root)
    for f in files:
        p = os.path.join(d, f)
        if rel in ("lib", "usr/lib") and ".so" in f:
            libs[f] = p
        elif not os.path.islink(p):
            with open(p, "rb") as h:
                if h.read(4) == b"\x7fELF":
                    todo.append(p)

keep = set()
while todo:
    for n in needed(todo.pop()):
        if n in libs and n not in keep:
            keep.add(n)
            p = libs[n]
            if os.path.islink(p):
                real = os.path.basename(os.readlink(p))
                keep.add(real)
                p = libs.get(real, p)
            todo.append(p)

removed = [n for n in libs if n not in keep and not n.startswith(("ld-musl", "libc.musl"))]
for n in removed:
    os.remove(libs[n])
print("bibliotheques retirees :", " ".join(sorted(removed)))

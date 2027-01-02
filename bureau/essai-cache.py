# Une application qui cache sa fenetre puis la remontre (Discord « ferme », qui reste en arriere-plan) : elle doit revenir.
# Lancer : essai.sh essai-3.txt <dossier> essai-cache.py
import os, socket, struct, subprocess, sys, time
env = dict(os.environ, ASAN_OPTIONS="log_path=/essai/asan:detect_leaks=1", UBSAN_OPTIONS="log_path=/essai/asan:print_stacktrace=1", BUREAU_DATA="/polices", BUREAU_SOCK="/essai/s", BUREAU_CONF="/essai/conf", BUREAU_ECRAN="/essai/ecran",
    BUREAU_WL="/essai/wl/wayland-0", WAYLAND_DISPLAY="/essai/wl/wayland-0", PATH="/essai:/usr/bin:/bin", BUREAU_CG="/essai/pas-de-groupe")
def mode(m): open("/essai/atelier", "w").write(f"#!/bin/sh\nexec /essai/essai-wl fixe {m} >>/essai/client.log 2>&1\n"); os.chmod("/essai/atelier", 0o755)
p = subprocess.Popen(["/src/beretos-bureau", "--essai"], env=env, stderr=open("/essai/bureau.log", "w"))
import atexit; atexit.register(p.kill)
time.sleep(0.8)
ctl = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); ctl.connect("/essai/s")
def cmd(s, t=0.04): ctl.send(s.encode()); time.sleep(t)
mode("cache"); cmd("ouvre firefox", 2.5)
l = open("/essai/client.log").read(); print(l.strip())
ok = "revenue 5 fois" in l and p.poll() is None
print("OK  " if ok else "RATE", "fenetre cachee puis remontree")
cmd("key 56+62", 0.5); cmd("quit", 0); print("sortie", p.wait(20)); sys.exit(not ok)

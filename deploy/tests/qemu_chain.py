#!/usr/bin/env python3
"""Chaine complete sur un PC Linux x86-64, sans sudo :  unshare -Urn python3 qemu_chain.py

1. isolation DHCP : un "reseau domestique" (veth) n'obtient aucune reponse, le cable oui ;
2. OVMF demarre en PXE UEFI sur tap0, depuis pxe_server, des images construites par make_efi.sh ;
3. bascule : image qui panique, image muette, fichier corrompu -> retour a beretos-good.efi.

Les images de test (noyau reel + busybox) doivent exister : test_images.sh les construit.
"""
import hashlib
import json
import os
os.environ.setdefault("BERETOS_MAC", "02:be:3e:70:05:01")
import shutil
import socket
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEPLOY = HERE.parent
sys.path[:0] = [str(DEPLOY), str(HERE)]
BASE = Path.home() / "beretos"
RUN = DEPLOY / "run"
IMAGES = DEPLOY / "images"
DATA = RUN / "data"
OVMF = BASE / "tools/usr/share/OVMF"
HTTP = urllib.request.build_opener(urllib.request.ProxyHandler({}))

PROBE = r"""
import socket, sys
sys.path[:0] = [sys.argv[2], sys.argv[3]]
from test_server import dhcp_packet, options
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
s.setsockopt(socket.SOL_SOCKET, socket.SO_BINDTODEVICE, sys.argv[1].encode())
s.bind(("0.0.0.0", 68))
s.settimeout(3)
s.sendto(dhcp_packet("02:be:3e:70:05:01", 1), ("255.255.255.255", 67))
try:
    r = s.recv(2000)
    print("OFFER", socket.inet_ntoa(r[16:20]), options(r)[67].decode())
except socket.timeout:
    print("SILENCE")
"""


def sh(*cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def step(message):
    print(f"[{time.strftime('%H:%M:%S')}] {message}", flush=True)


PC = "169.254.59.240"  # mode sans administrateur, comme sur le vrai PC


def status():
    with HTTP.open("http://127.0.0.1:8077/status", timeout=3) as r:
        return json.loads(r.read())


def start_server(iface, extra=()):
    log = open(RUN / "server.out", "a")
    p = subprocess.Popen([sys.executable, str(DEPLOY / "pxe_server.py"), "--iface", iface, "--listen", PC,
                          "--data", str(DATA), *extra], stdout=log, stderr=log)
    for _ in range(50):
        try:
            status()
            return p
        except OSError:
            time.sleep(0.2)
    raise SystemExit("le serveur ne demarre pas : " + (RUN / "server.out").read_text()[-2000:])


def netns_peer(name, outer):
    """Cree outer <-> name, name etant dans un espace reseau separe ; renvoie le PID porteur."""
    holder = subprocess.Popen(["unshare", "-n", "sleep", "3000"])
    time.sleep(0.5)
    sh("ip", "link", "add", outer, "type", "veth", "peer", "name", name)
    sh("ip", "link", "set", name, "netns", str(holder.pid))
    sh("ip", "link", "set", outer, "up")
    sh("nsenter", "-n", "-t", str(holder.pid), "ip", "link", "set", name, "up")
    # la sonde n'a ni adresse ni route : sans cela le filtre de chemin inverse jette la reponse
    for conf in ("all", name):
        sh("nsenter", "-n", "-t", str(holder.pid), "sh", "-c", f"echo 0 >/proc/sys/net/ipv4/conf/{conf}/rp_filter")
    return holder


def probe(holder, iface):
    return sh("nsenter", "-n", "-t", str(holder.pid), sys.executable, "-c", PROBE,
              iface, str(HERE), str(DEPLOY)).strip()


def isolation_test():
    cable, home = netns_peer("cablepeer", "cable0"), netns_peer("homepeer", "home0")
    sh("ip", "addr", "add", f"{PC}/16", "dev", "cable0")
    sh("ip", "addr", "add", "192.168.1.30/24", "dev", "home0")
    server = start_server("cable0")
    try:
        from_home, from_cable = probe(home, "homepeer"), probe(cable, "cablepeer")
        step(f"isolation : reseau domestique -> {from_home} ; cable -> {from_cable}")
        assert from_home == "SILENCE", from_home
        assert from_cable == "OFFER 169.254.77.2 beretos.efi", from_cable
        received = (RUN / "server.out").read_text().count("DHCP DISCOVER")
        step(f"isolation : demandes DHCP vues par le serveur = {received} (celle du cable seulement)")
        assert received == 1
        bad = subprocess.run([sys.executable, str(DEPLOY / "pxe_server.py"), "--listen", "192.168.1.30",
                              "--iface", "home0", "--data", str(DATA)], capture_output=True, text=True, timeout=20)
        step(f"isolation : --listen 192.168.1.30 -> code {bad.returncode} ({bad.stderr.strip()})")
        assert bad.returncode != 0
        sockets = sh("ss", "-Hlnu") + sh("ss", "-Hlnt")
        step("sockets ouverts :\n" + sockets.strip())
        assert "192.168.1.30" not in sockets
    finally:
        server.kill()
        server.wait()
        cable.kill()
        home.kill()
        cable.wait()
        home.wait()  # les paires veth disparaissent avec leur espace reseau
        time.sleep(1)


class Vm:
    def __init__(self, name):
        self.serial = RUN / f"serial-{name}.log"
        self.monitor = RUN / "monitor.sock"
        self.monitor.unlink(missing_ok=True)
        variables = RUN / "vars.fd"
        shutil.copy(OVMF / "OVMF_VARS_4M.fd", variables)
        self.p = subprocess.Popen(
            ["qemu-system-x86_64", "-machine", "q35", "-cpu", "max", "-smp", "4", "-m", "2048",
             "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF / 'OVMF_CODE_4M.fd'}",
             "-drive", f"if=pflash,format=raw,file={variables}",
             "-netdev", "tap,id=n0,ifname=tap0,script=no,downscript=no",
             "-device", "e1000e,netdev=n0,mac=02:be:3e:70:05:01,bootindex=1",
             "-display", "none", "-serial", f"file:{self.serial}",
             "-monitor", f"unix:{self.monitor},server,nowait"],
            stdout=subprocess.DEVNULL)

    def reset(self):
        with socket.socket(socket.AF_UNIX) as s:
            s.connect(str(self.monitor))
            s.recv(4096)
            s.sendall(b"system_reset\n")
            time.sleep(1)

    def stop(self):
        self.p.kill()
        self.p.wait()

    def text(self):
        return self.serial.read_text("utf-8", "replace") if self.serial.exists() else ""


def wait(predicate, timeout, what):
    end = time.time() + timeout
    while time.time() < end:
        value = predicate()
        if value:
            return value
        time.sleep(1)
    raise AssertionError(f"delai depasse : {what}\n{json.dumps(status(), indent=1)}")


def healthy(version, since):
    def check():
        h = status()["last_health"]
        return h if h and h["received"] >= since and h["version"] == version and h["ok"] else None
    return check


def push(name):
    env = dict(os.environ, BERETOS_DATA_DIR=str(DATA))
    out = subprocess.run([sys.executable, str(DEPLOY / "machine.py"), "push", "--file", str(IMAGES / f"{name}.efi"),
                          "--no-reboot"], capture_output=True, text=True, env=env)
    step(f"machine.py push {name} -> {out.returncode} : {out.stdout.strip() or out.stderr.strip()}")
    return out


def chain_test():
    sh("ip", "tuntap", "add", "tap0", "mode", "tap")
    sh("ip", "addr", "add", f"{PC}/16", "dev", "tap0")
    sh("ip", "link", "set", "tap0", "up")
    server = start_server("tap0")
    vm = None
    try:
        sha = lambda name: (IMAGES / f"{name}.efi.sha256").read_text().split()[0]
        good = lambda: status()["images"].get("beretos-good.efi", {}).get("sha256")

        assert push("v1").returncode == 0
        t = time.time()
        vm = Vm("v1")
        h = wait(healthy("v1", t), 240, "sante v1")
        step(f"v1 demarre en PXE UEFI et confirme en {time.time() - t:.0f} s (uptime noyau {h['boot_ms']} ms)")
        assert good() == sha("v1")
        vm.stop()

        assert push("v2").returncode == 0  # init meurt -> panic -> panic=10 -> redemarrage PXE seul
        t = time.time()
        vm = Vm("v2")
        wait(healthy("v1", t), 400, "retour a v1 apres panique de v2")
        assert "Kernel panic" in vm.text()
        assert sha("v2") in status()["failed"]
        step(f"v2 panique, redemande PXE, v1 resservie seule en {time.time() - t:.0f} s : "
             + status()["failed"][sha("v2")])
        assert good() == sha("v1")
        vm.stop()

        assert push("v3").returncode == 0  # demarre mais ne confirme jamais
        t = time.time()
        vm = Vm("v3")
        wait(lambda: sha("v3") in status()["failed"], 400, "expiration de v3")
        step(f"v3 muette, ecartee apres {time.time() - t:.0f} s : " + status()["failed"][sha("v3")])
        t = time.time()
        vm.reset()  # ce que ferait le chien de garde ou une coupure de courant
        wait(healthy("v1", t), 300, "retour a v1 apres reset")
        step("reset : v1 resservie et confirmee")
        vm.stop()

        # fichier tronque : machine.py le refuse ; depose de force, le serveur le refuse aussi
        assert push("v4-tronquee").returncode != 0
        shutil.copy(IMAGES / "v4-tronquee.efi", DATA / "beretos.efi")
        t = time.time()
        vm = Vm("v4")
        wait(healthy("v1", t), 300, "v1 malgre un beretos.efi corrompu")
        step("beretos.efi tronque : ignore, v1 servie")
        vm.stop()
        vm = None
        step("TOUS LES SCENARIOS REUSSIS")
    finally:
        if vm:
            step("journal serie (fin) :\n" + vm.text()[-3000:])
            vm.stop()
        server.kill()
        server.wait()


def sha_of(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def real_image_test():
    """Le vrai ~/beretos/out/beretos.efi (noyau + rootfs complets) doit demarrer en PXE et se confirmer."""
    efi = BASE / "out/beretos.efi"
    version = efi.with_suffix(".version").read_text().strip()
    sh("ip", "tuntap", "add", "tap0", "mode", "tap")
    sh("ip", "addr", "add", f"{PC}/16", "dev", "tap0")
    sh("ip", "link", "set", "tap0", "up")
    server = start_server("tap0")
    vm = None
    try:
        env = dict(os.environ, BERETOS_DATA_DIR=str(DATA))
        machine = [sys.executable, str(DEPLOY / "machine.py")]
        step(sh(sys.executable, str(DEPLOY / "machine.py"), "status").splitlines()[1])
        subprocess.run(machine + ["push", "--file", str(efi), "--no-reboot"], check=True, env=env)
        t = time.time()
        vm = Vm("real")
        h = wait(healthy(version, t), 700, "sante de l'image reelle")
        step(f"image reelle {version} : PXE puis sante ok en {time.time() - t:.0f} s en emulation "
             f"(boot_ms {h['boot_ms']}, horloge {h.get('clock')})")
        assert status()["images"]["beretos-good.efi"]["sha256"] == status()["images"]["beretos.efi"]["sha256"]
        print(subprocess.run(machine + ["status"], capture_output=True, text=True, env=env).stdout)
        vm.stop()

        # image cassee : le noyau seul, PE valide sans initramfs -> panique, panic=10, redemande PXE
        good = sha_of(efi)
        broken = BASE / "out/bzImage"
        subprocess.run(machine + ["push", "--file", str(broken), "--sha256", sha_of(broken), "--no-reboot"],
                       check=True, env=env)
        t = time.time()
        vm = Vm("real-casse")
        wait(healthy(version, t), 700, "retour a la vraie image apres l'image cassee")
        state = status()
        assert sha_of(broken) in state["failed"], state["failed"]
        assert state["images"]["beretos-good.efi"]["sha256"] == good
        assert state["last_health"]["sha"] == good
        step(f"image cassee {sha_of(broken)[:12]} ecartee ({state['failed'][sha_of(broken)]}) ; "
             f"beretos-good.efi {good[:12]} resservie seule et saine en {time.time() - t:.0f} s")
    finally:
        if vm:
            (RUN / "serial-real.tail").write_text(vm.text()[-6000:])
            vm.stop()
        server.kill()
        server.wait()


if __name__ == "__main__":
    shutil.rmtree(RUN, ignore_errors=True)
    DATA.mkdir(parents=True)
    sh("ip", "link", "set", "lo", "up")
    if sys.argv[1:] == ["real"]:
        real_image_test()
        sys.exit()
    isolation_test()
    shutil.rmtree(DATA)
    DATA.mkdir()
    chain_test()

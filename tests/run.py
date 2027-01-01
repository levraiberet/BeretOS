#!/usr/bin/env python3
"""Lanceur des tests BeretOS.

  QEMU (sur un PC Linux x86-64) :  python3 run.py --target qemu --image beretos|alpine [--suite func|bench|all]
  Vrai mini PC (depuis le PC): python  run.py --target machine [--host 169.254.77.2]
"""
import argparse
import contextlib
import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import bench  # noqa: E402
import func  # noqa: E402,F401  (enregistre les tests)
from lib import cpio, images, registry, servers, suite  # noqa: E402
from lib.guest import Guest  # noqa: E402
from lib.vm import DEFAULT_CPU, NETS, VM  # noqa: E402

CACHE = HERE / "cache"
OUT = Path.home() / "beretos" / "out"

# Pannes volontaires : (commande exécutée dans l'invité, tests qui DOIVENT échouer).
FAULTS = {
    "ssh-password": ("sed -i -e 's/^PasswordAuthentication no/PasswordAuthentication yes/' -e '/^AuthenticationMethods/d' "
                     "-e '/^PasswordAuthentication/!b' /etc/ssh/sshd_config; grep -q '^PasswordAuthentication yes' /etc/ssh/sshd_config "
                     "|| sed -i '1i PasswordAuthentication yes' /etc/ssh/sshd_config; kill -HUP $(cat /run/sshd.pid)",
                     ["ssh_sans_mot_de_passe"]),
    "port": ("setsid nc -ll -p 4444 -e /bin/true </dev/null >/dev/null 2>&1 &", ["ports_ouverts"]),
    "seccomp": ("mkdir -p /etc/containers/containers.conf.d; printf '[containers]\\nseccomp_profile=\"unconfined\"\\n' "
                "> /etc/containers/containers.conf.d/99-panne.conf", ["seccomp"]),
    "docker": ("rm -f $(command -v docker)", ["compat_docker"]),
    "clock": ("date -u -s '2009-01-01 00:00:00' >/dev/null", ["horloge_corrigee", "pull_tls"]),
    "watchdog": ("p=$(pidof watchdog); s=$(awk '/^PPid/ {print $2}' /proc/$p/status); kill -9 $s; kill -TERM $p",
                 ["watchdog_arme"]),
    "memory": ("printf '#!/bin/sh\\nfor a; do shift; case $a in -m|--memory|--memory-swap) skip=1; continue;; esac; "
               "[ \"$skip\" = 1 ] && { skip=; continue; }; set -- \"$@\" \"$a\"; done\\nexec /usr/bin/podman.reel \"$@\"\\n' > /tmp/w; "
               "mv /usr/bin/podman /usr/bin/podman.reel; cp /tmp/w /usr/bin/podman; chmod 755 /usr/bin/podman",
               ["limite_memoire"]),
}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


class Env:
    def __init__(self, args):
        self.args = args
        self.target, self.image, self.net = args.target, args.image, args.net
        self.facts, self.pc, self.registry, self.tls_registry, self.ca = {}, None, None, None, b""
        self.expected_version = None
        self.kernel_modules = 0
        self.rtc = None
        self.slow = 1  # multiplicateur des délais (2 en émulation)
        self.vm = self.guest = None
        self.tunnels, self.servers = [], []
        self.work = CACHE / f"run-{os.getpid()}-{int(time.time())}"
        lock = json.loads((HERE / "images.lock.json").read_text())
        self.digest = lock["library/alpine"]["digest"]
        if not (CACHE / "registry" / "index.json").exists():
            sys.exit("images absentes : lancer d'abord fetch_images.py (sur une machine avec Internet)")
        self.archive = images.oci_archive(CACHE / "registry")

    # -- préparation --------------------------------------------------------
    def prepare_qemu(self):
        self.work.mkdir(parents=True)
        _, self.server_ip, self.guest_ip, _ = NETS[self.net]
        a = self.args
        if self.image == "beretos":
            self.kernel = self.work / "bzImage"
            shutil.copy(a.kernel, self.kernel)
            shutil.copy(a.initrd, self.work / "rootfs.cpio.zst")
            # Clé jetable ajoutée par un second cpio : l'image livrée n'est pas modifiée.
            self.key = self.work / "key"
            subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "jetable", "-f", str(self.key)], check=True)
            pubs = self.key.with_suffix(".pub").read_bytes()
            extra = cpio.archive({"etc/ssh/authorized_keys": (0o600, pubs)})
            self.initrd = self.work / "initrd"
            img = (self.work / "rootfs.cpio.zst").read_bytes()
            # Un cpio non compressé ajouté doit commencer sur un multiple de 4 octets.
            self.initrd.write_bytes(img + bytes(-len(img) % 4) + extra)
            if a.efi:  # le livrable réel : initramfs intégré, on n'ajoute que la clé jetable
                shutil.copy(a.efi, self.kernel)
                self.initrd.write_bytes(extra)
            self.rtc = a.rtc
            mods = Path(a.kernel).with_name("modules.tar.zst")
            if mods.exists():
                listing = subprocess.run(["tar", "--zstd", "-tf", str(mods)], capture_output=True, text=True).stdout
                self.kernel_modules = sum(".ko" in line for line in listing.splitlines())
            vfile = Path(a.initrd).with_name("rootfs.version")
            if a.efi:
                vfile = Path(a.efi).with_name("beretos.version")
                self.facts["sha256"] = {"beretos.efi": sha256(self.kernel)}
            self.expected_version = vfile.read_text().strip() if vfile.exists() else None
            self.facts["sha256"] = {"bzImage": sha256(self.kernel), "rootfs.cpio.zst": sha256(self.work / "rootfs.cpio.zst")}
        else:
            self.key = CACHE / "test_ed25519"
            self.base_disk = CACHE / "alpine-ref.qcow2"
            if not self.base_disk.exists():
                sys.exit("référence absente : lancer alpine_ref.py")

    def make_vm(self, directory, **kw):
        a = self.args
        common = dict(smp=a.smp, mem=a.mem, cpu=a.cpu, net=self.net, **kw)
        if self.image == "beretos":
            return VM(directory, kernel=self.kernel, initrd=self.initrd,
                      cmdline=("console=ttyS0,115200 panic=10 " + a.append).strip(), **common)
        directory = Path(directory)
        directory.mkdir(parents=True, exist_ok=True)
        disk = directory / "disk.qcow2"
        subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-b", str(self.base_disk), "-F", "qcow2", str(disk)], check=True)
        return VM(directory, disk=disk, **common)

    @contextlib.contextmanager
    def spare_vm(self, **kw):
        """Seconde machine jetable : (vm, guest, uptime au premier SSH)."""
        d = self.work / f"spare-{time.monotonic_ns()}"
        vm = self.make_vm(d, **kw)
        g = Guest("127.0.0.1", vm.ssh_port, self.key)
        try:
            vm.start()
            yield vm, g, g.wait(self.args.boot_timeout, vm.alive)
        finally:
            g.close()
            vm.stop()
            shutil.rmtree(d, ignore_errors=True)

    def start(self):
        a = self.args
        if self.target == "qemu":
            self.prepare_qemu()
            if self.image == "beretos":
                try:
                    self.pc = servers.PCServer(8077)
                except OSError as e:
                    print("port 8077 occupé, test de santé impossible :", e)
            reg = registry.serve(CACHE / "registry")
            self.servers.append(reg)
            self.registry = f"{self.server_ip}:{reg.server_address[1]}"
            try:
                tls, self.ca = servers.tls_registry(CACHE / "registry", self.work / "tls", [self.server_ip])
                self.servers.append(tls)
                self.tls_registry = f"{self.server_ip}:{tls.server_address[1]}"
            except (OSError, subprocess.CalledProcessError) as e:
                print("registre TLS indisponible :", e)
            self.vm = self.make_vm(self.work / "vm", rtc=self.rtc)
            self.slow = 2 if self.vm.accel == "tcg" else 1
            self.guest = Guest("127.0.0.1", self.vm.ssh_port, self.key)
            self.web = ("127.0.0.1", self.vm.web_port)
            t0 = time.monotonic()
            self.vm.start()
            up = self.guest.wait(a.boot_timeout, self.vm.alive)
            self.facts["boot_premier_ssh"] = {"mur_s": round(time.monotonic() - t0, 1), "uptime_s": up}
            print(f"VM prête : SSH à {up:.1f}s d'uptime ({time.monotonic() - t0:.1f}s au mur)")
        else:
            self.key = Path(a.key)
            self.guest_ip = a.host
            self.guest = Guest(a.host, a.port, self.key)
            self.web = (a.host, a.web_port)
            self.slow = a.timeout_factor
            self.guest.wait(a.boot_timeout)
            reg = registry.serve(CACHE / "registry")
            self.servers.append(reg)
            tunnel = self.guest.forward(5055, reg.server_address[1])
            if tunnel:
                self.tunnels.append(tunnel)
                self.registry = "127.0.0.1:5055"
            try:
                tls, self.ca = servers.tls_registry(CACHE / "registry", self.work / "tls", ["127.0.0.1"])
                self.servers.append(tls)
                tunnel = self.guest.forward(5056, tls.server_address[1])
                if tunnel:
                    self.tunnels.append(tunnel)
                    self.tls_registry = "127.0.0.1:5056"
            except (OSError, subprocess.CalledProcessError) as e:
                print("registre TLS indisponible :", e)
        r = self.guest.run("uname -r; cat /etc/beretos-version 2>/dev/null || . /etc/os-release && echo $VERSION_ID; cat /proc/cmdline", 30)
        lines = r.out.splitlines()
        self.facts.update(kernel=lines[0], version=lines[1] if len(lines) > 2 else "?", cmdline=lines[-1])
        if self.image == "alpine":
            self.facts["version"] = self.guest.run(". /etc/os-release; echo $VERSION_ID", 20).out.strip()

    def reboot(self, ctx, command):
        """Exécute `command` qui doit redémarrer la VM ; renvoie la durée jusqu'au nouveau SSH."""
        old = ctx.ok("cat /proc/sys/kernel/random/boot_id")
        t0 = time.monotonic()
        ctx.ok(command)
        self.guest.close()
        while ctx.left() > 1:
            r = self.guest.run("cat /proc/sys/kernel/random/boot_id", timeout=10, mux=False)
            if r.rc == 0 and r.out.strip() and r.out.strip() != old:
                return time.monotonic() - t0
            ctx.check(self.vm.alive(), "QEMU s'est arrêté au lieu de redémarrer")
            time.sleep(1)
        raise suite.Fail("la machine n'est pas revenue :\n" + self.vm.tail(30))

    def stop(self):
        if self.guest:
            if self.target == "machine":  # ne rien laisser derrière soi sur la vraie machine
                self.guest.run(f"podman rmi {images.BASE} >/dev/null 2>&1; true", 60)
            self.guest.close()
        for t in self.tunnels:
            t.terminate()
        for s in self.servers:
            s.shutdown()
        if self.pc:
            self.pc.close()
        if self.vm:
            self.vm.stop()
            if self.vm.console.exists():
                shutil.copy(self.vm.console, Path(self.args.out).with_suffix(".console.log"))
        if not self.args.keep:
            shutil.rmtree(self.work, ignore_errors=True)


def summary(data):
    m = data["meta"]
    lines = [f"BeretOS tests — cible={m['target']} image={m['image']} version={m.get('version')} noyau={m.get('kernel')} accel={m.get('accel')}"]
    if m.get("accel") == "tcg":
        lines.append("!!! QEMU SANS KVM : les mesures ne valent que pour comparer deux versions entre elles, pas pour le mini PC !!!")
    if data.get("func"):
        count = {s: sum(r["status"] == s for r in data["func"]) for s in ("pass", "fail", "error", "skip")}
        lines.append(f"Fonctionnel : {count['pass']} réussis, {count['fail']} échecs, {count['error']} erreurs, "
                     f"{count['skip']} ignorés ; {m.get('func_seconds')}s hors démarrage (dont destructifs {m.get('destructive_seconds')}s)")
        for r in data["func"]:
            if r["status"] in ("fail", "error"):
                lines.append(f"  ECHEC {r['name']} : {r['detail'].strip()[:700]}")
            elif r["status"] == "skip":
                lines.append(f"  ignoré {r['name']} : {r['detail']}")
    for name, v in data.get("bench", {}).items():
        lines.append(f"  {name:<36} ERREUR {v['error'][:200]}" if "error" in v else
                     f"  {name:<36} médiane {v['median']:>10} {v['unit']:<5} MAD {v['mad']:<8} [{v['min']} ; {v['max']}] n={len(v['samples'])}")
    for name, ok in data.get("faults", {}).items():
        lines.append(f"  panne {name:<14} {'DETECTEE' if ok else 'NON DETECTEE'}")
    return "\n".join(lines) + "\n"


def isolate(argv):
    """Sur Linux, chaque lancement a sa propre boucle locale : 8077 libre, aucun Internet."""
    if subprocess.run(["unshare", "-Urn", "true"], capture_output=True).returncode == 0:
        os.execvp("unshare", ["unshare", "-Urn", sys.executable, "-u", str(HERE / "run.py"), *argv, "--in-netns"])
    print("unshare indisponible : réseau non isolé")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--target", choices=("qemu", "machine"), default="qemu")
    ap.add_argument("--image", choices=("beretos", "alpine"), default="beretos")
    ap.add_argument("--suite", choices=("func", "bench", "all"), default="func")
    ap.add_argument("--only", help="noms de tests séparés par des virgules")
    ap.add_argument("--no-destructive", action="store_true")
    ap.add_argument("-j", "--jobs", type=int, default=3)
    ap.add_argument("--inject", help="pannes volontaires : " + ",".join(FAULTS))
    ap.add_argument("--host", default=os.environ.get("BERETOS_MACHINE", "169.254.77.2"))
    ap.add_argument("--port", type=int, default=22)
    ap.add_argument("--key", default=str(HERE.parent / "keys" / "beretos_ed25519"))
    ap.add_argument("--web-port", type=int, default=18080, help="port publié testé sur la cible machine")
    ap.add_argument("--timeout-factor", type=float, default=1)
    ap.add_argument("--net", choices=tuple(NETS), default="apipa")
    ap.add_argument("--kernel", default=str(OUT / "bzImage"))
    ap.add_argument("--initrd", default=str(OUT / "rootfs.cpio.zst"))
    ap.add_argument("--efi", help="teste l'image livrée beretos.efi au lieu de bzImage + rootfs")
    ap.add_argument("--append", default="", help="ajouts à la ligne de commande du noyau")
    ap.add_argument("--rtc", default="2009-01-01", help="horloge matérielle de départ (BeretOS)")
    ap.add_argument("--cpu", default=DEFAULT_CPU)
    ap.add_argument("--smp", type=int, default=4)
    ap.add_argument("--mem", type=int, default=4096)
    ap.add_argument("--boots", type=int, default=5)
    ap.add_argument("--quick", action="store_true")
    ap.add_argument("--boot-timeout", type=int, default=600)
    ap.add_argument("--out", default=None)
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--no-netns", action="store_true")
    ap.add_argument("--in-netns", action="store_true", help=argparse.SUPPRESS)
    args = ap.parse_args()

    if args.target == "qemu" and os.name != "nt":
        if args.in_netns:
            subprocess.run(["ip", "link", "set", "lo", "up"], check=True)
        elif not args.no_netns:
            isolate(sys.argv[1:])
    if args.target == "machine":
        args.image = "beretos"
        if args.inject:
            sys.exit("pas de panne volontaire sur le vrai mini PC")
    out = Path(args.out or HERE / "results" / f"{args.target}-{args.image}-{args.suite}-{time.strftime('%Y%m%d-%H%M%S')}.json")
    out.parent.mkdir(parents=True, exist_ok=True)
    args.out = str(out)

    env = Env(args)
    meta = {"target": args.target, "image": args.image, "net": args.net, "date": time.strftime("%F %T"),
            "runner": platform.node()}
    data = {"meta": meta}
    try:
        env.start()
        if args.target == "qemu":
            meta.update(accel=env.vm.accel, cpu=args.cpu, smp=args.smp, mem=args.mem,
                        loadavg_hote_debut=os.getloadavg())
        else:
            meta.update(accel="materiel")
        only = set(args.only.split(",")) if args.only else None
        faults = args.inject.split(",") if args.inject else []
        if faults:
            only = {t for f in faults for t in FAULTS[f][1]} | {"images_load"}
        if args.suite in ("func", "all"):
            if args.no_destructive:
                suite.TESTS[:] = [t for t in suite.TESTS if t["phase"] != "destructive"]
            for f in faults:
                r = env.guest.run(FAULTS[f][0], 60)
                print(f"panne injectée : {f} (rc={r.rc}) {r.err.strip()[:200]}")
            t0 = time.monotonic()
            data["func"] = suite.run_all(env, args.jobs, only)
            total = time.monotonic() - t0
            destructive = sum(r["seconds"] for r in data["func"] if r["phase"] == "destructive")
            meta.update(func_seconds=round(total - destructive), destructive_seconds=round(destructive))
            if faults:
                status = {r["name"]: r["status"] for r in data["func"]}
                data["faults"] = {f: all(status.get(t) == "fail" for t in FAULTS[f][1]) for f in faults}
        if args.suite in ("bench", "all"):
            if not any(r["name"] == "images_load" for r in data.get("func", [])):
                env.guest.send("podman load", env.archive, timeout=600)
            data["bench"] = bench.run(env, args.quick)
            if args.target == "qemu":
                # La VM principale est arrêtée avant : un seul système mesuré à la fois.
                env.guest.close()
                env.vm.stop()
                data["bench"].update(bench.boot_metrics(env, args.boots))
        if args.target == "qemu":
            meta["loadavg_hote_fin"] = os.getloadavg()
    except (RuntimeError, OSError, subprocess.SubprocessError) as e:
        data["fatal"] = str(e)
        print("ERREUR FATALE :", e)
        if env.vm:
            print(env.vm.tail(40))
    finally:
        meta.update(env.facts)
        env.stop()
    out.write_text(json.dumps(data, indent=1, ensure_ascii=False), encoding="utf-8")
    text = summary(data) + (f"FATAL : {data['fatal']}\n" if "fatal" in data else "")
    out.with_suffix(".txt").write_text(text, encoding="utf-8")
    print("\n" + text + f"résultats : {out}")
    if "faults" in data:
        sys.exit(0 if all(data["faults"].values()) else 1)
    sys.exit(1 if "fatal" in data or any(r["status"] in ("fail", "error") for r in data.get("func", [])) else 0)


if __name__ == "__main__":
    main()

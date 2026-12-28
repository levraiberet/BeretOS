#!/usr/bin/env python3
"""Fabrique la référence « Alpine standard + Podman » à partir de l'image cloud officielle."""
import hashlib
import subprocess
import sys
import threading
import urllib.request
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from lib.guest import Guest
from lib.vm import VM

HERE = Path(__file__).resolve().parent
CACHE = HERE / "cache"
VERSION = "3.25.1"
NAME = f"alpine-{VERSION}-x86_64-cloudinit-r0.qcow2"
URL = f"https://dl-cdn.alpinelinux.org/alpine/v3.25/releases/cloud/{NAME}"


def download():
    CACHE.mkdir(exist_ok=True)
    img = CACHE / NAME
    want = urllib.request.urlopen(URL + ".sha512", timeout=60).read().decode().split()[0]
    if not img.exists():
        urllib.request.urlretrieve(URL, img)
    got = hashlib.sha512(img.read_bytes()).hexdigest()
    if got != want:
        img.unlink()
        sys.exit("sha512 de l'image Alpine incorrect")
    print("image officielle vérifiée, sha512", got[:32], "...")
    return img


def test_key():
    key = CACHE / "test_ed25519"
    if not key.exists():
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "beretos-tests-jetable",
                        "-f", str(key)], check=True)
    return key


def main():
    base = download()
    key = test_key()
    disk = CACHE / "alpine-ref.qcow2"
    disk.unlink(missing_ok=True)
    subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-b", str(base), "-F", "qcow2",
                    str(disk), "3G"], check=True)
    seed = CACHE / "seed"
    seed.mkdir(exist_ok=True)
    pub = key.with_suffix(".pub").read_text().strip()
    (seed / "meta-data").write_text("instance-id: beretos-ref\nlocal-hostname: alpine-ref\n")
    (seed / "user-data").write_text(
        "#cloud-config\ndisable_root: false\nusers:\n  - name: root\n"
        f"    ssh_authorized_keys:\n      - {pub}\n"
        # L'image officielle verrouille root : « * » interdit le mot de passe mais autorise la clé.
        "runcmd:\n  - [sh, -c, \"sed -i 's/^root:[^:]*:/root:*:/' /etc/shadow; "
        "echo 'PerSourcePenalties no' >> /etc/ssh/sshd_config; rc-service sshd restart\"]\n")
    (seed / "vendor-data").write_text("")

    class Quiet(SimpleHTTPRequestHandler):
        def log_message(self, *a):
            pass

    srv = ThreadingHTTPServer(("127.0.0.1", 0), partial(Quiet, directory=str(seed)))
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    vm = VM(CACHE / "provision", disk=disk, scratch=False,
            extra=["-smbios", f"type=1,serial=ds=nocloud-net;s=http://10.77.0.1:{srv.server_address[1]}/"])
    vm.start()
    try:
        g = Guest("127.0.0.1", vm.ssh_port, key)
        g.wait(600, vm.alive)
        r = g.run("""
set -ex
cloud-init status --wait || true
apk update
apk add podman netavark aardvark-dns crun nftables iptables
rc-update add cgroups boot || true
rc-service cgroups start || true
printf 'net.ipv4.ip_forward=1\\n' > /etc/sysctl.d/99-ref.conf
ln -sf /usr/bin/podman /usr/local/bin/docker
touch /etc/cloud/cloud-init.disabled
for s in cloud-init-local cloud-init cloud-config cloud-final cloud-init-hotplugd; do rc-update del $s boot 2>/dev/null || true; rc-update del $s default 2>/dev/null || true; done
apk info -v | grep -E '^(podman|crun|netavark|aardvark-dns|linux-virt|openssh)-[0-9]'
uname -r
sync
""", timeout=600)
        print(r)
        if r.rc:
            sys.exit(1)
        g.run("(sleep 1; poweroff) >/dev/null 2>&1 &", timeout=20)
        g.close()
        vm.proc.wait(180)
    finally:
        vm.stop()
        srv.shutdown()
    print("référence prête :", disk)


if __name__ == "__main__":
    main()

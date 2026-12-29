"""Machine virtuelle QEMU jetable (q35, e1000e, iTCO, disques AHCI comme sur le mini PC)."""
import os
import shutil
import socket
import subprocess
import time
from pathlib import Path


OVMF_CODE, OVMF_VARS = "/usr/share/OVMF/OVMF_CODE.fd", "/usr/share/OVMF/OVMF_VARS.fd"


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


# (réseau, adresse du PC serveur, adresse donnée au mini PC). « apipa » = mode sans administrateur.
NETS = {
    "apipa": ("169.254.0.0/16", "169.254.59.240", "169.254.77.2", "169.254.59.3"),
    "lan": ("10.77.0.0/24", "10.77.0.1", "10.77.0.2", "10.77.0.3"),
}

# Identité Intel Kaby Lake pour que les protections CPU du noyau soient évaluées.
DEFAULT_CPU = "max,vendor=GenuineIntel,family=6,model=158,stepping=9"
SCRATCH_DISK_MIB = 1234  # taille distinctive : seul disque que les tests ont le droit d'écrire


class VM:
    def __init__(self, workdir, kernel=None, initrd=None, cmdline="", disk=None,
                 smp=4, mem=4096, cpu=DEFAULT_CPU, scratch=True, extra=(),
                 net="lan", rtc=None, restrict=False):
        self.work = Path(workdir)
        self.work.mkdir(parents=True, exist_ok=True)
        self.kernel, self.initrd, self.cmdline, self.disk = kernel, initrd, cmdline, disk
        self.smp, self.mem, self.cpu, self.scratch, self.extra = smp, mem, cpu, scratch, list(extra)
        self.net, self.rtc, self.restrict = net, rtc, restrict
        self.ssh_port, self.web_port = free_port(), free_port()
        self.console = self.work / "console.log"
        self.proc = None
        self.accel = "kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg"

    def command(self):
        accel = "kvm" if self.accel == "kvm" else "tcg,thread=multi"
        cidr, server, guest, dns = NETS[self.net]
        net = (f"user,id=n0,net={cidr},host={server},dns={dns},dhcpstart={guest},"
               f"hostfwd=tcp:127.0.0.1:{self.ssh_port}-{guest}:22,"
               f"hostfwd=tcp:127.0.0.1:{self.web_port}-{guest}:18080")
        if self.restrict:  # aucun paquet ne sort : ni PC, ni NTP, ni Internet
            net += ",restrict=on"
        cmd = ["qemu-system-x86_64", "-machine", "q35", "-accel", accel,
               "-cpu", "host" if self.accel == "kvm" else self.cpu,
               "-smp", str(self.smp), "-m", str(self.mem), "-display", "none",
               "-monitor", "none", "-serial", f"file:{self.console}",
               "-netdev", net, "-device", "e1000e,netdev=n0",
               "-global", "ICH9-LPC.noreboot=false"]
        if self.rtc:
            cmd += ["-rtc", f"base={self.rtc}"]
        if self.kernel and os.path.exists(OVMF_CODE):
            # UEFI comme le mini PC ; SeaBIOS + q35 de QEMU 6.2 reste bloqué après un redémarrage.
            nvram = self.work / "nvram.fd"
            if not nvram.exists():
                shutil.copy(OVMF_VARS, nvram)
            cmd += ["-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
                    "-drive", f"if=pflash,format=raw,file={nvram}"]
        if self.kernel:
            cmd += ["-kernel", str(self.kernel), "-initrd", str(self.initrd),
                    "-append", self.cmdline]
        if self.disk:
            cmd += ["-drive", f"file={self.disk},if=none,id=root,format=qcow2",
                    "-device", "virtio-blk-pci,drive=root,bootindex=1"]
        if self.scratch:
            img = self.work / "scratch.img"
            with open(img, "wb") as f:
                f.truncate(SCRATCH_DISK_MIB * 1024 * 1024)
            cmd += ["-drive", f"file={img},if=none,id=scratch0,format=raw",
                    "-device", "ide-hd,drive=scratch0,bus=ide.0,serial=BERETOSTEST"]
        return cmd + self.extra

    def start(self):
        self.log = open(self.work / "qemu.log", "wb")
        self.started = time.monotonic()
        self.proc = subprocess.Popen(self.command(), stdout=self.log, stderr=subprocess.STDOUT)
        time.sleep(0.5)
        if not self.alive():
            raise RuntimeError("QEMU n'a pas démarré : " + (self.work / "qemu.log").read_text(errors="replace")[-1000:])
        return self

    def alive(self):
        return self.proc is not None and self.proc.poll() is None

    def stop(self):
        """N'arrête que le processus QEMU lancé par cette instance."""
        if self.alive():
            self.proc.terminate()
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()

    def tail(self, n=60):
        if not self.console.exists():
            return ""
        return "\n".join(self.console.read_text(errors="replace").splitlines()[-n:])

    def cleanup(self):
        self.stop()
        (self.work / "scratch.img").unlink(missing_ok=True)

#!/usr/bin/env python3
"""Répétition du mode « machine » contre une VM jetable (jamais le vrai mini PC) : python3 standin_machine.py"""
import subprocess
import sys

import run
from lib import servers
from lib.guest import Guest

if "--in-netns" not in sys.argv:
    import os
    os.execvp("unshare", ["unshare", "-Urn", sys.executable, "-u", __file__, "--in-netns"])
subprocess.run(["ip", "link", "set", "lo", "up"], check=True)

a = run.argparse.Namespace(target="qemu", image="beretos", net="apipa", kernel=str(run.OUT / "bzImage"),
                           initrd=str(run.OUT / "rootfs.cpio.zst"), efi=None, append="", rtc="2009-01-01",
                           cpu=run.DEFAULT_CPU, smp=4, mem=4096, keep=False, boot_timeout=600, out="x.json")
env = run.Env(a)
env.prepare_qemu()
pc = servers.PCServer(8077)
vm = env.make_vm(env.work / "vm", rtc=a.rtc)
rc = 1
try:
    vm.start()
    g = Guest("127.0.0.1", vm.ssh_port, env.key)
    g.wait(600, vm.alive)
    rc = subprocess.run([sys.executable, "-u", str(run.HERE / "run.py"), "--target", "machine", "--host", "127.0.0.1",
                         "--port", str(vm.ssh_port), "--web-port", str(vm.web_port), "--key", str(env.key),
                         "--timeout-factor", "2", "--out", "results/standin-machine.json"]).returncode
finally:
    pc.close()
    vm.stop()
    env.stop()
sys.exit(rc)

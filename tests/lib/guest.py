"""Accès à la machine testée par SSH (stdlib seule, Linux et Windows)."""
import os
import subprocess
import tempfile
import time


class Result:
    def __init__(self, rc, out, err, timed_out=False, seconds=0.0):
        self.rc, self.out, self.err = rc, out, err
        self.timed_out, self.seconds = timed_out, seconds

    def __str__(self):
        t = " TIMEOUT" if self.timed_out else ""
        return f"rc={self.rc}{t}\n--- stdout\n{self.out[-1500:]}\n--- stderr\n{self.err[-1500:]}"


class Guest:
    def __init__(self, host, port, key, user="root"):
        self.host, self.port, self.key, self.user = host, int(port), str(key), user
        self.control = None
        if os.name != "nt":  # OpenSSH Windows ne sait pas multiplexer
            self.control = os.path.join(tempfile.mkdtemp(prefix="bt-"), "cm")

    def base(self, mux=True):
        null = "NUL" if os.name == "nt" else "/dev/null"
        a = ["ssh", "-F", "none", "-i", self.key, "-p", str(self.port),
             "-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=no",
             "-o", f"UserKnownHostsFile={null}", "-o", "LogLevel=ERROR",
             "-o", "IdentitiesOnly=yes", "-o", "ConnectTimeout=15",
             "-o", "ServerAliveInterval=15", "-o", "ServerAliveCountMax=4"]
        if mux and self.control:
            a += ["-o", "ControlMaster=auto", "-o", f"ControlPath={self.control}",
                  "-o", "ControlPersist=30"]
        return a

    def target(self):
        return f"{self.user}@{self.host}"

    def _exec(self, cmd, data, timeout):
        t0 = time.monotonic()
        try:
            p = subprocess.run(cmd, input=data, capture_output=True, timeout=timeout)
        except subprocess.TimeoutExpired as e:
            return Result(124, (e.stdout or b"").decode("utf-8", "replace"),
                          (e.stderr or b"").decode("utf-8", "replace"), True, time.monotonic() - t0)
        dt = time.monotonic() - t0
        return Result(p.returncode, p.stdout.decode("utf-8", "replace"),
                      p.stderr.decode("utf-8", "replace"), p.returncode in (124, 143) and dt >= timeout - 16, dt)

    def run(self, script, timeout=60, mux=True):
        """Exécute un script sh ; `timeout` borne aussi côté invité."""
        wrapped = f"export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin\n{script}\n"
        cmd = self.base(mux) + [self.target(), f"timeout {max(1, int(timeout))} sh -s"]
        return self._exec(cmd, wrapped.encode(), timeout + 15)

    def send(self, command, data, timeout=300):
        """Envoie des octets sur l'entrée standard d'une commande distante."""
        return self._exec(self.base() + [self.target(), command], data, timeout)

    def forward(self, remote_port, local_port):
        """Tunnel inverse : localhost:remote_port sur l'invité -> localhost:local_port ici."""
        p = subprocess.Popen(self.base(mux=False) + ["-N", "-o", "ExitOnForwardFailure=yes",
                             "-R", f"127.0.0.1:{remote_port}:127.0.0.1:{local_port}", self.target()],
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(3)
        return p if p.poll() is None else None

    def wait(self, timeout, alive=lambda: True):
        end = time.monotonic() + timeout
        last = ""
        while time.monotonic() < end:
            if not alive():
                raise RuntimeError("la VM s'est arrêtée pendant l'attente de SSH")
            r = self.run("cat /proc/uptime", timeout=12, mux=False)
            if r.rc == 0 and r.out.strip():
                return float(r.out.split()[0])
            last = r.err.strip()
            time.sleep(0.5)
        raise RuntimeError(f"SSH injoignable après {timeout}s : {last[-300:]}")

    def close(self):
        if self.control and os.path.exists(self.control):
            subprocess.run(self.base() + ["-O", "exit", self.target()], capture_output=True, timeout=20)
            if os.path.exists(self.control):
                os.unlink(self.control)

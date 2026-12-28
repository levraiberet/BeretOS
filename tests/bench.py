"""Bancs d'essai : toujours en série, un seul à la fois."""
import statistics
import time

from lib.images import BASE


def stat(samples, unit, better):
    med = statistics.median(samples)
    mad = statistics.median(abs(x - med) for x in samples)
    return {"unit": unit, "better": better, "median": round(med, 3), "mad": round(mad, 3),
            "min": round(min(samples), 3), "max": round(max(samples), 3),
            "samples": [round(x, 3) for x in samples]}


def timed(env, setup, command, reps, warmup=1, timeout=1800):
    """Durées en secondes mesurées dans l'invité (/proc/uptime, pas de 10 ms) ; SSH hors mesure."""
    script = f"""set -e
{setup}
i=0
while [ $i -lt {reps + warmup} ]; do
  a=$(cut -d' ' -f1 /proc/uptime)
  {command}
  b=$(cut -d' ' -f1 /proc/uptime)
  [ $i -lt {warmup} ] || echo "T $(awk "BEGIN {{print $b-$a}}")"
  i=$((i+1))
done"""
    r = env.guest.run(script, timeout=timeout)
    if r.rc:
        raise RuntimeError(f"banc en échec : {r}")
    out = [float(line[2:]) for line in r.out.splitlines() if line.startswith("T ")]
    if len(out) != reps:
        raise RuntimeError(f"{len(out)} mesures sur {reps} : {r}")
    return out


def boot_metrics(env, boots):
    """Démarrage à froid d'une VM neuve à chaque fois : temps et RAM au repos."""
    wall, up, ram, sane = [], [], [], []
    for n in range(boots):
        t0 = time.monotonic()
        with env.spare_vm(rtc=env.rtc, restrict=False) as (vm, g, uptime):
            wall.append(time.monotonic() - t0)
            up.append(uptime)
            if env.image == "beretos":
                r = g.run("i=0; while [ ! -s /run/beretos/boot_ms ] && [ $i -lt 240 ]; do sleep 0.5; i=$((i+1)); done; "
                          "cat /run/beretos/boot_ms", timeout=150)
                if r.rc == 0:
                    sane.append(int(r.out) / 1000)
            r = g.run("sleep 30; sync; awk '/^MemTotal/{t=$2} /^MemAvailable/{a=$2} END {print (t-a)/1024}' /proc/meminfo", 90)
            ram.append(float(r.out))
        print(f"  démarrage {n + 1}/{boots} : SSH à {up[-1]:.1f}s d'uptime, RAM utilisée {ram[-1]:.0f} Mio", flush=True)
    m = {"boot_uptime_ssh_s": stat(up, "s", "lower"),
         "boot_mur_qemu_ssh_s": stat(wall, "s", "lower"),
         "ram_repos_mio": stat(ram, "Mio", "lower")}
    if sane:
        m["boot_sain_s"] = stat(sane, "s", "lower")
    return m


def run(env, quick=False):
    k = 0.5 if quick else 1
    reps = lambda n: max(3, int(n * k))
    m = {}

    def bench(name, fn):
        print(f"  banc {name}...", flush=True)
        try:
            fn()
        except Exception as e:  # un banc raté n'annule pas les autres
            m[name] = {"error": str(e)[-800:]}
            print("    ECHEC", str(e)[-300:], flush=True)

    def start():
        for label, net in (("conteneur_demarrage_ms", ""), ("conteneur_demarrage_sans_reseau_ms", "--network=none")):
            s = timed(env, "", f"podman run --rm {net} {BASE} true", reps(20))
            m[label] = stat([x * 1000 for x in s], "ms", "lower")

    def network():
        mb = 128
        setup = (f"podman rm -f -t0 bt-sink >/dev/null 2>&1 || true; podman network rm -f bt-bench >/dev/null 2>&1 || true\n"
                 f"podman network create bt-bench >/dev/null\n"
                 f"podman run -d --name bt-sink --network bt-bench {BASE} nc -lk -p 9000 -e /bin/sh -c 'cat >/dev/null; echo ok' >/dev/null\n"
                 f"podman run -d --name bt-src --network bt-bench {BASE} sleep 3600 >/dev/null; sleep 2")
        try:
            s = timed(env, setup, f"[ \"$(podman exec bt-src sh -c 'dd if=/dev/zero bs=64k count={mb * 16} 2>/dev/null | nc bt-sink 9000')\" = ok ]", reps(8))
            m["reseau_conteneurs_mo_s"] = stat([mb * 1.048576 / x for x in s], "Mo/s", "higher")
        finally:
            env.guest.run("podman rm -f -t0 bt-sink bt-src >/dev/null 2>&1; podman network rm -f bt-bench >/dev/null", 60)

    def in_container(name, setup_cmd, cmd, mb, n, extra=""):
        setup = (f"podman rm -f -t0 bt-b >/dev/null 2>&1 || true\n"
                 f"podman run -d --name bt-b --network=none {extra} {BASE} sleep 3600 >/dev/null\n{setup_cmd}")
        try:
            s = timed(env, setup, f"podman exec bt-b sh -c '{cmd}' >/dev/null 2>&1", reps(n))
            m[name] = stat([mb * 1.048576 / x for x in s], "Mo/s", "higher")
        finally:
            env.guest.run("podman rm -f -t0 bt-b >/dev/null 2>&1", 60)

    def cpu():
        in_container("cpu_sha256_mo_s", "", "dd if=/dev/zero bs=1M count=96 | sha256sum", 96, 8)

    def memory():
        in_container("memoire_copie_mo_s", "", "dd if=/dev/zero of=/dev/null bs=1M count=8192", 8192, 8)

    def disk():
        try:
            in_container("disque_ecriture_mo_s", "", "dd if=/dev/zero of=/v/f bs=1M count=256 conv=fsync", 256, 8, "-v bt-bv:/v")
            in_container("disque_lecture_mo_s", "podman exec bt-b sh -c 'dd if=/dev/zero of=/v/f bs=1M count=256 conv=fsync' >/dev/null 2>&1",
                         "echo 3 >/dev/null; dd if=/v/f of=/dev/null bs=1M", 256, 8, "-v bt-bv:/v")
            r = env.guest.run("d=$(podman volume inspect bt-bv --format '{{.Mountpoint}}'); df -T $d | awk 'NR==2 {print $2}'", 30)
            env.facts["systeme_de_fichiers_du_banc_disque"] = r.out.strip()
        finally:
            env.guest.run("podman volume rm -f bt-bv >/dev/null 2>&1", 60)

    bench("demarrage_conteneur", start)
    bench("reseau", network)
    bench("cpu", cpu)
    bench("memoire", memory)
    bench("disque", disk)
    return m

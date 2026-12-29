"""Tests fonctionnels de BeretOS (la référence Alpine exécute ceux qui ont un sens pour elle)."""
import re
import socket
import subprocess
import time

from lib.images import BASE
from lib.suite import OFFLINE, Fail, Skip, test

B = ("beretos",)
Q = ("qemu",)


# ---------------------------------------------------------------- en premier, en série

@test("boot_complet", "first", 60)
def boot(c):
    bad = c.sh("dmesg | grep -E 'Kernel panic|Oops:|BUG:|Call Trace|segfault' | head -5").out.strip()
    c.check(not bad, "erreurs noyau :\n" + bad)
    if c.env.image == "beretos":
        out = c.ok("""
i=0; while [ ! -s /run/beretos/boot_ms ] && [ $i -lt 100 ]; do sleep 0.5; i=$((i+1)); done
cat /run/beretos/boot_ms; cat /run/beretos/health; cat /run/beretos/storage""", 55)
        return "boot_ms/santé/stockage = " + " / ".join(out.split("\n"))
    return "SSH joignable, dmesg sans erreur"


@test("images_load", "first", 240)
def images_load(c):
    r = c.env.guest.send("podman load", c.env.archive, timeout=c.left())
    c.check(r.rc == 0, str(r))
    c.ok(f"podman image exists {BASE}")
    return "archive OCI envoyée par SSH et chargée"


@test("version", "first", 20, images=B)
def version(c):
    v = c.ok("cat /etc/beretos-version")
    c.check(re.match(r"^\d+\.\d+", v), f"version invalide : {v!r}")
    if c.env.expected_version:
        c.check(v == c.env.expected_version, f"version {v} différente de l'attendue {c.env.expected_version}")
    c.check(c.ok("hostname") == "beretos", "nom d'hôte différent de beretos")
    return v


@test("reseau_dhcp", "first", 20, images=B, targets=Q)
def network(c):
    out = c.ok("ip -4 -o addr show scope global; ip -4 -o addr show scope link; cat /proc/cmdline")
    c.check(c.env.guest_ip + "/" in out, f"l'adresse {c.env.guest_ip} du bail n'est pas posée :\n{out}")
    other = "10.77.0.2/" if c.env.net == "apipa" else "169.254.77.2/"
    c.check(other not in out, f"adresse en dur {other} encore posée :\n{out}")
    return c.env.guest_ip


@test("horloge_corrigee", "first", 60, images=B)
def clock(c):
    out = c.ok("""
i=0; while [ ! -s /run/beretos/clock ] && [ $i -lt 80 ]; do sleep 0.5; i=$((i+1)); done
cat /run/beretos/clock 2>/dev/null || echo inconnu; date -u +%s""", 55).split()
    src, epoch = out[0], int(out[-1])
    drift = epoch - time.time()
    c.check(abs(drift) < 120, f"horloge fausse de {drift:+.0f}s (source={src}, départ RTC={c.env.rtc})")
    c.check(not c.env.pc or src == "pc", f"source d'heure « {src} » alors que le serveur du PC répond sur 8077")
    return f"source={src}, écart {drift:+.0f}s, RTC de départ {c.env.rtc or 'matérielle'}"


@test("sante_post", "first", 100, images=B)
def health(c):
    if c.env.pc is None:
        state = c.ok("cat /run/beretos/health")
        c.check(state == "ok", f"/run/beretos/health = {state!r}")
        return "le serveur réel a répondu (health=ok)"
    while c.left() > 2:
        good = [p for _, p in c.env.pc.posts if p.get("ok") is True]
        if good:
            p = good[0]
            c.check(p.get("version") == c.ok("cat /etc/beretos-version"), f"version annoncée fausse : {p}")
            c.check(isinstance(p.get("boot_ms"), int) and p["boot_ms"] > 0, f"boot_ms invalide : {p}")
            return str(p)
        time.sleep(1)
    raise Fail(f"aucun POST ok=true reçu ; reçus : {c.env.pc.posts[-3:]}")


@test("ports_ouverts", "first", 30)
def ports(c):
    out = c.ok("cat /proc/sys/net/ipv4/ip_local_port_range; for f in tcp tcp6 udp udp6; do "
               "awk -v p=$f 'NR>1 && ((p ~ /tcp/ && $4==\"0A\") || (p ~ /udp/ && $4==\"07\")) {print p, $2}' /proc/net/$f; done")
    lines = out.splitlines()
    ephemeral = int(lines[0].split()[0])
    extra, seen = [], []
    for line in lines[1:]:
        proto, local = line.split()
        addr, port = local.split(":")
        port = int(port, 16)
        loop = addr.endswith("7F") and len(addr) == 8 or addr == "00000000000000000000000001000000"
        if loop:
            continue
        seen.append(f"{proto}/{port}")
        if proto.startswith("tcp"):
            if port != 22:
                extra.append(f"{proto}/{port}")
        elif port < ephemeral and port not in (68, 123, 546):
            extra.append(f"{proto}/{port}")
    c.check(not extra, f"ports inattendus : {extra} (ouverts : {seen})")
    c.check(any(s.startswith("tcp") and s.endswith("/22") for s in seen), f"SSH absent ? {seen}")
    if c.env.target == "machine":
        opened = []
        for p in (21, 23, 80, 111, 443, 445, 2375, 2376, 3389, 5000, 8080, 9090):
            with socket.socket() as s:
                s.settimeout(1)
                if s.connect_ex((c.env.guest.host, p)) == 0:
                    opened.append(p)
        c.check(not opened, f"ports TCP ouverts vus du PC : {opened}")
    return ", ".join(sorted(set(seen)))


@test("ssh_sans_mot_de_passe", "first", 40)
def ssh_password(c):
    g = c.env.guest
    cmd = g.base(mux=False) + ["-v", "-o", "LogLevel=DEBUG", "-o", "PubkeyAuthentication=no",
                               "-o", "PreferredAuthentications=password,keyboard-interactive",
                               g.target(), "true"]
    p = subprocess.run(cmd, capture_output=True, timeout=c.left())
    log = p.stderr.decode(errors="replace")
    methods = re.findall(r"Authentications that can continue: (\S+)", log)
    c.check(methods, "liste des méthodes d'authentification introuvable :\n" + log[-800:])
    c.check(p.returncode != 0 and set(methods[-1].split(",")) == {"publickey"},
            f"le serveur propose : {methods[-1]}")
    return "méthodes proposées : publickey seulement"


@test("cgroup_v2", "first", 20)
def cgroups(c):
    out = c.ok("awk '$2==\"/sys/fs/cgroup\" {print $3}' /proc/mounts; cat /sys/fs/cgroup/cgroup.controllers; "
               "grep -c ' cgroup ' /proc/mounts || true").splitlines()
    c.check(out[0] == "cgroup2", f"/sys/fs/cgroup est {out[0]}")
    missing = {"cpu", "cpuset", "io", "memory", "pids"} - set(out[1].split())
    c.check(not missing, f"contrôleurs absents : {missing}")
    c.check(out[2] == "0", "des montages cgroup v1 existent")
    return out[1]


@test("moteur_podman", "first", 90)
def engine(c):
    out = c.ok("podman info --format '{{.Store.GraphDriverName}}|{{.Host.OCIRuntime.Name}}|"
               "{{.Host.NetworkBackend}}|{{.Host.CgroupsVersion}}|{{.Version.Version}}'; "
               "podman info --format '{{index .Store.GraphStatus \"Native Overlay Diff\"}}|"
               "{{index .Store.GraphStatus \"Backing Filesystem\"}}'; "
               f"podman run --rm --network=none {BASE} awk '$2==\"/\" {{print $3}}' /proc/mounts; "
               "grep -c fuse-overlayfs /proc/mounts || true; command -v fuse-overlayfs || echo absent").splitlines()
    drv, runtime, net, cg, ver = out[0].split("|")
    c.env.facts.update(podman=ver, runtime=runtime, network=net, storage=drv, backing=out[1].split("|")[1])
    c.check(drv == "overlay", f"pilote de stockage : {drv}")
    c.check(out[2] == "overlay", f"racine du conteneur montée en {out[2]}")
    c.check(out[3] == "0" and out[4] == "absent", f"fuse-overlayfs présent : {out[3:]}")
    c.check(runtime == "crun", f"runtime : {runtime}")
    c.check(net == "netavark", f"réseau : {net}")
    c.check(cg == "v2", f"cgroups : {cg}")
    return f"podman {ver}, overlay natif (diff={out[1].split('|')[0]}), crun, netavark"


@test("protections_cpu", "first", 20)
def cpu_protections(c):
    out = c.ok("cat /proc/cmdline; grep . /sys/devices/system/cpu/vulnerabilities/*")
    cmdline, *lines = out.splitlines()
    off = re.findall(r"\b(mitigations=off|nopti|pti=off|nospectre\S*|spectre\S*=off|mds=off|l1tf=off)\b", cmdline)
    c.check(not off, f"protections désactivées sur la ligne de commande : {off}")
    c.check(lines, "aucune information de vulnérabilité")
    vuln = [ln.split("/")[-1] for ln in lines if ln.split(":", 1)[1].startswith("Vulnerable")]
    flags = c.ok("grep -m1 '^flags' /proc/cpuinfo").split()
    # Sous QEMU, certaines parades exigent des bits CPU (microcode) que l'émulation n'offre pas.
    needs = {"spec_store_bypass": "ssbd", "retbleed": "ibrs"}
    real = [v for v in vuln if not (c.env.target == "qemu" and
            ("no microcode" in v or needs.get(v.split(":")[0], "") and needs[v.split(":")[0]] not in flags))]
    c.env.facts["vulnerabilities"] = [ln.split("/")[-1] for ln in lines]
    c.check(not real, "non protégé : " + " ; ".join(real))
    return f"{len(lines)} entrées" + (f" ; non jugeable sous QEMU (bit CPU ou microcode absent) : {vuln}" if vuln else "")


@test("watchdog_arme", "first", 20, images=B)
def watchdog(c):
    out = c.sh("for f in /proc/[0-9]*/fd/*; do case $(readlink $f 2>/dev/null) in /dev/watchdog*) "
               "p=${f%/fd/*}; tr '\\0' ' ' <$p/cmdline; echo;; esac; done; dmesg | grep -i 'iTCO_wdt' | tail -3").out
    c.check(re.search(r"^.*watchdog.*/dev/watchdog", out, re.M), "aucun processus ne tient /dev/watchdog :\n" + out)
    c.check("iTCO_wdt" in out, "le pilote matériel iTCO n'apparaît pas dans dmesg")
    panic = c.ok("cat /proc/sys/kernel/panic")
    c.check(panic == "10", f"kernel.panic = {panic}")
    return "iTCO armé, panic=10"


@test("noyau_reglages", "first", 40, images=B)
def tuning(c):
    out = c.ok("i=0; while ! grep -q zram /proc/swaps && [ $i -lt 40 ]; do sleep 0.5; i=$((i+1)); done; "
               "grep -c '^/dev/zram' /proc/swaps || true; cat /proc/sys/net/ipv4/tcp_congestion_control; "
               "for n in /sys/class/net/*; do [ -e $n/device/driver ] && basename $(readlink -f $n/device/driver); done; "
               "m=/lib/modules/$(uname -r); if grep -q '=m$' /proc/config.gz 2>/dev/null; then :; fi; "
               "[ -d $m ] && find $m -name '*.ko*' | wc -l || echo 0").split()
    zram, cc, driver, modules = out[0], out[1], out[2], int(out[-1])
    c.check(zram == "1", "pas de swap zram actif")
    c.check(cc == "bbr", f"contrôle de congestion : {cc}")
    c.check(driver == "e1000e", f"pilote réseau : {driver}")
    if c.env.kernel_modules:
        c.check(modules > 0, f"le noyau livre {c.env.kernel_modules} modules, l'image n'en contient aucun")
    return f"zram, bbr, e1000e, {modules} modules dans l'image"


# ---------------------------------------------------------------- en parallèle

@test("run_base", timeout=90)
def run_basic(c):
    out = c.ok(f"podman run --rm {BASE} sh -c 'echo bonjour; grep PRETTY /etc/os-release'; "
               f"set +e; podman run --rm --network=none {BASE} sh -c 'exit 7'; echo code=$?")
    c.check("bonjour" in out and "Alpine" in out and "code=7" in out, out)
    return "sortie et code de retour corrects"


@test("build", timeout=120)
def build(c):
    c.ok(f"""
d=$(mktemp -d); trap 'rm -rf $d; podman rmi -f localhost/bt/built >/dev/null 2>&1' EXIT
printf 'FROM {BASE}\\nCOPY f /f\\nRUN cat /f > /g\\nENV A=1\\nCMD ["cat","/g"]\\n' > $d/Containerfile
echo contenu-$$ > $d/f
podman build -q -t localhost/bt/built $d >/dev/null
[ "$(podman run --rm localhost/bt/built)" = contenu-$$ ]""")
    return "COPY + RUN + CMD"


@test("pull_registre_local", timeout=90)
def pull(c):
    if not c.env.registry:
        raise Skip("aucun registre joignable (tunnel SSH refusé)")
    ref = f"{c.env.registry}/library/alpine:3.22"
    out = c.ok(f"trap 'podman untag {ref} {ref} >/dev/null 2>&1' EXIT\n"
               f"podman pull -q --tls-verify=false {ref} >/dev/null\n"
               f"podman image inspect {ref} --format '{{{{.Digest}}}}'")
    c.check(out == c.env.digest, f"digest {out} attendu {c.env.digest}")
    return out[:19]


@test("pull_tls", timeout=90)
def pull_tls(c):
    if not c.env.tls_registry:
        raise Skip("registre TLS indisponible (openssl absent ou tunnel refusé)")
    reg = c.env.tls_registry
    c.env.guest.send(f"mkdir -p /etc/containers/certs.d/{reg} && cat > /etc/containers/certs.d/{reg}/ca.crt",
                     c.env.ca, timeout=30)
    out = c.sh(f"podman pull -q {reg}/library/alpine:3.22; rc=$?; "
               f"podman untag {reg}/library/alpine:3.22 {reg}/library/alpine:3.22 >/dev/null 2>&1; "
               f"rm -rf /etc/containers/certs.d/{reg}; date -u; exit $rc")
    c.check(out.rc == 0, "pull HTTPS refusé (horloge ?) :\n" + str(out))
    return "HTTPS vérifié avec une AC émise aujourd'hui"


@test("pull_docker_hub", timeout=60)
def pull_internet(c):
    if c.sh("timeout 6 nc -w 5 registry-1.docker.io 443 </dev/null >/dev/null 2>&1").rc:
        raise Skip(OFFLINE)
    c.ok("podman pull -q docker.io/library/busybox:latest >/dev/null; podman rmi docker.io/library/busybox:latest >/dev/null")
    return "docker.io joignable"


@test("reseau_dns", timeout=120)
def net_dns(c):
    out = c.ok(f"""
trap 'podman rm -f -t0 bt-srv >/dev/null 2>&1; podman network rm -f bt-net >/dev/null 2>&1' EXIT
podman network create bt-net >/dev/null
podman run -d --name bt-srv --network bt-net {BASE} nc -lk -p 8000 -e /bin/echo salut >/dev/null
podman run --rm --network bt-net {BASE} sh -c 'for i in 1 2 3 4 5 6 7 8; do r=$(nc -w 3 bt-srv 8000 </dev/null) && [ -n "$r" ] && break; sleep 1; done; echo "recu=$r"; nslookup bt-srv >/dev/null && echo dns-ok'""")
    c.check("recu=salut" in out and "dns-ok" in out, out)
    return "résolution par nom et TCP entre conteneurs"


@test("port_publie", timeout=120)
def published(c):
    name = "bt-web"
    c.ok(f"podman rm -f -t0 {name} >/dev/null 2>&1 || true; "
         f"podman run -d --name {name} -p 18080:8000 {BASE} nc -lk -p 8000 -e /bin/echo publie >/dev/null")
    try:
        local = c.ok("for i in 1 2 3 4 5 6 7 8; do r=$(nc -w 3 127.0.0.1 18080 </dev/null) && [ -n \"$r\" ] && break; "
                     "sleep 1; done; echo $r")
        c.check(local == "publie", f"depuis l'hôte (127.0.0.1) : {local!r}")
        host, port = c.env.web
        got = b""
        for _ in range(8):
            try:
                with socket.create_connection((host, port), timeout=5) as s:
                    got = s.recv(100)
                if got:
                    break
            except OSError:
                pass
            time.sleep(1)
        c.check(got.strip() == b"publie", f"depuis le PC ({host}:{port}) : {got!r}")
    finally:
        c.env.guest.run(f"podman rm -f -t0 {name} >/dev/null 2>&1", timeout=30)
    return "joignable depuis l'hôte et depuis le réseau"


@test("volumes", timeout=120)
def volumes(c):
    c.ok(f"""
d=$(mktemp -d); trap 'rm -rf $d; podman volume rm -f bt-vol >/dev/null 2>&1' EXIT
podman volume create bt-vol >/dev/null
podman run --rm --network=none -v bt-vol:/v -v $d:/b {BASE} sh -c 'echo persiste >/v/x; echo lie >/b/y'
[ "$(podman run --rm --network=none -v bt-vol:/v {BASE} cat /v/x)" = persiste ]
[ "$(cat $d/y)" = lie ]
! podman run --rm --network=none -v $d:/b:ro {BASE} touch /b/z 2>/dev/null""")
    return "volume nommé, montage lié, lecture seule"


@test("limite_memoire", timeout=90)
def limit_memory(c):
    out = c.ok(f"""
trap 'podman rm -f bt-mem >/dev/null 2>&1' EXIT
[ "$(podman run --rm --network=none -m 64m {BASE} cat /sys/fs/cgroup/memory.max)" = 67108864 ]
set +e
podman run --name bt-mem --network=none -m 48m --memory-swap 48m {BASE} tail /dev/zero >/dev/null 2>&1
echo code=$?; podman inspect bt-mem --format 'oom={{{{.State.OOMKilled}}}}'""")
    c.check("code=137" in out and "oom=true" in out, "le dépassement n'a pas été tué par le cgroup : " + out)
    return "memory.max exact, dépassement tué (OOM)"


@test("limite_cpu", timeout=90)
def limit_cpu(c):
    out = c.ok(f"""podman run --rm --network=none --cpus 0.5 {BASE} sh -c 'cat /sys/fs/cgroup/cpu.max
u0=$(awk "/^usage_usec/ {{print \\$2}}" /sys/fs/cgroup/cpu.stat); t0=$(cut -d" " -f1 /proc/uptime)
timeout 5 sh -c "while :; do :; done"
u1=$(awk "/^usage_usec/ {{print \\$2}}" /sys/fs/cgroup/cpu.stat); t1=$(cut -d" " -f1 /proc/uptime)
awk "/^nr_throttled/ {{print \\$2}}" /sys/fs/cgroup/cpu.stat
awk "BEGIN {{print ($u1-$u0)/1000000/($t1-$t0)}}"'""").splitlines()
    c.check(out[0] == "50000 100000", f"cpu.max = {out[0]}")
    throttled, ratio = int(out[1]), float(out[2])
    c.check(throttled > 0 and ratio < 0.7, f"bride non appliquée : {ratio:.2f} CPU, nr_throttled={throttled}")
    return f"{ratio:.2f} CPU utilisé pour --cpus 0.5, {throttled} périodes bridées"


@test("limite_pids", timeout=90)
def limit_pids(c):
    out = c.ok(f"""podman run --rm --network=none --pids-limit 16 {BASE} sh -c 'cat /sys/fs/cgroup/pids.max
(i=0; while [ $i -lt 30 ]; do sleep 4 & i=$((i+1)); done) 2>/dev/null
grep . /sys/fs/cgroup/pids.events /sys/fs/cgroup/pids.current 2>/dev/null' || true""")
    lines = out.splitlines()
    c.check(lines and lines[0] == "16", out)
    hit = re.search(r"pids.events:max (\d+)", out)
    c.check(hit and int(hit.group(1)) > 0, "la limite n'a jamais bloqué de création de processus : " + out)
    return f"pids.max=16, {hit.group(1)} créations refusées"


@test("seccomp", timeout=60)
def seccomp(c):
    out = c.ok(f"podman run --rm --network=none {BASE} grep '^Seccomp:' /proc/self/status; "
               f"podman run --rm --network=none --security-opt seccomp=unconfined {BASE} grep '^Seccomp:' /proc/self/status").split()
    c.check(out[1] == "2", f"Seccomp={out[1]} par défaut (2 attendu = filtre actif)")
    c.check(out[3] == "0", f"témoin unconfined : {out[3]}")
    return "filtre actif par défaut"


@test("sans_root", timeout=90)
def rootless(c):
    r = c.sh("u=$(awk -F: '$3>=1000 && $3<65000 && $7 !~ /nologin|false/ {print $1; exit}' /etc/passwd); "
             "[ -n \"$u\" ] && grep -q \"^$u:\" /etc/subuid 2>/dev/null && command -v newuidmap >/dev/null && echo $u")
    user = r.out.strip()
    if not user:
        raise Skip("non pris en charge : pas d'utilisateur avec subuid + newuidmap")
    c.ok(f"su - {user} -c 'podman run --rm docker.io/library/alpine true'")
    return user


@test("compat_docker", timeout=240)
def docker_compat(c):
    c.ok(f"""
d=$(mktemp -d); trap 'docker rm -f -t0 bt-d >/dev/null 2>&1; docker volume rm bt-dv >/dev/null 2>&1; docker network rm bt-dn >/dev/null 2>&1; docker rmi -f localhost/bt/d:1 >/dev/null 2>&1; rm -rf $d' EXIT
command -v docker >/dev/null || {{ echo 'docker introuvable en shell non interactif' >&2; exit 1; }}
docker version >/dev/null
docker info >/dev/null
docker images >/dev/null
docker network create bt-dn >/dev/null
docker volume create bt-dv >/dev/null
docker run -d --name bt-d --network bt-dn -v bt-dv:/data -e X=1 {BASE} sleep 120 >/dev/null
docker ps --format '{{{{.Names}}}}' | grep -q '^bt-d$'
[ "$(docker exec bt-d printenv X)" = 1 ]
docker logs bt-d >/dev/null
[ "$(docker inspect -f '{{{{.State.Running}}}}' bt-d)" = true ]
echo z > $d/z; docker cp $d/z bt-d:/data/z; docker cp bt-d:/data/z $d/z2; cmp $d/z $d/z2
docker stats --no-stream bt-d >/dev/null
docker tag {BASE} localhost/bt/d:1
docker save localhost/bt/d:1 -o $d/i.tar
docker load -i $d/i.tar >/dev/null
docker stop -t 1 bt-d >/dev/null
docker start bt-d >/dev/null
docker system df >/dev/null""")
    return "version info images run ps exec logs inspect cp stats tag save load stop start network volume df"


@test("compose", timeout=150)
def compose(c):
    if c.sh("docker compose version >/dev/null 2>&1 || command -v docker-compose >/dev/null || command -v podman-compose >/dev/null").rc:
        raise Skip("compose absent de cette image")
    c.ok(f"""
d=$(mktemp -d); cd $d
printf 'services:\\n  a:\\n    image: {BASE}\\n    command: nc -lk -p 8000 -e /bin/echo compose\\n  b:\\n    image: {BASE}\\n    command: sleep 120\\n' > compose.yaml
if command -v docker-compose >/dev/null; then C=docker-compose; else C=podman-compose; fi
trap "cd $d; $C -p btc down -t 0 >/dev/null 2>&1; rm -rf $d" EXIT
$C -p btc up -d >/dev/null 2>&1
n=$(podman ps --filter label=io.podman.compose.project=btc --format '{{{{.Names}}}}' | grep -E '[_-]b[_-]')
for i in 1 2 3 4 5 6 7 8; do r=$(podman exec $n nc -w 3 a 8000 </dev/null) && [ -n "$r" ] && break; sleep 1; done
[ "$r" = compose ]""")
    return "up, DNS entre services, down"


# ---------------------------------------------------------------- à la fin, en série

@test("redemarrage_conteneur", "last", 90)
def restart(c):
    out = c.ok(f"""
trap 'podman rm -f -t0 bt-r >/dev/null 2>&1' EXIT
podman run -d --name bt-r --network=none --restart=always {BASE} sh -c 'sleep 1; exit 1' >/dev/null
i=0; while [ $i -lt 40 ]; do n=$(podman inspect bt-r --format '{{{{.RestartCount}}}}'); [ $n -ge 2 ] && break; sleep 1; i=$((i+1)); done
echo $n""")
    c.check(int(out) >= 2, f"RestartCount={out} : la politique --restart=always n'agit pas sans démon")
    return f"RestartCount={out}"


# ---------------------------------------------------------------- destructifs : QEMU seulement

def qemu_disk(c):
    """Double garde : cible QEMU ET disque jetable reconnu à sa taille sur une machine QEMU."""
    if c.env.target != "qemu":
        raise Skip("jamais sur le mini PC")
    dev = c.ok("grep -q QEMU /sys/class/dmi/id/sys_vendor || exit 3\n"
               "for d in /sys/block/sd*; do [ $(cat $d/size) = 2527232 ] && echo /dev/${d##*/}; done; true")
    c.check(dev.startswith("/dev/sd") and "\n" not in dev, f"disque jetable introuvable : {dev!r}")
    return dev


@test("disque_refuse_sans_yes", "destructive", 60, images=B, targets=Q)
def disk_refuses(c):
    dev = qemu_disk(c)
    out = c.ok(f"""
a=$(head -c 4194304 {dev} | md5sum)
for args in "init {dev}" "init {dev} --bulk" "init {dev} -y" "init {dev}1 --yes" "label {dev} data"; do
  if beretos-disk $args >/dev/null 2>&1; then echo "ACCEPTE: $args"; fi
done
[ "$a" = "$(head -c 4194304 {dev} | md5sum)" ] || echo MODIFIE
blkid {dev}* || true""")
    c.check("ACCEPTE" not in out and "MODIFIE" not in out and "BERETOS" not in out, out)
    return f"refus sur {dev}, contenu inchangé"


@test("disque_init_puis_reboot", "destructive", 600, images=B, targets=Q)
def disk_reboot(c):
    dev = qemu_disk(c)
    c.ok(f"beretos-disk init {dev} --yes >/dev/null; blkid {dev}1 | grep -q BERETOS_DATA")
    c.env.reboot(c, "sync; (sleep 1; reboot) >/dev/null 2>&1 &")
    out = c.ok("i=0; while [ ! -e /run/beretos/storage.ready ] && [ $i -lt 60 ]; do sleep 1; i=$((i+1)); done; "
               "cat /run/beretos/storage; grep ' /var/lib/containers ' /proc/mounts")
    c.check(out.startswith("disque"), "BERETOS_DATA non montée après redémarrage : " + out)
    r = c.env.guest.send("podman load", c.env.archive, timeout=c.left())
    c.check(r.rc == 0, str(r))
    c.ok(f"podman run -d --name bt-keep --network=none --restart=always {BASE} sleep 100000 >/dev/null; sync")
    return "disque initialisé avec --yes, monté au redémarrage"


@test("panic_redemarrage", "destructive", 600, images=B, targets=Q)
def panic(c):
    t = c.env.reboot(c, "(sleep 1; echo c > /proc/sysrq-trigger) >/dev/null 2>&1 &")
    had = c.sh("podman container exists bt-keep").rc == 0
    note = ""
    if had:
        out = c.ok("i=0; while [ $i -lt 90 ]; do s=$(podman inspect bt-keep --format '{{.State.Status}}'); "
                   "[ $s = running ] && break; sleep 1; i=$((i+1)); done; echo $s", 120)
        c.check(out == "running", f"conteneur --restart=always non relancé après panne : {out}")
        note = ", conteneur --restart=always relancé"
    return f"panic noyau -> redémarrage seul en {t:.0f}s{note}"


@test("watchdog_declenche", "destructive", 600, images=B, targets=Q)
def watchdog_fires(c):
    t = c.env.reboot(c, "p=$(pidof watchdog); [ -n \"$p\" ] || exit 1; (sleep 1; kill -STOP $p) >/dev/null 2>&1 &")
    return f"processus watchdog gelé -> réinitialisation matérielle, retour en {t:.0f}s"


@test("sans_source_heure", "destructive", 700, images=B, targets=Q)
def no_time_source(c):
    """Seconde VM, horloge 2009, aucun paquet ne sort : ni PC ni NTP. Elle doit démarrer quand même."""
    with c.env.spare_vm(restrict=True, rtc="2009-01-01") as (vm, g, up):
        def sh(script, t=180):
            r = g.run(script, timeout=min(t, c.left()))
            c.check(r.rc == 0, str(r))
            return r.out.strip()

        out = sh("i=0; while [ ! -s /run/beretos/clock ] && [ $i -lt 180 ]; do sleep 0.5; i=$((i+1)); done; "
                 "cat /run/beretos/clock; date -u +%Y")
        c.check(out.split() == ["none", "2009"], f"source/année attendues none/2009 : {out!r}")
        r = g.send("podman load", c.env.archive, timeout=min(240, c.left()))
        c.check(r.rc == 0, str(r))
        c.check(sh(f"podman run --rm --network=none {BASE} echo vivant") == "vivant", "podman inutilisable sans heure")
        health = sh("sleep 3; cat /run/beretos/health 2>/dev/null; echo; dmesg | grep -c 'heure non reglee' || true")
        c.check(health.split()[-1] != "0", "aucun avertissement d'horloge dans le journal noyau")
        return f"démarré sans heure (SSH à {up:.0f}s d'uptime), conteneur OK, clock=none, santé={health.splitlines()[0]!r}"

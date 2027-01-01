#!/usr/bin/env python3
"""Pilotage du mini PC depuis le PC : push, status, logs, reboot, rollback, wait-healthy, fix-key.

Variables d'environnement :
  BERETOS_BUILD       destination SSH de la machine de build (alias ~/.ssh/config ou user@hote)
  BERETOS_SERVER      adresse de controle du serveur d'amorcage (defaut 127.0.0.1)

Les adresses du cable (PC et mini PC) sont celles que le serveur a notees dans data/state.json.
Sous Windows, lancer avec C:\\Python314\\python.exe.
  BERETOS_DATA_DIR    dossier des images et de l'etat (defaut deploy/data)
"""
import argparse
import getpass
import hashlib
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

import pxe_server as srv

KEY = Path(__file__).resolve().parent.parent / "keys" / "beretos_ed25519"
LOCAL = Path(__file__).with_name("serveur.local")  # nom du serveur de construction, jamais publie
BUILD = os.environ.get("BERETOS_BUILD") or (LOCAL.read_text().strip() if LOCAL.exists() else "serveur-de-construction")
SERVER = os.environ.get("BERETOS_SERVER", "127.0.0.1")
HEALTH_PORT = int(os.environ.get("BERETOS_HEALTH_PORT", "8077"))
DATA = srv.DEFAULT_DATA
HTTP = urllib.request.build_opener(urllib.request.ProxyHandler({}))


MAC = srv.MACHINE_MAC


def api(path, body=None):
    """Appel au serveur en marche ; None s'il n'est pas joignable."""
    data = json.dumps(body).encode() if body is not None else None
    request = urllib.request.Request(f"http://{SERVER}:{HEALTH_PORT}/{path}", data,
                                     {"Content-Type": "application/json"})
    try:
        with HTTP.open(request, timeout=3) as r:
            return json.loads(r.read())
    except (urllib.error.URLError, OSError):
        return None


def status():
    live = api("status")
    if live:
        return live, True
    return srv.Store(DATA).status(), False


BIOS_HINT = ("mini PC eteint, cable debranche, ou reglages BIOS perdus (pile CMOS) : "
             "verifier boot reseau UEFI en premier et Secure Boot desactive")


def diagnose(state, since=0):
    """Ou en est le dernier demarrage, en ne comptant que les evenements posterieurs a since."""
    def at(key):
        value = state.get(key) or 0
        return value if value >= since else 0

    pxe, request, delivered = at("pxe_seen"), at("boot_request"), at("delivered_at")
    health = state.get("last_health") or {}
    if not (pxe or request or delivered):
        return f"AUCUNE DEMANDE PXE RECUE ({BIOS_HINT})"
    if not delivered or delivered < max(pxe, request):
        return "DEMANDE PXE RECUE, IMAGE NON TRANSMISE (transfert en cours ou interrompu)"
    if health.get("received", 0) < delivered:
        return f"IMAGE SERVIE MAIS SANTE ABSENTE (transmise il y a {state['now'] - delivered:.0f} s)"
    if health.get("ok") is True:
        return "demarrage confirme sain"
    return "IMAGE SERVIE, LE mini PC SIGNALE ok=false"


def addresses():
    """(adresse du PC sur le cable, adresse du mini PC)."""
    state, _ = status()
    if not state.get("machine_ip"):
        sys.exit("adresse du mini PC inconnue : lancer d'abord python deploy/pxe_server.py")
    return state["server_ip"], state["machine_ip"]


def machine_reachable():
    try:
        pc, machine = addresses()
        # l'adresse source choisit la carte : plusieurs interfaces ont une route 169.254/16
        socket.create_connection((machine, 22), timeout=1.5, source_address=(pc, 0)).close()
        return True
    except (OSError, SystemExit):
        return False


def wake(timeout=40):
    """Reveille le mini PC par le cable (paquet magique) et attend SSH ; vrai s'il repond."""
    if machine_reachable():
        return True
    pc, _ = addresses()
    magic = b"\xff" * 6 + bytes.fromhex(MAC.replace(":", "")) * 16
    end = time.time() + timeout
    while time.time() < end:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
            s.bind((pc, 0))
            for to in ("255.255.255.255", "169.254.255.255"):
                try:
                    s.sendto(magic, (to, 9))
                except OSError:
                    pass
        if machine_reachable():
            return True
        time.sleep(0.5)
    return False


def cmd_run(args):
    """Reveille le mini PC si besoin, puis lance la commande."""
    if not wake():
        sys.exit("le mini PC ne repond pas : appuyer sur son bouton, ou verifier le cable")
    return ssh_machine(args.commande, args.timeout)


def ssh_machine(command, timeout=60, data=None):
    if subprocess.run(["ssh-keygen", "-y", "-P", "", "-f", str(KEY)], capture_output=True).returncode:
        sys.exit(f"SSH refuse la cle {KEY} (droits trop ouverts ?). Lancer : python deploy/machine.py fix-key")
    # Le mini PC tourne en RAM : sa cle d'hote change a chaque demarrage, et le lien est un cable direct.
    pc, machine = addresses()
    return subprocess.run(["ssh", "-b", pc, "-i", str(KEY), "-o", "IdentitiesOnly=yes", "-o", "BatchMode=yes",
                           "-o", "ConnectTimeout=5", "-o", "StrictHostKeyChecking=no",
                           "-o", "UserKnownHostsFile=/dev/null", "-o", "LogLevel=ERROR",
                           f"root@{machine}", command], timeout=timeout, input=data).returncode


def cmd_fix_key(_):
    if os.name == "nt":
        user = f"{os.environ.get('USERDOMAIN', '.')}\\{getpass.getuser()}"
        return subprocess.run(["icacls", str(KEY), "/inheritance:r", "/grant:r", f"{user}:F"]).returncode
    os.chmod(KEY, 0o600)
    return 0


# Prochain demarrage seulement : entree reseau IPv4 du BIOS (noeud MAC puis IPv4 dans son chemin).
# Le SSD garde ainsi la derniere version saine, une image neuve passe toujours d'abord par le reseau.
NET_ONCE = r"""d=/sys/firmware/efi/efivars; g=8be4df61-93ca-11d2-aa0d-00e098032b8c
mountpoint -q $d || mount -t efivarfs efivarfs $d
for f in $d/Boot0*-$g; do
  hexdump -ve '1/1 "%02x"' $f | grep -q 030c1b00 || continue
  n=${f##*/Boot}; n=${n%%-*}; lo=$(printf '%o' 0x${n#??}); hi=$(printf '%o' 0x${n%??})
  printf "\\007\\000\\000\\000\\$lo\\$hi" > /tmp/bootnext; dd if=/tmp/bootnext of=$d/BootNext-$g bs=6 2>/dev/null && echo "prochain demarrage : reseau ($n)"; break
done; umount $d; """


def reboot(network=False):
    print("redemarrage du mini PC par SSH")
    try:
        code = ssh_machine((NET_ONCE if network else "") + "sync; reboot")
    except subprocess.TimeoutExpired:
        code = 124
    if code not in (0, 255):
        print(f"reboot : code {code}")
    if code:
        print("SSH sans reponse propre : si le mini PC ne redemarre pas, couper puis remettre son alimentation")
    return code


def fetch(args, incoming):
    """Place l'image dans incoming et renvoie l'empreinte attendue."""
    if args.file:
        source = Path(args.file)
        sidecar = Path(str(source) + ".sha256")
        expected = args.sha256 or (sidecar.read_text().split()[0] if sidecar.is_file() else None)
        if not expected:
            sys.exit(f"empreinte inconnue : fournir --sha256 ou {sidecar.name}")
        shutil.copyfile(source, incoming)
        return expected.lower()
    remote = args.remote_path
    out = subprocess.run(["ssh", "-o", "BatchMode=yes", BUILD, f"sha256sum {remote}"],
                         capture_output=True, text=True, timeout=120)
    if out.returncode:
        sys.exit(f"ssh {BUILD} : {out.stderr.strip()}\nDefinir BERETOS_BUILD, ou copier l'image et utiliser --file")
    if subprocess.run(["scp", "-o", "BatchMode=yes", f"{BUILD}:{remote}", str(incoming)],
                      timeout=1800).returncode:
        sys.exit("scp a echoue")
    return out.stdout.split()[0]


def cmd_push(args):
    DATA.mkdir(parents=True, exist_ok=True)
    incoming = DATA / "incoming.efi"
    try:
        expected = fetch(args, incoming)
        data = incoming.read_bytes()
        digest = srv.sha256(data)
        if digest != expected:
            sys.exit(f"empreinte incorrecte : attendu {expected}, obtenu {digest}")
        bad = srv.check_efi(data)
        if bad:
            sys.exit(f"image refusee : {bad}")
        since = time.time()
        os.replace(incoming, DATA / srv.BOOT_NAME)
    finally:
        incoming.unlink(missing_ok=True)
    if api("control", {"action": "retry", "sha": digest}) is None:
        srv.Store(DATA).retry(digest)
        print("ATTENTION : serveur d'amorcage injoignable, le lancer : python deploy/pxe_server.py")
    print(f"image {digest[:12]} ({len(data) / 1e6:.1f} Mo) en service")
    if not args.no_reboot:
        reboot(network=True)
    if args.wait:
        code = wait_healthy(digest, since, args.timeout)
        if code == 0 and ssh_machine("true"):
            print("SSH REFUSE sur cette image : elle ne va pas sur le SSD")
            return 1
        if code == 0 and not args.no_disk:
            return install_disk(data, digest)
        return code
    return 0


def install_disk(data, digest):
    """Copie l'image confirmee saine sur le SSD du mini PC, pour demarrer sans le PC."""
    code = ssh_machine(f"blkid | grep -q 'LABEL=\"BERETOS_EFI\"' || exit 3; t=$(mktemp); cat > $t; "
                   f"beretos-disk install $t {digest}; r=$?; rm -f $t; exit $r", 120, data)
    if code == 3:
        print("pas de SSD BeretOS dans le mini PC : demarrage par le PC uniquement")
        return 0
    return code


def cmd_software(args):
    """Envoie logiciels.sqsh (vim, gcc, Firefox...) sur le SSD. L'ancien n'est remplace qu'une fois le nouveau verifie."""
    source = Path(args.file)
    with source.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    pc, machine = addresses()
    # l'ancien fichier, s'il est ouvert, reste lisible jusqu'au redemarrage ; les ajouts (apk add) sont lies a sa version
    command = (f"d=/data/logiciels; mountpoint -q /data || exit 3; mkdir -p $d; t=$d/arrivee; cat > $t; "
               f"[ \"$(sha256sum < $t | cut -d' ' -f1)\" = {digest} ] || {{ rm -f $t; exit 4; }}; "
               f"mv $t $d/logiciels.sqsh; sync; df -h /data | tail -1")
    with source.open("rb") as f:
        code = subprocess.run(["ssh", "-b", pc, "-i", str(KEY), "-o", "IdentitiesOnly=yes", "-o", "BatchMode=yes",
                               "-o", "ConnectTimeout=5", "-o", "StrictHostKeyChecking=no", "-o", "Compression=no",
                               "-o", "UserKnownHostsFile=/dev/null", "-o", "LogLevel=ERROR",
                               f"root@{machine}", command], stdin=f, timeout=900).returncode
    print({0: "logiciels en place, pris en compte au prochain demarrage si d'anciens etaient ouverts",
           3: "pas de SSD de donnees dans le mini PC", 4: "copie abimee, rien n'a ete remplace"}.get(code, f"echec, code {code}"))
    return code


def ssh_out(command):
    """Comme ssh_machine, mais rend la sortie ; None si le mini PC ne repond pas."""
    pc, machine = addresses()
    r = subprocess.run(["ssh", "-b", pc, "-i", str(KEY), "-o", "IdentitiesOnly=yes", "-o", "BatchMode=yes",
                        "-o", "ConnectTimeout=3", "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
                        "-o", "LogLevel=ERROR", f"root@{machine}", command], capture_output=True, text=True, timeout=30)
    return None if r.returncode == 255 else r.stdout.strip()


def cmd_maj(args):
    """Mise a jour du SSD : image signee ici, essayee une fois par le mini PC, adoptee seulement si elle est saine."""
    source = Path(args.file)
    data = source.read_bytes()
    bad = srv.check_efi(data)
    if bad:
        sys.exit(f"image refusee : {bad}")
    with tempfile.TemporaryDirectory() as d:
        copie = Path(d) / "image.efi"
        copie.write_bytes(data)
        subprocess.run(["ssh-keygen", "-q", "-Y", "sign", "-f", str(KEY), "-n", "beretos-maj", str(copie)], check=True, capture_output=True)
        signature = Path(f"{copie}.sig").read_bytes()
    nom = f"/data/maj/{re.sub('[^A-Za-z0-9._-]', '-', source.name)}"
    if (ssh_machine(f"mkdir -p /data/maj; rm -f /data/maj/*; cat > {nom}", 120, data) or ssh_machine(f"cat > {nom}.sig; sync", 60, signature)):
        sys.exit("envoi impossible, rien n'est change")
    srv.atomic_write(DATA / srv.PROPOSED_NAME, data) # servie par le reseau des que le mini PC annonce l'avoir adoptee
    if args.proposer:
        print("proposee : a installer depuis Parametres sur le mini PC")
        return 0
    avant = ssh_out("cat /proc/sys/kernel/random/boot_id")
    if ssh_machine("beretos-maj essai", 120):
        return 1
    ssh_machine("sync; (sleep 1; reboot) > /dev/null 2>&1 &")
    end = time.time() + args.timeout
    while time.time() < end:
        time.sleep(3)
        try:
            etat = ssh_out("cat /proc/sys/kernel/random/boot_id; cat /etc/beretos-version; [ -e /run/beretos/health ] && echo sain; ls /data/maj | wc -l")
        except subprocess.TimeoutExpired:
            continue
        lignes = (etat or "").split("\n")
        if len(lignes) == 4 and lignes[0] != avant and lignes[3] == "0":
            print(f"adoptee : version {lignes[1]}, desormais sur le SSD")
            digest = srv.sha256(data) # le demarrage par le reseau doit servir la meme version
            tmp = DATA / "incoming.efi"
            tmp.write_bytes(data)
            os.replace(tmp, DATA / srv.BOOT_NAME)
            if api("control", {"action": "retry", "sha": digest}) is None:
                srv.Store(DATA).retry(digest)
            return 0
    print(f"PAS ADOPTEE en {args.timeout:.0f} s ; version en marche : {ssh_out('cat /etc/beretos-version') or 'aucune reponse'}")
    return 1


def wait_healthy(target, since, timeout):
    """0 : image cible confirmee ; 2 : repli sur une autre image ; 1 : delai depasse ou ok=false."""
    end = time.time() + timeout
    while time.time() < end:
        state, _ = status()
        health = state.get("last_health") or {}
        if health.get("received", 0) >= since and health.get("sha"):
            if health["sha"] == target and health.get("ok") is True:
                print(f"sain : version {health.get('version')}, demarrage {health.get('boot_ms')} ms")
                return 0
            if health["sha"] != target and target in state["failed"]:
                print(f"REPLI : {state['failed'][target]} ; image en marche {health['sha'][:12]} "
                      f"(version {health.get('version')})")
                return 2
        time.sleep(2)
    state = status()[0]
    reason = state["failed"].get(target)
    print(f"pas de confirmation en {timeout:.0f} s" + (f" ({reason})" if reason else ""))
    print(diagnose(state, since))
    return 1


def cmd_wait(args):
    state, _ = status()
    target = (state["images"].get(srv.BOOT_NAME) or {}).get("sha256")
    if not target:
        sys.exit("aucune image en service")
    health = state.get("last_health") or {}
    if health.get("sha") == target and health.get("ok") is True and not state.get("pending"):
        print(f"deja sain : version {health.get('version')}, demarrage {health.get('boot_ms')} ms")
        return 0
    return wait_healthy(target, 0, args.timeout)


def cmd_status(_):
    state, live = status()
    print(f"serveur        : {'en marche' if live else 'ARRETE ou injoignable'}")
    print(f"demarrage      : {diagnose(state)}")
    for key, label in (("pxe_seen", "DHCP PXE"), ("boot_request", "demande image"), ("delivered_at", "image servie")):
        when = state.get(key)
        print(f"{label:<15}: " + (f"il y a {state['now'] - when:.0f} s" if when else "jamais"))
    print(f"SSH du mini PC     : {'repond' if machine_reachable() else 'ne repond pas'}")
    for name, img in state["images"].items():
        flag = " (EN ECHEC : " + state["failed"][img["sha256"]] + ")" if img["sha256"] in state["failed"] else ""
        print(f"{name:<15}: {img['sha256'][:12]}  {img['size'] / 1e6:.1f} Mo{flag}")
    pending = state.get("pending")
    if pending:
        print(f"en attente     : {pending['sha'][:12]}, encore {pending['deadline'] - state['now']:.0f} s")
    health = state.get("last_health")
    if health:
        print(f"derniere sante : ok={health.get('ok')} version={health.get('version')} "
              f"boot_ms={health.get('boot_ms')} il y a {state['now'] - health['received']:.0f} s")
    return 0


def cmd_logs(args):
    if args.server:
        path = DATA / "server.log"
        if not path.is_file():
            sys.exit(f"pas de journal : {path}")
        print("\n".join(path.read_text("utf-8", "replace").splitlines()[-args.lines:]))
        return 0
    n = args.lines
    return ssh_machine(f"dmesg | tail -n {n}; for f in /var/log/messages /var/log/*.log; do "
                   f"[ -f \"$f\" ] && {{ echo \"== $f\"; tail -n {n} \"$f\"; }}; done; true")


def cmd_rollback(args):
    result = api("control", {"action": "rollback"})
    message = result["message"] if result else srv.Store(DATA).rollback()
    print(message)
    if not message.startswith("retour arriere"):
        return 1
    if not args.no_reboot:
        reboot()
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = p.add_subparsers(dest="command", required=True)
    s = sub.add_parser("push", help="mettre en service une nouvelle image et redemarrer le mini PC")
    s.add_argument("--file", help="image locale au lieu de la machine de build")
    s.add_argument("--sha256")
    s.add_argument("--remote-path", default="beretos/out/beretos.efi")
    s.add_argument("--no-reboot", action="store_true")
    s.add_argument("--wait", action="store_true", help="attendre la confirmation de sante")
    s.add_argument("--no-disk", action="store_true", help="ne pas mettre a jour le SSD du mini PC")
    s.add_argument("--timeout", type=float, default=300)
    s.set_defaults(func=cmd_push)
    s = sub.add_parser("maj", help="mettre a jour le SSD : image signee, essayee une fois, adoptee si elle est saine")
    s.add_argument("--file", required=True)
    s.add_argument("--proposer", action="store_true", help="l'envoyer seulement ; elle s'installe depuis Parametres")
    s.add_argument("--timeout", type=float, default=120)
    s.set_defaults(func=cmd_maj)
    s = sub.add_parser("logiciels", help="envoyer logiciels.sqsh (vim, gcc, Firefox...) sur le SSD du mini PC")
    s.add_argument("file")
    s.set_defaults(func=cmd_software)
    sub.add_parser("status").set_defaults(func=cmd_status)
    s = sub.add_parser("logs")
    s.add_argument("--server", action="store_true", help="journal du serveur d'amorcage")
    s.add_argument("-n", "--lines", type=int, default=100)
    s.set_defaults(func=cmd_logs)
    sub.add_parser("reboot").set_defaults(func=lambda a: reboot())
    s = sub.add_parser("cmd", help="reveiller le mini PC si besoin et lancer une commande")
    s.add_argument("commande"); s.add_argument("--timeout", type=float, default=3600)
    s.set_defaults(func=cmd_run)
    s = sub.add_parser("rollback")
    s.add_argument("--no-reboot", action="store_true")
    s.set_defaults(func=cmd_rollback)
    s = sub.add_parser("wait-healthy")
    s.add_argument("--timeout", type=float, default=300)
    s.set_defaults(func=cmd_wait)
    sub.add_parser("fix-key", help="restreindre les droits de la cle privee (exige par SSH)").set_defaults(func=cmd_fix_key)
    args = p.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())

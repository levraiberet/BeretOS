#!/usr/bin/env python3
"""Serveur d'amorcage BeretOS : DHCP + TFTP + HTTP + sante, bibliotheque standard seule.

N'ecoute que sur l'adresse de la carte du cable direct, lue au lancement : APIPA 169.254.x.y/16
(mode sans administrateur) ou 10.77.0.1/24. Toute autre adresse est refusee, ainsi qu'une carte
qui n'est pas Ethernet ou qui porte une route par defaut : le serveur ne peut pas repondre au
reseau domestique. Une seconde ecoute sur 127.0.0.1:8077 sert a machine.py.
Sous Linux (tests), --iface est obligatoire et lie le socket DHCP a cette interface.
"""
import argparse
import hashlib
import http.server
import ipaddress
import json
import logging
import logging.handlers
import os
import queue
import socket
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

SERVER_IP = "10.77.0.1"
LINK_LOCAL = ipaddress.IPv4Network("169.254.0.0/16")
CABLE_NAME = "Ethernet 2"
BOOT_NAME = "beretos.efi"
GOOD_NAME = "beretos-good.efi"
PREV_NAME = "beretos-prev.efi"
PENDING_NAME = "pending.efi"
PROPOSED_NAME = "proposee.efi"  # envoyee au mini PC, pas encore installee
DEFAULT_DATA = Path(os.environ.get("BERETOS_DATA_DIR") or Path(__file__).resolve().parent / "data")
MAGIC = b"\x63\x82\x53\x63"


def lire_mac():
    """Adresse MAC du mini PC : BERETOS_MAC, sinon la premiere ligne de deploy/data/mac. Le serveur ne repond qu'a elle."""
    v = os.environ.get("BERETOS_MAC", "")
    if not v:
        try:
            v = (DEFAULT_DATA / "mac").read_text().strip()
        except OSError:
            v = ""
    return v.lower().replace("-", ":") or "02:00:00:00:00:00"  # inconnue : personne n'est servi


MACHINE_MAC = lire_mac()

log = logging.getLogger("beretos")


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def norm_mac(mac):
    hexa = mac.lower().replace("-", "").replace(":", "")
    if len(hexa) != 12 or any(c not in "0123456789abcdef" for c in hexa):
        raise ValueError(f"MAC invalide : {mac}")
    return ":".join(hexa[i:i + 2] for i in range(0, 12, 2))


def network_for(ip):
    """(prefixe, adresse du mini PC, premiere adresse des MAC supplementaires, routee ?) selon le serveur."""
    addr = ipaddress.IPv4Address(ip)
    if str(addr) == SERVER_IP:
        return 24, "10.77.0.2", "10.77.0.100", True
    if addr in LINK_LOCAL:  # mode sans administrateur : ni passerelle ni DNS
        machine = "169.254.77.2" if str(addr) != "169.254.77.2" else "169.254.77.3"
        return 16, machine, "169.254.77.100", False
    if addr.is_loopback:  # tests
        return 24, "10.77.0.2", "10.77.0.100", True
    raise ValueError(f"adresse d'ecoute refusee : {ip} (seulement 169.254.x.y du cable, {SERVER_IP}, "
                     "ou 127.x pour les tests)")


def parse_cable(line, name):
    """line = 'media|routes par defaut|adresse' tel que produit par cable_address."""
    media, routes, ip = (line.strip().split("|") + ["", "", ""])[:3]
    if "802.3" not in media:
        raise ValueError(f"'{name}' n'est pas une carte Ethernet ({media or 'type inconnu'})")
    if routes != "0":
        raise ValueError(f"'{name}' porte une route par defaut : ce n'est pas le cable direct")
    if not ip:
        raise OSError(f"'{name}' n'a pas encore d'adresse IPv4 (mini PC eteint ou cable debranche ?)")
    network_for(ip)
    return ip


def cable_address(name):
    """Adresse IPv4 actuelle de la carte du cable (Windows, lecture seule, sans administrateur)."""
    script = ("$ErrorActionPreference='Stop'; $a=Get-NetAdapter -Name $env:BERETOS_IFACE; "
              "$g=@(Get-NetRoute -InterfaceIndex $a.ifIndex -DestinationPrefix '0.0.0.0/0' "
              "-ErrorAction SilentlyContinue).Count; "
              "$ip=Get-NetIPAddress -InterfaceIndex $a.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue | "
              "Where-Object AddressState -eq 'Preferred' | Select-Object -First 1; "
              '"$($a.PhysicalMediaType)|$g|$($ip.IPAddress)"')
    out = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", script],
                         capture_output=True, text=True, errors="replace", timeout=60,
                         env=dict(os.environ, BERETOS_IFACE=name))
    if out.returncode:
        raise OSError(f"interface '{name}' illisible : {out.stderr.strip()[:300]}")
    return parse_cable(out.stdout, name)


def check_efi(data):
    """Renvoie None si data ressemble a une application UEFI x86_64 complete, sinon la raison."""
    try:
        if data[:2] != b"MZ":
            return "pas d'en-tete MZ"
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[pe:pe + 4] != b"PE\0\0":
            return "pas d'en-tete PE"
        machine, nsections, _, _, _, optsize, _ = struct.unpack_from("<HHIIIHH", data, pe + 4)
        if machine != 0x8664:
            return f"architecture {machine:#x}, x86_64 attendu"
        opt = pe + 24
        if struct.unpack_from("<H", data, opt)[0] != 0x20B:
            return "en-tete optionnel non PE32+"
        if struct.unpack_from("<H", data, opt + 68)[0] != 10:
            return "sous-systeme different d'une application EFI"
        for i in range(nsections):
            size, offset = struct.unpack_from("<II", data, opt + optsize + 40 * i + 16)
            if size and offset + size > len(data):
                return "fichier tronque"
    except struct.error:
        return "fichier trop court"
    return None


def atomic_write(path, data):
    tmp = path.with_name(path.name + ".tmp")
    with open(tmp, "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    for attempt in range(20):
        try:
            os.replace(tmp, path)
            return
        except PermissionError:  # Windows : fichier momentanement ouvert
            if attempt == 19:
                raise
            time.sleep(0.1)


class Store:
    """Images et etat de la bascule de secours (persistant dans state.json)."""

    def __init__(self, data_dir, timeout=150.0, clock=time.time):
        self.dir = Path(data_dir)
        self.dir.mkdir(parents=True, exist_ok=True)
        self.timeout = timeout
        self.clock = clock
        self.lock = threading.RLock()
        self._cache = {}
        self.state = {"pending": None, "last_served": None, "failed": {}, "good": None,
                      "confirmed_version": None, "last_health": None,
                      "pxe_seen": None, "boot_request": None, "delivered_at": None,
                      "server_ip": None, "machine_ip": None}
        try:
            self.state.update(json.loads((self.dir / "state.json").read_text("utf-8")))
        except FileNotFoundError:
            pass
        except (ValueError, OSError) as e:
            log.error("state.json illisible (%s), reparti de zero", e)
        good = self.load(GOOD_NAME)
        self.state["good"] = good[1] if good else None

    def seen(self, event):
        """Horodate un signe de vie du mini PC (pxe_seen : DHCP PXE, boot_request : fichier demande)."""
        with self.lock:
            self.state[event] = self.clock()
            self.save()

    def save(self):
        atomic_write(self.dir / "state.json", json.dumps(self.state, indent=1).encode())

    def load(self, name):
        """(octets, sha256) d'une image, ou None. Cache invalide sur taille/date."""
        path = self.dir / name
        try:
            st = path.stat()
            key = (st.st_size, st.st_mtime_ns)
            if name not in self._cache or self._cache[name][0] != key:
                data = path.read_bytes()
                self._cache[name] = (key, data, sha256(data))
        except FileNotFoundError:
            self._cache.pop(name, None)
            return None
        return self._cache[name][1], self._cache[name][2]

    def _fail(self, digest, reason):
        log.warning("ECHEC image %s : %s", digest[:12], reason)
        self.state["failed"][digest] = reason
        if self.state["pending"] and self.state["pending"]["sha"] == digest:
            self.state["pending"] = None

    def tick(self):
        with self.lock:
            p = self.state["pending"]
            if p and self.clock() > p["deadline"]:
                self._fail(p["sha"], f"aucune sante ok=true en {self.timeout:.0f} s")
                self.save()

    def choose(self):
        """Appele a chaque demande d'amorcage. Renvoie (octets, sha, role) ou None."""
        with self.lock:
            self.seen("boot_request")
            self.tick()
            p = self.state["pending"]
            if p:
                self._fail(p["sha"], "le mini PC redemande un demarrage avant confirmation")
                self.state["last_served"] = None
                self.save()
            cand, good = self.load(BOOT_NAME), self.load(GOOD_NAME)
            good_sha = good[1] if good else None
            if cand:
                bad = check_efi(cand[0])
                if bad:
                    log.error("%s refuse : %s", BOOT_NAME, bad)
                    cand = None
            if cand and cand[1] not in self.state["failed"]:
                return cand[0], cand[1], "good" if cand[1] == good_sha else "candidate"
            if good and good_sha not in self.state["failed"]:
                return good[0], good_sha, "good"
            if good:
                log.error("image de secours marquee en echec, servie faute de mieux")
                return good[0], good_sha, "good"
            if cand:
                log.error("aucune image de secours : image en echec resservie")
                return cand[0], cand[1], "candidate"
            return None

    def delivered(self, data, digest, role):
        with self.lock:
            log.info("image %s (%s, %d octets) entierement transmise", digest[:12], role, len(data))
            self.state["last_served"] = digest
            self.state["delivered_at"] = self.clock()
            if digest == self.state["good"]:
                self.state["pending"] = None
            else:
                atomic_write(self.dir / PENDING_NAME, data)
                now = self.clock()
                self.state["pending"] = {"sha": digest, "since": now, "deadline": now + self.timeout}
            self.save()

    def adopted(self, digest):
        """Le mini PC a mis cette image sur son SSD : c'est elle que le reseau doit servir, sinon il reviendrait en arriere."""
        with self.lock:
            good = self.load(GOOD_NAME)
            if good and good[1] == digest:
                image = good
            else:
                image = next((i for i in map(self.load, (PROPOSED_NAME, BOOT_NAME, PREV_NAME)) if i and i[1] == digest), None)
            if not image or check_efi(image[0]):
                log.error("le mini PC a adopte %s, inconnue ici : le reseau sert toujours l'ancienne", digest[:12])
                return
            if good and good[1] != digest:
                atomic_write(self.dir / PREV_NAME, good[0])
            atomic_write(self.dir / GOOD_NAME, image[0])
            atomic_write(self.dir / BOOT_NAME, image[0])
            self.state["good"] = digest
            self.state["pending"] = None
            self.state["failed"].pop(digest, None)
            self.save()
            log.info("image %s adoptee par le mini PC : servie aussi par le reseau", digest[:12])

    def health(self, report):
        if isinstance(report.get("adoptee"), str):
            return self.adopted(report["adoptee"])
        with self.lock:
            self.tick()
            self.state["last_health"] = dict(report, received=self.clock(), sha=self.state["last_served"])
            digest = self.state["last_served"]
            log.info("sante recue : %s (image %s)", json.dumps(report), (digest or "inconnue")[:12])
            if digest is None:
                log.warning("sante ignoree : aucune image transmise depuis la derniere demande")
            elif report.get("ok") is True:
                self.state["confirmed_version"] = report.get("version")
                self.state["failed"].pop(digest, None)  # sante tardive : l'image fonctionne
                if digest != self.state["good"]:
                    self._promote(digest)
                self.state["pending"] = None
            elif digest != self.state["good"]:
                self._fail(digest, "le mini PC signale ok=false")
            self.save()

    def _promote(self, digest):
        pending = self.load(PENDING_NAME)
        if not pending or pending[1] != digest:
            log.error("impossible de promouvoir %s : copie servie introuvable", digest[:12])
            return
        good = self.load(GOOD_NAME)
        if good:
            atomic_write(self.dir / PREV_NAME, good[0])
        atomic_write(self.dir / GOOD_NAME, pending[0])
        self.state["good"] = digest
        log.info("image %s confirmee : nouvelle %s", digest[:12], GOOD_NAME)

    def rollback(self):
        with self.lock:
            cand, good, prev = self.load(BOOT_NAME), self.load(GOOD_NAME), self.load(PREV_NAME)
            if not cand:
                return "aucune image courante"
            if good and cand[1] == good[1]:
                if not prev:
                    return "rien vers quoi revenir : pas d'image precedente confirmee"
                atomic_write(self.dir / GOOD_NAME, prev[0])
                self.state["good"] = prev[1]
            elif not good:
                return "rien vers quoi revenir : aucune image confirmee"
            self._fail(cand[1], "retour arriere demande")
            self.state["last_served"] = None
            self.save()
            return f"retour arriere : prochain demarrage sur {self.state['good'][:12]}"

    def retry(self, digest):
        """Oublie l'echec d'une image (nouveau push de la meme)."""
        with self.lock:
            self.state["failed"].pop(digest, None)
            self.save()

    def status(self):
        with self.lock:
            self.tick()
            images = {}
            for name in (BOOT_NAME, GOOD_NAME, PREV_NAME):
                img = self.load(name)
                if img:
                    images[name] = {"sha256": img[1], "size": len(img[0])}
            return dict(self.state, images=images, now=self.clock())


# ---------------------------------------------------------------- DHCP

def parse_dhcp(packet):
    if len(packet) < 240 or packet[236:240] != MAGIC:
        return None
    op, htype, hlen, _, xid, secs, flags = struct.unpack_from("!BBBBIHH", packet)
    if op != 1 or htype != 1 or hlen != 6:
        return None
    opts, i = {}, 240
    while i < len(packet):
        code = packet[i]
        if code == 255:
            break
        if code == 0:
            i += 1
            continue
        if i + 1 >= len(packet) or i + 2 + packet[i + 1] > len(packet):
            return None
        length = packet[i + 1]
        opts[code] = opts.get(code, b"") + packet[i + 2:i + 2 + length]
        i += 2 + length
    return {"xid": xid, "flags": flags, "ciaddr": packet[12:16], "giaddr": packet[24:28],
            "mac": ":".join(f"{b:02x}" for b in packet[28:34]), "chaddr": packet[28:44], "opts": opts}


class Dhcp:
    def __init__(self, server_ip, leases, dns, http_port, lease_time=3600, on_pxe=None):
        self.on_pxe = on_pxe
        prefix, _, _, self.routed = network_for(server_ip)
        self.netmask = str(ipaddress.IPv4Network(f"0.0.0.0/{prefix}").netmask)
        self.server_ip = server_ip
        self.leases = leases  # mac -> ip
        self.dns = dns
        self.http_port = http_port
        self.lease_time = lease_time

    def handle(self, packet):
        """Renvoie (reponse, destination_ciaddr|None) ou None si aucune reponse."""
        req = parse_dhcp(packet)
        if not req or req["giaddr"] != bytes(4):
            return None
        ip = self.leases.get(req["mac"])
        if not ip:
            log.debug("DHCP ignore : MAC inconnue %s", req["mac"])
            return None
        opts = req["opts"]
        mtype = opts.get(53, b"\0")[0]
        sid = opts.get(54)
        if sid and sid != socket.inet_aton(self.server_ip):
            return None
        if mtype == 1:
            reply_type = 2
        elif mtype == 3:
            wanted = opts.get(50) or req["ciaddr"]
            reply_type = 5 if wanted == socket.inet_aton(ip) else 6
        else:
            if mtype == 4:
                log.warning("DHCP DECLINE de %s : %s deja utilisee ?", req["mac"], ip)
            return None

        vendor = opts.get(60, b"")
        arch = struct.unpack("!H", opts[93][:2])[0] if len(opts.get(93, b"")) >= 2 else None
        bootfile = None
        extra = []
        if reply_type != 6 and (vendor.startswith((b"PXEClient", b"HTTPClient")) or arch is not None):
            if arch in (7, 9):
                bootfile = BOOT_NAME
            elif arch == 16:
                bootfile = f"http://{self.server_ip}:{self.http_port}/{BOOT_NAME}"
                extra.append((60, b"HTTPClient"))
            else:
                log.warning("DHCP : architecture %s non prise en charge (activer le boot UEFI)", arch)

        reply = bytearray(240)
        struct.pack_into("!BBBBIHH", reply, 0, 2, 1, 6, 0, req["xid"], 0, req["flags"])
        if reply_type == 5:
            reply[12:16] = req["ciaddr"]
        if reply_type != 6:
            reply[16:20] = socket.inet_aton(ip)
        reply[28:44] = req["chaddr"]
        reply[236:240] = MAGIC
        out = [(53, bytes([reply_type])), (54, socket.inet_aton(self.server_ip))]
        if reply_type != 6:
            out += [(51, struct.pack("!I", self.lease_time)),
                    (58, struct.pack("!I", self.lease_time // 2)),
                    (59, struct.pack("!I", self.lease_time * 7 // 8)),
                    (1, socket.inet_aton(self.netmask)),
                    (12, b"beretos")]
            if self.routed:
                out += [(3, socket.inet_aton(self.server_ip)),
                        (6, b"".join(socket.inet_aton(d) for d in self.dns))]
        if bootfile:
            reply[20:24] = socket.inet_aton(self.server_ip)
            reply[108:108 + len(bootfile)] = bootfile.encode()
            out += [(66, self.server_ip.encode()), (67, bootfile.encode())]
        out += extra
        if bootfile and self.on_pxe and req["mac"] == MACHINE_MAC:
            self.on_pxe()
        if 97 in opts:
            out.append((97, opts[97]))
        for code, value in out:
            reply += bytes([code, len(value)]) + value
        reply.append(255)
        reply += bytes(max(0, 300 - len(reply)))
        log.info("DHCP %s -> %s a %s (%s)%s", {1: "DISCOVER", 3: "REQUEST"}[mtype],
                 {2: "OFFER", 5: "ACK", 6: "NAK"}[reply_type], req["mac"], ip,
                 f", amorcage {bootfile} (arch {arch})" if bootfile else "")
        unicast = None
        if reply_type == 5 and req["ciaddr"] != bytes(4):
            unicast = socket.inet_ntoa(req["ciaddr"])
        return bytes(reply), unicast


def udp_socket(ip, port, iface=None, broadcast=False):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
        s.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
    else:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if broadcast:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    if iface:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_BINDTODEVICE, iface.encode() + b"\0")
    s.bind((ip, port))
    return s


def dhcp_socket(listen, port, iface):
    if ipaddress.IPv4Address(listen).is_loopback:
        return udp_socket(listen, port)
    if sys.platform == "win32":
        # Un socket lie a 10.77.0.1 ne recoit et n'emet les diffusions que sur cette interface.
        return udp_socket(listen, port, broadcast=True)
    if not iface:
        raise ValueError("--iface est obligatoire hors Windows (le DHCP doit etre lie a une interface)")
    # Linux ne livre pas les diffusions a un socket lie en unicast : lien a l'interface.
    return udp_socket("0.0.0.0", port, iface=iface, broadcast=True)


def serve_dhcp(sock, dhcp, listen, stop):
    loopback = ipaddress.IPv4Address(listen).is_loopback
    sock.settimeout(0.5)
    while not stop.is_set():
        try:
            packet, source = sock.recvfrom(4096)
            result = dhcp.handle(packet)
            if result:
                reply, unicast = result
                if loopback:
                    sock.sendto(reply, source)
                else:
                    sock.sendto(reply, (unicast or "255.255.255.255", 68))
        except (socket.timeout, ConnectionResetError):
            continue
        except OSError as e:
            if stop.is_set():
                break
            log.error("DHCP : %s", e)
            time.sleep(1)
        except Exception:
            log.exception("DHCP : paquet ignore")


# ---------------------------------------------------------------- TFTP

def tftp_error(code, message):
    return struct.pack("!HH", 5, code) + message.encode() + b"\0"


class Tftp:
    """TFTP en port unique (69) : un seul port a ouvrir dans le pare-feu."""

    def __init__(self, sock, store, timeout=1.0, retries=6, max_blksize=1468, max_window=64):
        self.sock, self.store = sock, store
        self.timeout, self.retries = timeout, retries
        self.max_blksize, self.max_window = max_blksize, max_window
        self.sessions = {}

    def send(self, data, addr):
        try:
            self.sock.sendto(data, addr)
        except OSError as e:
            log.debug("TFTP envoi %s : %s", addr, e)

    def serve(self, stop):
        self.sock.settimeout(0.5)
        while not stop.is_set():
            try:
                packet, addr = self.sock.recvfrom(65535)
            except (socket.timeout, ConnectionResetError):
                continue
            except OSError as e:
                if stop.is_set():
                    break
                log.error("TFTP : %s", e)
                time.sleep(1)
                continue
            if len(packet) < 4:
                continue
            opcode = struct.unpack_from("!H", packet)[0]
            if opcode == 1:
                old = self.sessions.pop(addr, None)
                if old:
                    old.put(None)
                q = self.sessions[addr] = queue.Queue()
                threading.Thread(target=self.session, args=(addr, packet[2:], q), daemon=True).start()
            elif opcode == 2:
                self.send(tftp_error(2, "lecture seule"), addr)
            elif addr in self.sessions:
                self.sessions[addr].put(packet)
            elif opcode != 5:
                self.send(tftp_error(5, "transfert inconnu"), addr)

    def open(self, name):
        """(octets, sha, role) ; role None = pas une demande d'amorcage."""
        if name == BOOT_NAME:
            return self.store.choose()
        if name in (GOOD_NAME, PREV_NAME):
            img = self.store.load(name)
            return (img[0], img[1], None) if img else None
        return None

    def session(self, addr, body, q):
        try:
            self._session(addr, body, q)
        except Exception:
            log.exception("TFTP %s", addr)
            self.send(tftp_error(0, "erreur interne"), addr)
        finally:
            if self.sessions.get(addr) is q:
                del self.sessions[addr]

    def _session(self, addr, body, q):
        parts = body.split(b"\0")
        if len(parts) < 3 or parts[1].lower() != b"octet":
            return self.send(tftp_error(4, "mode octet requis"), addr)
        name = parts[0].decode("ascii", "replace").lstrip("/\\")
        options = {parts[i].decode("ascii", "replace").lower(): parts[i + 1].decode("ascii", "replace")
                   for i in range(2, len(parts) - 1, 2)}
        found = self.open(name)
        if not found:
            log.warning("TFTP %s : %r introuvable", addr[0], name)
            return self.send(tftp_error(1, "fichier introuvable"), addr)
        data, digest, role = found

        blksize, window, timeout, oack = 512, 1, self.timeout, {}

        def number(key, low, high):
            try:
                value = int(options[key])
            except (KeyError, ValueError):
                return None
            return min(value, high) if value >= low else None

        if (v := number("blksize", 8, self.max_blksize)) is not None:
            blksize = oack["blksize"] = v
        if "tsize" in options:
            oack["tsize"] = len(data)
        if (v := number("timeout", 1, 255)) is not None:
            timeout = oack["timeout"] = v
        if (v := number("windowsize", 1, self.max_window)) is not None:
            window = oack["windowsize"] = v

        log.info("TFTP %s : %s -> %s, %d octets, blksize %d, fenetre %d",
                 addr[0], name, digest[:12], len(data), blksize, window)
        total = len(data) // blksize + 1  # le dernier bloc est toujours plus court que blksize
        view = memoryview(data)

        def send_window(base):
            for n in range(base, min(base + window, total + 1)):
                self.send(struct.pack("!HH", 3, n & 0xFFFF) + view[(n - 1) * blksize:n * blksize], addr)

        # base = premier bloc non acquitte ; 0 = attente de l'ACK de l'OACK
        base = 0 if oack else 1
        first = (struct.pack("!H", 6) + b"".join(f"{k}\0{v}\0".encode() for k, v in oack.items())
                 if oack else None)

        def transmit():
            if base == 0:
                self.send(first, addr)
            else:
                send_window(base)

        transmit()
        tries = 0
        last_sent = base + window > total and base > 0
        deadline = time.monotonic() + timeout
        while True:
            try:
                packet = q.get(timeout=max(0.001, deadline - time.monotonic()))
            except queue.Empty:
                tries += 1
                if tries > self.retries:
                    log.warning("TFTP %s : abandon au bloc %d/%d", addr[0], base, total)
                    # tout a ete emis, seul le dernier ACK manque : considerer l'image transmise
                    if last_sent and total - base == 0 and role:
                        self.store.delivered(data, digest, role)
                    return
                transmit()
                deadline = time.monotonic() + timeout
                continue
            if packet is None:
                return
            opcode, value = struct.unpack_from("!HH", packet)
            if opcode == 5:
                log.info("TFTP %s : interrompu par le client (code %d)", addr[0], value)
                return
            if opcode != 4:
                continue
            if base == 0:
                if value != 0:
                    continue
                base = 1
            else:
                sent = min(window, total - base + 1)
                advance = (value - (base - 1)) & 0xFFFF
                if advance == 0 and window == 1:
                    continue  # ACK en double : ne pas dupliquer l'envoi
                if advance > sent:
                    continue
                base += advance
                if base > total:
                    break
            tries = 0
            send_window(base)
            last_sent = base + window > total
            deadline = time.monotonic() + timeout
        log.info("TFTP %s : %s termine", addr[0], name)
        if role:
            self.store.delivered(data, digest, role)


# ---------------------------------------------------------------- HTTP

class HttpHandler(http.server.BaseHTTPRequestHandler):
    server_version = "beretos-pxe"
    protocol_version = "HTTP/1.1"
    timeout = 30

    def log_message(self, fmt, *args):
        log.debug("HTTP %s %s", self.client_address[0], fmt % args)

    def reply(self, code, body=b"", ctype="application/json", head=False):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        if not head:
            self.wfile.write(body)

    def do_HEAD(self):
        self.serve_get(head=True)

    def do_GET(self):
        self.serve_get(head=False)

    def serve_get(self, head):
        app = self.server.app
        path = self.path.split("?")[0].lstrip("/")
        if path == "":
            # Le mini PC (pile CMOS morte) regle son horloge sur l'en-tete Date, ajoute par send_response.
            return self.reply(200, b"beretos\n", "text/plain", head=head)
        if path == "status":
            return self.reply(200, json.dumps(app.store.status()).encode(), head=head)
        if path == BOOT_NAME:
            if head:  # sonde de taille : ne doit pas compter comme un demarrage
                img = app.store.load(BOOT_NAME)
                if not img:
                    return self.reply(404, head=True)
                return self.reply(200, img[0], "application/efi", head=True)
            found = app.store.choose()
        elif path in (GOOD_NAME, PREV_NAME):
            img = app.store.load(path)
            found = (img[0], img[1], None) if img else None
        else:
            found = None
        if not found:
            return self.reply(404, head=head)
        data, digest, role = found
        self.reply(200, data, "application/efi", head=head)
        self.wfile.flush()
        if role and not head:
            app.store.delivered(data, digest, role)

    def do_POST(self):
        app = self.server.app
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 4096:
                return self.reply(400)
            body = json.loads(self.rfile.read(length))
            if not isinstance(body, dict):
                return self.reply(400)
        except ValueError:
            return self.reply(400)
        peer = self.client_address[0]
        loopback = ipaddress.IPv4Address(app.listen).is_loopback
        if self.path == "/health":
            if not (loopback or peer in app.health_peers):
                return self.reply(403)
            app.store.health(body)
            return self.reply(200, b"{}")
        if self.path == "/control":
            # une page web ne peut pas envoyer ce type sans requete prealable (refusee ici)
            if self.headers.get_content_type() != "application/json":
                return self.reply(415)
            if peer not in (app.listen, "127.0.0.1"):  # uniquement le PC lui-meme
                return self.reply(403)
            if body.get("action") == "rollback":
                return self.reply(200, json.dumps({"message": app.store.rollback()}).encode())
            if body.get("action") == "retry" and isinstance(body.get("sha"), str):
                app.store.retry(body["sha"])
                return self.reply(200, b"{}")
        self.reply(404)


class HttpServer(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, addr, app):
        self.app = app
        super().__init__(addr, HttpHandler)

    def server_bind(self):
        if sys.platform == "win32":
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        else:  # redemarrage rapide malgre les connexions en TIME_WAIT
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        # pas de resolution de nom inverse (lente sur une interface sans DNS)
        self.socket.bind(self.server_address)
        self.server_address = self.socket.getsockname()
        self.server_name, self.server_port = self.server_address[:2]


class App:
    def __init__(self, args):
        self.args = args
        self.store = Store(args.data, args.health_timeout)
        self.extra = [norm_mac(m) for m in args.allow_mac]
        self.stop = threading.Event()
        self.threads, self.closers = [], []
        self.lost, self.tftp = False, None
        self.configure(self.resolve())

    def resolve(self):
        """Adresse d'ecoute : lue sur la carte du cable, jamais choisie librement."""
        a = self.args
        if a.listen != "auto":
            network_for(a.listen)
            if sys.platform == "win32" and not ipaddress.IPv4Address(a.listen).is_loopback \
                    and cable_address(a.interface_name) != a.listen:
                raise ValueError(f"{a.listen} n'est pas l'adresse de '{a.interface_name}'")
            return a.listen
        if sys.platform != "win32":
            raise ValueError("--listen est obligatoire hors Windows")
        return cable_address(a.interface_name)

    def configure(self, ip):
        _, machine_ip, extra_ip, _ = network_for(ip)
        self.listen, self.machine_ip = ip, machine_ip
        self.leases = {MACHINE_MAC: machine_ip}
        for i, mac in enumerate(self.extra):
            self.leases[mac] = str(ipaddress.IPv4Address(extra_ip) + i)
        self.health_peers = set(self.leases.values()) | {ip}

    def bind_all(self):
        a, socks = self.args, []
        try:
            d = dhcp_socket(self.listen, a.dhcp_port, a.iface)
            socks.append(d.close)
            t = udp_socket(self.listen, a.tftp_port)
            socks.append(t.close)
            https = []
            addresses = [(self.listen, a.health_port), (self.listen, a.http_port)]
            if not ipaddress.IPv4Address(self.listen).is_loopback:
                addresses.append(("127.0.0.1", a.health_port))  # machine.py, cable branche ou non
            for address in addresses:
                h = HttpServer(address, self)
                socks.append(h.server_close)
                https.append(h)
        except OSError:
            for close in socks:
                close()
            raise
        return d, t, https

    def start(self):
        d, t, https = self.bind_all()
        http_port = https[1].server_port
        dhcp = Dhcp(self.listen, self.leases, self.args.dns.split(","), http_port,
                    on_pxe=lambda: self.store.seen("pxe_seen"))
        tftp = self.tftp = Tftp(t, self.store)
        with self.store.lock:
            self.store.state.update(server_ip=self.listen, machine_ip=self.machine_ip)
            self.store.save()
        self.ports = {"dhcp": d.getsockname()[1], "tftp": t.getsockname()[1],
                      "health": https[0].server_port, "http": http_port}
        self.threads = [threading.Thread(target=serve_dhcp, args=(d, dhcp, self.listen, self.stop), daemon=True),
                        threading.Thread(target=tftp.serve, args=(self.stop,), daemon=True)]
        self.threads += [threading.Thread(target=h.serve_forever, daemon=True) for h in https]
        for th in self.threads:
            th.start()
        self.closers = [d.close, t.close] + [lambda h=h: (h.shutdown(), h.server_close()) for h in https]
        log.info("a l'ecoute sur %s %s ; baux : %s", self.listen, self.ports,
                 ", ".join(f"{m} -> {i}" for m, i in self.leases.items()))

    def close(self):
        self.stop.set()
        for th in self.threads[:2]:
            th.join(2)
        for close in self.closers:
            close()
        self.threads, self.closers = [], []
        self.stop = threading.Event()

    def follow_address(self):
        """L'adresse APIPA peut disparaitre (mini PC eteint) ou changer : rouvrir les ports au besoin."""
        if not self.threads:  # reouverture precedente echouee
            self.configure(self.resolve())
            return self.start()
        if self.args.listen != "auto":
            return
        if self.listen not in socket.gethostbyname_ex(socket.gethostname())[2]:
            self.lost = True
        if not self.lost:
            return
        ip = cable_address(self.args.interface_name)
        if ip != self.listen or not self.tftp.sessions:  # ne pas couper un transfert en cours
            log.warning("adresse du cable : %s -> %s, reouverture des ports", self.listen, ip)
            self.close()
            self.configure(ip)
            self.lost = False
            self.start()


def build_parser():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--listen", default="auto", help="auto : adresse actuelle de la carte du cable")
    p.add_argument("--interface-name", default=CABLE_NAME, help="Windows : nom de la carte du cable")
    p.add_argument("--iface", help="Linux uniquement : interface du cable (SO_BINDTODEVICE)")
    p.add_argument("--data", default=str(DEFAULT_DATA))
    p.add_argument("--health-timeout", type=float, default=150)
    p.add_argument("--allow-mac", action="append", default=[], help="MAC supplementaire (option explicite)")
    p.add_argument("--dns", default="1.1.1.1,9.9.9.9", help="DNS annonces au mini PC (mode 10.77.0.x seulement)")
    p.add_argument("--dhcp-port", type=int, default=67)
    p.add_argument("--tftp-port", type=int, default=69)
    p.add_argument("--health-port", type=int, default=8077)
    p.add_argument("--http-port", type=int, default=8078)
    p.add_argument("-v", "--verbose", action="store_true")
    return p


def main():
    args = build_parser().parse_args()
    Path(args.data).mkdir(parents=True, exist_ok=True)
    handlers = [logging.StreamHandler(),
                logging.handlers.RotatingFileHandler(Path(args.data) / "server.log", maxBytes=1_000_000,
                                                     backupCount=2, encoding="utf-8")]
    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO, handlers=handlers,
                        format="%(asctime)s %(levelname)s %(message)s")
    waiting, app = False, None
    while True:  # sans lien (mini PC eteint) la carte n'a pas d'adresse utilisable
        try:
            app = app or App(args)
            app.configure(app.resolve())
            app.start()
            break
        except ValueError as e:
            log.error("%s", e)
            sys.exit(1)
        except (OSError, subprocess.SubprocessError) as e:
            if not waiting:
                log.warning("ports impossibles a ouvrir (%s), nouvel essai toutes les 3 s", e)
                waiting = True
            time.sleep(3)
    try:
        ticks = 0
        while True:
            time.sleep(1)
            app.store.tick()
            ticks += 1
            if ticks % 10 == 0:
                try:
                    app.follow_address()
                except (OSError, ValueError, subprocess.SubprocessError) as e:
                    log.debug("carte du cable : %s", e)
    except KeyboardInterrupt:
        app.close()


if __name__ == "__main__":
    main()

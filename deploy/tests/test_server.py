"""Tests en boucle locale sur ports ephemeres : python deploy/tests/test_server.py -v"""
import json
import os
import socket
import struct
import sys
import tempfile
import time
import unittest
import urllib.request
from email.utils import parsedate_to_datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import machine  # noqa: E402
import pxe_server as srv  # noqa: E402

HTTP = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def fake_efi(tag, size=4096):
    """PE32+ x86_64 minimal, sous-systeme application EFI, une section."""
    b = bytearray(size)
    b[:2] = b"MZ"
    struct.pack_into("<I", b, 0x3C, 0x80)
    b[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", b, 0x84, 0x8664, 1, 0, 0, 0, 240, 0)
    struct.pack_into("<H", b, 0x98, 0x20B)
    struct.pack_into("<H", b, 0x98 + 68, 10)
    struct.pack_into("<II", b, 0x98 + 240 + 16, size - 0x200, 0x200)
    b[0x200:0x200 + len(tag)] = tag
    return bytes(b)


def dhcp_packet(mac, mtype, arch=7, vendor=b"PXEClient:Arch:00007", extra=(), flags=0x8000):
    p = bytearray(240)
    struct.pack_into("!BBBBIHH", p, 0, 1, 1, 6, 0, 0xABCD, 0, flags)
    p[28:34] = bytes.fromhex(mac.replace(":", ""))
    p[236:240] = srv.MAGIC
    opts = [(53, bytes([mtype]))]
    if vendor:
        opts.append((60, vendor))
    if arch is not None:
        opts.append((93, struct.pack("!H", arch)))
    for code, value in opts + list(extra):
        p += bytes([code, len(value)]) + value
    return bytes(p) + b"\xff"


def options(reply):
    out, i = {}, 240
    while reply[i] != 255:
        out[reply[i]] = reply[i + 2:i + 2 + reply[i + 1]]
        i += 2 + reply[i + 1]
    return out


class Server(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.data = Path(self.tmp.name)
        self.app = srv.App(srv.build_parser().parse_args(
            ["--listen", "127.0.0.1", "--data", self.tmp.name, "--dhcp-port", "0", "--tftp-port", "0",
             "--health-port", "0", "--http-port", "0"]))
        self.app.start()

    def tearDown(self):
        self.app.close()
        self.tmp.cleanup()

    def put(self, name, blob):
        (self.data / name).write_bytes(blob)

    def sock(self):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(("127.0.0.1", 0))
        s.settimeout(3)
        self.addCleanup(s.close)
        return s

    def dhcp(self, *args, **kw):
        s = self.sock()
        s.sendto(dhcp_packet(*args, **kw), ("127.0.0.1", self.app.ports["dhcp"]))
        s.settimeout(0.7)
        try:
            return s.recv(2000)
        except socket.timeout:
            return None

    def tftp(self, name=srv.BOOT_NAME, blksize=1468, window=1, abort_after_oack=False, drop=(), tsize=True):
        """Client TFTP ; drop = numeros de paquets DATA recus qu'on ignore une fois (pertes)."""
        s, server = self.sock(), ("127.0.0.1", self.app.ports["tftp"])
        rrq = b"\0\1" + name.encode() + b"\0octet\0"
        opts = {}
        if blksize:
            opts["blksize"] = blksize
        if tsize:
            opts["tsize"] = 0
        if window > 1:
            opts["windowsize"] = window
        rrq += b"".join(f"{k}\0{v}\0".encode() for k, v in opts.items())
        s.sendto(rrq, server)
        size, expected, out, received, in_window = blksize or 512, 1, bytearray(), 0, 0
        drop = set(drop)
        ack = lambda n: s.sendto(struct.pack("!HH", 4, n & 0xFFFF), server)
        while True:
            packet = s.recv(70000)
            op, num = struct.unpack_from("!HH", packet)
            if op == 5:
                return None, {}
            if op == 6:
                parts = packet[2:].split(b"\0")[:-1]
                got = {parts[i].decode(): int(parts[i + 1]) for i in range(0, len(parts), 2)}
                if abort_after_oack:
                    s.sendto(struct.pack("!HH", 5, 8) + b"taille seule\0", server)
                    return b"", got
                size = got.get("blksize", size)
                ack(0)
                continue
            received += 1
            if received in drop:
                continue
            if num != expected & 0xFFFF:
                if window > 1:
                    ack(expected - 1)
                    in_window = 0
                continue
            out += packet[4:]
            expected += 1
            in_window += 1
            last = len(packet) - 4 < size
            if last or in_window == window:
                ack(expected - 1)
                in_window = 0
            if last:
                return bytes(out), {}

    def post(self, path, body):
        url = f"http://127.0.0.1:{self.app.ports['health']}/{path}"
        request = urllib.request.Request(url, json.dumps(body).encode(), {"Content-Type": "application/json"})
        with HTTP.open(request, timeout=3) as r:
            return json.loads(r.read())

    def health(self, ok=True, version="t"):
        self.post("health", {"version": version, "boot_ms": 1234, "ok": ok})

    def settle(self):
        time.sleep(0.2)  # laisser le serveur traiter le dernier ACK

    # -- protocoles

    def test_listen_address_refused(self):
        for ip in ("0.0.0.0", "192.168.1.30", "100.64.1.2", "172.19.32.1", "10.77.0.2", "10.0.0.1"):
            with self.assertRaises(ValueError, msg=ip):
                srv.network_for(ip)
        self.assertEqual(srv.network_for("10.77.0.1")[:2], (24, "10.77.0.2"))
        self.assertEqual(srv.network_for("169.254.59.240")[:2], (16, "169.254.77.2"))

    def test_cable_interface_checks(self):
        self.assertEqual(srv.parse_cable("802.3|0|169.254.59.240\r\n", "c"), "169.254.59.240")
        for line in ("Native 802.11|0|169.254.3.4", "802.3|1|169.254.3.4", "802.3|0|192.168.1.30",
                     "BlueTooth|0|169.254.3.4"):
            with self.assertRaises(ValueError, msg=line):
                srv.parse_cable(line, "c")
        with self.assertRaises(OSError):
            srv.parse_cable("802.3|0|", "c")

    def test_dhcp_link_local_no_gateway_no_dns(self):
        leases = {srv.MACHINE_MAC: "169.254.77.2"}
        dhcp = srv.Dhcp("169.254.59.240", leases, ["1.1.1.1"], 8078)
        reply, _ = dhcp.handle(dhcp_packet(srv.MACHINE_MAC, 1))
        o = options(reply)
        self.assertEqual(reply[16:20], socket.inet_aton("169.254.77.2"))
        self.assertEqual(reply[20:24], socket.inet_aton("169.254.59.240"))
        self.assertEqual(o[1], socket.inet_aton("255.255.0.0"))
        self.assertEqual(o[54], socket.inet_aton("169.254.59.240"))
        self.assertNotIn(3, o)
        self.assertNotIn(6, o)
        routed = options(srv.Dhcp("10.77.0.1", leases, ["1.1.1.1"], 8078).handle(dhcp_packet(srv.MACHINE_MAC, 1))[0])
        self.assertIn(3, routed)
        self.assertIn(6, routed)

    def test_post_requires_json(self):
        url = f"http://127.0.0.1:{self.app.ports['health']}/control"
        with self.assertRaises(urllib.error.HTTPError) as caught:
            HTTP.open(url, data=b'{"action":"rollback"}', timeout=3)
        self.assertEqual(caught.exception.code, 415)

    def test_dhcp_offer_ack_nak(self):
        offer = self.dhcp(srv.MACHINE_MAC, 1, extra=[(97, b"\0" * 17)])
        o = options(offer)
        self.assertEqual(o[53], b"\x02")
        self.assertEqual(offer[16:20], socket.inet_aton("10.77.0.2"))
        self.assertEqual(o[67], b"beretos.efi")
        self.assertEqual(offer[108:119], b"beretos.efi")
        self.assertIn(97, o)
        self.assertNotIn(60, o)
        ack = self.dhcp(srv.MACHINE_MAC, 3, arch=9, extra=[(50, socket.inet_aton("10.77.0.2"))])
        self.assertEqual(options(ack)[53], b"\x05")
        nak = self.dhcp(srv.MACHINE_MAC, 3, extra=[(50, socket.inet_aton("192.168.1.50"))])
        self.assertEqual(options(nak)[53], b"\x06")

    def test_dhcp_http_boot_and_linux_client(self):
        o = options(self.dhcp(srv.MACHINE_MAC, 1, arch=16, vendor=b"HTTPClient:Arch:00016"))
        self.assertEqual(o[60], b"HTTPClient")
        self.assertEqual(o[67], f"http://127.0.0.1:{self.app.ports['http']}/beretos.efi".encode())
        linux = options(self.dhcp(srv.MACHINE_MAC, 1, arch=None, vendor=b"udhcpc 1.36"))
        self.assertNotIn(67, linux)
        self.assertEqual(linux[3], socket.inet_aton("127.0.0.1"))
        bios = options(self.dhcp(srv.MACHINE_MAC, 1, arch=0, vendor=b"PXEClient:Arch:00000"))
        self.assertNotIn(67, bios)

    def test_dhcp_silent_for_others(self):
        self.assertIsNone(self.dhcp("00:11:22:33:44:55", 1))
        other_server = [(54, socket.inet_aton("192.168.1.1"))]
        self.assertIsNone(self.dhcp(srv.MACHINE_MAC, 3, extra=other_server))

    def test_get_root_gives_utc_date(self):
        for method in ("GET", "HEAD"):
            url = f"http://127.0.0.1:{self.app.ports['health']}/"
            with HTTP.open(urllib.request.Request(url, method=method), timeout=3) as r:
                date = r.headers["Date"]
            self.assertTrue(date.endswith(" GMT"), date)
            self.assertLess(abs(parsedate_to_datetime(date).timestamp() - time.time()), 2)

    def test_diagnosis(self):
        def diag(since=0):
            return machine.diagnose(self.app.store.status(), since)

        self.assertTrue(diag().startswith("AUCUNE DEMANDE PXE"), diag())
        self.dhcp(srv.MACHINE_MAC, 1, arch=None, vendor=b"udhcpc")
        self.assertTrue(diag().startswith("AUCUNE DEMANDE PXE"), "un DHCP Linux n'est pas du PXE")
        self.dhcp(srv.MACHINE_MAC, 1)
        self.assertTrue(diag().startswith("DEMANDE PXE RECUE"), diag())
        self.put(srv.BOOT_NAME, fake_efi(b"d"))
        self.tftp()
        self.settle()
        self.assertTrue(diag().startswith("IMAGE SERVIE MAIS SANTE ABSENTE"), diag())
        self.health()
        self.assertEqual(diag(), "demarrage confirme sain")
        self.assertTrue(diag(since=time.time() + 1).startswith("AUCUNE DEMANDE PXE"))

    def test_health_accepts_busybox_content_type(self):
        self.put(srv.BOOT_NAME, fake_efi(b"b"))
        self.tftp()
        self.settle()
        url = f"http://127.0.0.1:{self.app.ports['health']}/health"
        HTTP.open(url, data=b'{"version":"t","boot_ms":1,"ok":true}', timeout=3).close()
        self.assertTrue((self.data / srv.GOOD_NAME).is_file())

    def test_follow_address(self):
        cable = ["169.254.1.1"]
        real = srv.cable_address, srv.socket.gethostbyname_ex, self.app.start, self.app.close, self.app.args.listen
        calls = []
        self.app.args.listen = "auto"
        srv.cable_address = lambda name: cable[0]
        srv.socket.gethostbyname_ex = lambda host: (host, [], [self.app.listen])
        self.app.start = lambda: calls.append(self.app.listen)
        self.app.close = lambda: None
        try:
            self.app.follow_address()
            self.assertEqual(calls, [], "adresse presente : ne rien faire")
            srv.socket.gethostbyname_ex = lambda host: (host, [], [])
            self.app.follow_address()
            self.assertEqual((calls, self.app.machine_ip), (["169.254.1.1"], "169.254.77.2"))
        finally:
            srv.cable_address, srv.socket.gethostbyname_ex, self.app.start, self.app.close, self.app.args.listen = real

    def test_tftp_options_and_window(self):
        blob = fake_efi(b"w", 100_000)
        self.put(srv.BOOT_NAME, blob)
        data, oack = self.tftp(abort_after_oack=True, window=8)
        self.assertEqual(oack, {"blksize": 1468, "tsize": len(blob), "windowsize": 8})
        self.assertIsNone(self.app.store.state["pending"], "la sonde de taille n'est pas un demarrage")
        for kw in ({"window": 8}, {"window": 1, "blksize": None, "tsize": False}, {"window": 4, "blksize": 512}):
            self.app.store.state["pending"] = None
            self.assertEqual(self.tftp(**kw)[0], blob, kw)

    def test_tftp_loss_and_exact_multiple(self):
        blob = fake_efi(b"l", 1468 * 40)
        self.put(srv.BOOT_NAME, blob)
        self.assertEqual(self.tftp(window=8, drop={3, 20, 41})[0], blob)
        self.app.store.state["pending"] = None
        self.assertEqual(self.tftp(window=1, drop={5})[0], blob)

    def test_tftp_block_rollover(self):
        blob = fake_efi(b"r", 512 * 66_000)
        self.put(srv.BOOT_NAME, blob)
        self.assertEqual(self.tftp(blksize=None, tsize=False, window=1)[0], blob)

    def test_tftp_refuses_unknown_and_traversal(self):
        (self.data / "state.json").write_text("{}")
        self.assertEqual(self.tftp("state.json")[0], None)
        self.assertEqual(self.tftp("../machine.py")[0], None)

    def test_http_boot_counts_and_head_does_not(self):
        blob = fake_efi(b"h")
        self.put(srv.BOOT_NAME, blob)
        url = f"http://127.0.0.1:{self.app.ports['http']}/beretos.efi"
        HTTP.open(urllib.request.Request(url, method="HEAD"), timeout=3).close()
        self.assertIsNone(self.app.store.state["pending"])
        self.assertEqual(HTTP.open(url, timeout=3).read(), blob)
        self.settle()
        self.assertEqual(self.app.store.state["pending"]["sha"], srv.sha256(blob))

    # -- bascule de secours

    def confirm_v1(self):
        v1 = fake_efi(b"v1")
        self.put(srv.BOOT_NAME, v1)
        self.assertEqual(self.tftp()[0], v1)
        self.settle()
        self.health()
        self.assertEqual((self.data / srv.GOOD_NAME).read_bytes(), v1)
        return v1

    def test_reboot_before_health_falls_back(self):
        v1 = self.confirm_v1()
        v2 = fake_efi(b"v2")
        self.put(srv.BOOT_NAME, v2)
        self.assertEqual(self.tftp()[0], v2)
        self.settle()
        self.assertEqual(self.tftp()[0], v1)
        self.settle()
        self.health()
        self.assertEqual((self.data / srv.GOOD_NAME).read_bytes(), v1, "la sante de v1 ne confirme pas v2")
        self.assertEqual(self.tftp()[0], v1, "v2 reste ecartee")

    def test_timeout_falls_back_and_late_health_confirms(self):
        v1 = self.confirm_v1()
        v2 = fake_efi(b"v2")
        self.put(srv.BOOT_NAME, v2)
        self.app.store.timeout = 0.3
        self.assertEqual(self.tftp()[0], v2)
        time.sleep(0.6)
        self.app.store.tick()
        self.assertIn(srv.sha256(v2), self.app.store.state["failed"])
        self.assertEqual(self.tftp()[0], v1)
        self.app.store.retry(srv.sha256(v2))
        self.assertEqual(self.tftp()[0], v2)
        time.sleep(0.6)
        self.health()
        self.assertEqual((self.data / srv.GOOD_NAME).read_bytes(), v2)
        self.assertEqual((self.data / srv.PREV_NAME).read_bytes(), v1)

    def test_ok_false_and_invalid_file(self):
        v1 = self.confirm_v1()
        self.put(srv.BOOT_NAME, fake_efi(b"v2"))
        self.tftp()
        self.settle()
        self.health(ok=False)
        self.assertEqual(self.tftp()[0], v1)
        for broken in (b"pas un EFI" * 100, fake_efi(b"v3", 8192)[:5000]):
            self.put(srv.BOOT_NAME, broken)
            self.assertEqual(self.tftp()[0], v1)

    def test_state_survives_restart(self):
        v1 = self.confirm_v1()
        self.put(srv.BOOT_NAME, fake_efi(b"v2"))
        self.tftp()
        self.settle()
        again = srv.Store(self.tmp.name)
        self.assertEqual(again.choose()[0], v1)

    def test_rollback_of_confirmed_image(self):
        v1 = self.confirm_v1()
        v2 = fake_efi(b"v2")
        self.put(srv.BOOT_NAME, v2)
        self.tftp()
        self.settle()
        self.health()
        self.assertTrue(self.post("control", {"action": "rollback"})["message"].startswith("retour arriere"))
        self.assertEqual(self.tftp()[0], v1)

    def test_adopted_image_is_served(self):
        with tempfile.TemporaryDirectory() as d:
            s = srv.Store(d)
            old, new = fake_efi(b"vieille"), fake_efi(b"nouvelle")
            for n in (srv.BOOT_NAME, srv.GOOD_NAME):
                (Path(d) / n).write_bytes(old)
            s = srv.Store(d)
            (Path(d) / srv.PROPOSED_NAME).write_bytes(new)
            s.health({"version": "2", "ok": True})  # demarrage d'essai : pas encore adoptee
            self.assertEqual(s.choose()[0], old)
            s.health({"adoptee": "0" * 64})  # inconnue : rien ne change
            self.assertEqual(s.choose()[0], old)
            s.health({"adoptee": srv.sha256(new)})
            self.assertEqual(s.choose()[::2], (new, "good"))
            self.assertEqual(srv.Store(d).choose()[0], new)
            s.health({"adoptee": srv.sha256(old)})  # retour arriere sur le mini PC
            self.assertEqual(s.choose()[0], old)
            self.assertEqual(s.load(srv.PREV_NAME)[0], new)

    def test_machine_push_checks_hash(self):
        v1 = self.confirm_v1()
        source = self.data / "new.efi"
        source.write_bytes(fake_efi(b"v2"))
        old = machine.DATA, machine.SERVER, machine.HEALTH_PORT
        machine.DATA, machine.SERVER, machine.HEALTH_PORT = self.data, "127.0.0.1", self.app.ports["health"]
        try:
            with self.assertRaises(SystemExit):
                machine.main(["push", "--file", str(source), "--sha256", "0" * 64, "--no-reboot"])
            self.assertEqual((self.data / srv.BOOT_NAME).read_bytes(), v1)
            digest = srv.sha256(source.read_bytes())
            self.assertEqual(machine.main(["push", "--file", str(source), "--sha256", digest, "--no-reboot"]), 0)
            self.assertEqual((self.data / srv.BOOT_NAME).read_bytes(), source.read_bytes())
            self.assertEqual(machine.main(["status"]), 0)
        finally:
            machine.DATA, machine.SERVER, machine.HEALTH_PORT = old


if __name__ == "__main__":
    unittest.main()

# Archives d'essai, dont des hostiles (lance par essai-explorateur-zip.txt).
import io, os, struct, tarfile, zipfile
exec(open("/essai/essai-explorateur.py").read())
T = "/data/Téléchargements/"
def lien(z, name, target):
    i = zipfile.ZipInfo(name); i.create_system = 3; i.external_attr = 0o120777 << 16
    z.writestr(i, target)
def champ(data, name, at, val): # change un champ de l'entree « name » de l'index
    d = bytearray(data); p = 0
    while (p := d.find(b"PK\1\2", p)) >= 0:
        n = struct.unpack_from("<H", d, p + 28)[0]
        if bytes(d[p + 46:p + 46 + n]) == name: d[p + at:p + at + len(val)] = val
        p += 4
    return bytes(d)
b = io.BytesIO()
with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("normal.txt", "bonjour\n" * 100)
    z.writestr("été/café.txt", "crème\n")
    z.writestr("été/profond/très/loin.txt", "loin\n")
    z.writestr("vide/", "")
    z.writestr("cp@.txt", "vieux nom\n")
    for n in ("../evade1.txt", "a/../../evade2.txt", "/tmp/evade3.txt", "C:/evade4.txt", "..\\evade5.txt"):
        i = zipfile.ZipInfo("x"); i.filename = n; z.writestr(i, "evade\n")
    lien(z, "lien", "/data/Documents")
    z.writestr("lien/evade6.txt", "a travers le lien\n")
d = b.getvalue().replace(b"cp@.txt", b"cp\x82.txt")
open(T + "piege.zip", "wb").write(d)
b = io.BytesIO()
with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z: z.writestr("bombe.bin", b"\0" * 5000000)
open(T + "bombe.zip", "wb").write(champ(b.getvalue(), b"bombe.bin", 24, struct.pack("<I", 100)))
b = io.BytesIO()
with zipfile.ZipFile(b, "w") as z: z.writestr("secret.txt", "chut")
open(T + "secret.zip", "wb").write(champ(b.getvalue(), b"secret.txt", 8, b"\1\0"))
open(T + "casse.zip", "wb").write(d[:len(d) // 2])
with tarfile.open(T + "piege.tar.gz", "w:gz") as t:
    def f(name, data=b"evade\n"):
        i = tarfile.TarInfo(name); i.size = len(data); t.addfile(i, io.BytesIO(data))
    f("bon.txt", b"bon\n"); f("../evade_t1.txt")
    i = tarfile.TarInfo("l"); i.type = tarfile.SYMTYPE; i.linkname = "/data/Documents"; t.addfile(i)
    f("l/evade_t2.txt"); f("/data/Documents/evade_t3.txt")
# « atelier » d'essai : le vrai script archive et les vrais outils, avec /data (sans compte 1000 ici).
open("/essai/atelier", "w").write("""#!/bin/sh
mountpoint -q /atelier/data || mount --bind /data /atelier/data
shift
sed 's/^b() {.*/b() { "$@"; }/' /atelier/usr/local/bin/archive > /atelier/essai/archive
exec /usr/sbin/chroot /atelier /usr/bin/env LANG=fr_FR.UTF-8 PATH=/usr/local/bin:/usr/bin:/bin sh /essai/archive "$@"
""")
os.chmod("/essai/atelier", 0o755)
with tarfile.open(T + "bon.tar.gz", "w:gz") as t:
    i = tarfile.TarInfo("dossier été/bon.txt"); i.size = 4; t.addfile(i, io.BytesIO(b"bon\n"))

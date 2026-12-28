# Donnees d'essai de l'Explorateur et de Photos (lance par essai-explorateur*.txt, dans la racine d'essai).
import os, shutil, struct, zlib, sys
def png(p, w, h, c1, c2):
    rows = b""
    for y in range(h):
        k = y / h
        px = bytes(int(a + (b - a) * k) for a, b in zip(c1, c2))
        r = bytearray(px * w)
        for x in range(w):
            if (x - w // 2) ** 2 + (y - h // 2) ** 2 < (min(w, h) // 4) ** 2: r[3 * x:3 * x + 3] = b"\xf0\xe0\x60"
        rows += b"\0" + bytes(r)
    c = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    open(p, "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(rows, 6)) + c(b"IEND", b""))
for d in ("Bureau", "Téléchargements", "Documents", "Images", "captures", "beretos", ".corbeille/files", ".corbeille/info"): os.makedirs("/data/" + d, exist_ok=True)
for d in ("Bureau", "Téléchargements", "Documents", "Images", ".corbeille/files", ".corbeille/info"): # la racine d'essai garde les restes
    for f in os.listdir("/data/" + d):
        p = "/data/%s/%s" % (d, f)
        shutil.rmtree(p) if os.path.isdir(p) and not os.path.islink(p) else os.unlink(p)
for f in ("epingles", "recents"):
    if os.path.exists("/data/beretos/" + f): os.unlink("/data/beretos/" + f)
t = "/data/Téléchargements/"
for f, n in (("Rapport annuel.docx", 48000), ("Budget prévisionnel.xlsx", 12800), ("Présentation équipe.pptx", 2400000), ("Notes été.txt", 120), ("installeur.exe", 5600000), ("Archive 2025.zip", 900000), ("chanson.mp3", 4100000), ("film.mkv", 31000000), ("page.html", 2000), ("photo 10.txt", 4), ("photo 2.txt", 4), ("un nom de fichier vraiment très long pour vérifier que rien ne déborde de la colonne.pdf", 300)):
    open(t + f, "wb").write(b"x" * n if not f.endswith(".txt") else b"bonjour\n" * (n // 8 + 1))
os.makedirs(t + "Projets/Été", exist_ok=True)
open(t + "Projets/Été/liste.txt", "w").write("un\ndeux\n")
os.makedirs(t + "Sauvegardes", exist_ok=True)
os.symlink("Notes été.txt", t + "raccourci.txt")
cols = [((200, 40, 40), (40, 40, 200)), ((30, 140, 60), (220, 220, 60)), ((60, 60, 60), (220, 220, 220)), ((120, 30, 140), (30, 180, 200)), ((230, 120, 20), (90, 20, 20)), ((20, 90, 150), (200, 230, 250))]
for i, (a, b) in enumerate(cols):
    png("/data/Images/Vacances %d.png" % (i + 1), 1280 if i % 2 == 0 else 700, 800 if i % 2 == 0 else 1000, a, b)
open("/data/Images/abîmée.png", "wb").write(b"\x89PNG\r\n\x1a\nrien")
open("/data/beretos/recents", "w").write(t + "Rapport annuel.docx\n" + t + "Notes été.txt\n/data/Images/Vacances 1.png\n")
if len(sys.argv) > 1:
    os.makedirs("/data/Documents/Gros", exist_ok=True)
    for i in range(10000): open("/data/Documents/Gros/fichier %05d.txt" % i, "w").close()

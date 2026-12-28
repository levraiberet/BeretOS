import os, struct, subprocess, zlib
os.chdir(os.path.expanduser("~/beretos/espaces/applis"))
os.makedirs("img", exist_ok=True); os.chdir("img")
def im(*a): subprocess.run(["convert", *a], check=True)
# image a reperes : bandeau rouge en haut, pave bleu a gauche
base = ["-size", "1200x800", "xc:gray60", "-fill", "red", "-draw", "rectangle 0,0 1199,99", "-fill", "blue", "-draw", "rectangle 0,100 199,799"]
im(*base, "01-droite.jpg")
d = open("01-droite.jpg", "rb").read()
def exif(o, le):
    e = "<" if le else ">"
    t = (b"II" if le else b"MM") + struct.pack(e + "HIHHHIHHI", 42, 8, 1, 0x112, 3, 1, o, 0, 0)
    p = b"Exif\0\0" + t
    return b"\xff\xe1" + struct.pack(">H", len(p) + 2) + p
open("02-exif6.jpg", "wb").write(d[:2] + exif(6, True) + d[2:])
open("03-exif8-gros-boutiste.jpg", "wb").write(d[:2] + exif(8, False) + d[2:])
big = b"\xff\xe2\xff\xff" + bytes(65533)
open("04-gros-profil.jpg", "wb").write(d[:2] + big * 40 + d[2:])
im(*base, "-interlace", "Plane", "05-progressif.jpg")
im(*base, "-colorspace", "CMYK", "06-cmjn.jpg")
open("07-tronque.jpg", "wb").write(d[:len(d) // 2])
im(*base, "-interlace", "PNG", "-depth", "16", "PNG48:08-16bits-entrelace.png")
im("-size", "300x300", "xc:none", "-fill", "black", "-draw", "circle 150,150 150,30", "09-transparent.png")
p = open("08-16bits-entrelace.png", "rb").read()
open("10-tronque.png", "wb").write(p[:len(p) // 2])
open("11-faux.png", "wb").write(b"ceci n'est pas une image\n" * 100)
open("12-vide.jpg", "wb").close()
def chunk(t, b): return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
open("13-geant.png", "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 100000, 100000, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(100))) + chunk(b"IEND", b""))
i = d.index(b"\xff\xc0")
open("14-geant.jpg", "wb").write(d[:i + 5] + struct.pack(">HH", 65000, 65000) + d[i + 9:])
im("-size", "8000x6000", "gradient:red-blue", "-quality", "80", "15-48mp.jpg")
def png(n, w, h): open(n, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress((b"\0" + bytes([200, 60, 60]) * w) * h)) + chunk(b"IEND", b""))
png("16-bande.png", 20000, 10); png("17-un-pixel.png", 1, 1)
for f in sorted(os.listdir(".")): print(f, os.path.getsize(f))

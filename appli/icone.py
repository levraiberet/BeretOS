# Fabrique BeretOS.ico depuis beret.png (rendu 256 px de bureau/icones/beret.svg par rsvg-convert).
from PIL import Image
im = Image.open("beret.png").convert("RGBA"); im = im.crop(im.getbbox()); s = max(im.size)
c = Image.new("RGBA", (s, s)); c.paste(im, ((s - im.width) // 2, (s - im.height) // 2))
c.resize((256, 256), Image.LANCZOS).save("BeretOS.ico", sizes=[(n, n) for n in (16, 20, 24, 32, 48, 64, 128, 256)])

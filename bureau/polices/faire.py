"""Fabrique ui.ttf, ui-bold.ttf (Selawik, OFL) et fluent.ttf (Fluent System Icons, MIT). A relancer seulement pour ajouter une icone.
faire.py <dossier avec FluentSystemIcons-Regular.ttf/.json et Selawik_Release.zip> <bureau.h> <sortie>
Dans fluent.ttf, le caractere U+E000+n est l'icone n de l'enumeration Icon de bureau.h."""
import json, re, sys, zipfile
from fontTools import subset
from fontTools.ttLib import TTFont
src, entete, out = sys.argv[1:4]
NOM = dict(START="app_generic", MONITOR="pulse", BOX="cube", LOG="document_text", TERM="window_console", SYSTEM="desktop", POWER="power", RESTART="arrow_clockwise", SEARCH="search", TEMP="temperature",
    NET="desktop_flow", MIN="subtract", MAX="maximize", RESTORE="square_multiple", CLOSE="dismiss", CPU="developer_board", MEM="ram", DISK="hard_drive", LIST="text_bullet_list_ltr", FOLDER="folder", FILE="document",
    EDIT="edit", CALC="calculator", TUNE="settings", BOLT="flash", LEFT="chevron_left", RIGHT="chevron_right", UP="arrow_up", CAMERA="screenshot", CHECK="checkmark", GLOBE="globe", VIM="code_text", CODE="code", APP="window",
    WIFI="wifi_1", SOUND="speaker_2", MUTE="speaker_mute", IMAGE="image", CUT="cut", COPY="copy", PASTE="clipboard_paste", RENAME="rename", TRASH="delete", ADD="add_circle", MOON="weather_moon", BACK="arrow_left",
    FORWARD="arrow_right", LEAF="leaf_two", RESTOREF="arrow_undo", ARCHIVE="folder_zip", DOWN="chevron_down", MORE="more_horizontal",
    PERSON="person", DEVICES="phone_laptop", PAINT="paint_brush", APPS="apps", CLOCK="clock", SHIELD="shield", SYNC="arrow_sync", KEYBOARD="keyboard", INFO="info", GPU="developer_board_lightning", SERVICE="puzzle_piece", FOLD="chevron_up", OPEN="open", WARN="warning", ERROR="error_circle", SELALL="select_all_on", EYE="eye", NEWDIR="folder_add", NEWFILE="document_add", REDO="arrow_redo", SAVE="save", PROPS="wrench", SORT="arrow_sort", PIN="pin", SHARE="share")
noms = re.search(r"enum Icon \{(.*?)\}", open(entete, encoding="utf-8").read(), re.S).group(1)
noms = [x.strip()[2:] for x in noms.split(",") if x.strip()]
j = json.load(open(src + "/FluentSystemIcons-Regular.json"))
f = TTFont(src + "/FluentSystemIcons-Regular.ttf"); cmap = f.getBestCmap()
code = {}
for i, n in enumerate(noms):
    k = [f"ic_fluent_{NOM[n]}_{t}_regular" for t in (20, 24, 16) if f"ic_fluent_{NOM[n]}_{t}_regular" in j]
    assert k, n; code[0xE000 + i] = cmap[j[k[0]]]
for t in f["cmap"].tables: t.cmap = dict(code) if t.isUnicode() and t.format == 4 else {}
f["cmap"].tables = [t for t in f["cmap"].tables if t.cmap]
o = subset.Options(); o.layout_features = []; o.hinting = False; o.name_IDs = [0, 1, 2, 13, 14]
s = subset.Subsetter(o); s.populate(unicodes=list(code)); s.subset(f)
for n in f.getGlyphOrder(): f["hmtx"][n] = (f["hmtx"][n][0], getattr(f["glyf"][n], "xMin", 0)) # Fluent les laisse a 0 : FreeType collerait chaque icone a gauche
f.save(out + "/fluent.ttf")
z = zipfile.ZipFile(src + "/Selawik_Release.zip")
U = list(range(0x20, 0x7f)) + list(range(0xa0, 0x100)) + [0x152, 0x153, 0x178, 0x20ac, 0x2190, 0x2191, 0x2192, 0x2193] + list(range(0x2010, 0x2027))
for a, b in (("selawk.ttf", "ui.ttf"), ("selawksb.ttf", "ui-bold.ttf")):
    f = TTFont(z.open(a)); c = f.getBestCmap(); print(a, "absents :", [hex(u) for u in U if u not in c], "em", f["head"].unitsPerEm, "chasses", {f["hmtx"][c[x]][0] for x in range(0x30, 0x3a)})
    o = subset.Options(); o.layout_features = ["kern"]; o.name_IDs = [0, 1, 2, 13, 14]
    s = subset.Subsetter(o); s.populate(unicodes=U); s.subset(f); f.save(out + "/" + b)
f = TTFont(out + "/fluent.ttf"); g = f.getGlyphSet(); from fontTools.pens.boundsPen import BoundsPen
for n in list(f.getBestCmap().values())[:6]: p = BoundsPen(g); g[n].draw(p); print(n, p.bounds, g[n].width, f["head"].unitsPerEm)

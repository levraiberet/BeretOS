# francais.py <maison> : declare le pack francais a VS Code, pour qu'il soit en francais des le premier lancement.
import glob, json, sys
h = sys.argv[1]
d = sorted(glob.glob(h + "/.vscode/extensions/ms-ceintl.vscode-language-pack-fr-*"))[-1]
p = json.load(open(d + "/package.json", encoding="utf-8"))
t = {x["id"]: d + "/" + x["path"].removeprefix("./") for x in p["contributes"]["localizations"][0]["translations"]}
ext = {"extensionIdentifier": {"id": "ms-ceintl.vscode-language-pack-fr"}, "version": p["version"]}
fr = {"hash": p["version"], "extensions": [ext], "label": "français", "translations": t}
json.dump({"fr": fr}, open(h + "/.config/Code/languagepacks.json", "w", encoding="utf-8"))

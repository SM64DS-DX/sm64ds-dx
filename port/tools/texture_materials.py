#!/usr/bin/env python3
"""Material classes for the game's 3D textures, by content key.

  python -I texture_materials.py OUT.json EXTRACTION_DIR [EXTRACTION_DIR ...]

Each EXTRACTION_DIR holds PNGs of the ROM's model textures, decoded by
texture_tools/bmd_textures.py (paths keep the model's archive path and the
texture's name). A texture's key is the texture pack's: FNV-1a 64 over its
RGBA8 texels, colour zeroed where alpha is 0 -- the same key the port computes
from the texels the game decodes, so the app can find a texture's class
without names. The class comes from the model path and texture name:

  1 shiny   coins, power stars, star keys: gold/gem highlights and a glint
  2 metal   metal, iron, chains, cages, silver
  3 water   water surfaces and falls
  4 ice     ice, glass, crystal
  5 lava    lava, magma, fire
  6 sky     the skyboxes (no effects; the ray tracer ignores them)
  7 light   light shafts (Tiny-Huge Island's mountain, the castle lobby's windows):
            drawn as added light, not a pale sheet

Output: {"version": 1, "classes": {...}, "keys": {"<16 hex>": class}}. The
output is derived from the ROM: write it under build/, never commit it.
"""
import json
import os
import re
import sys

from PIL import Image

CLASSES = {"shiny": 1, "metal": 2, "water": 3, "ice": 4, "lava": 5, "sky": 6, "light": 7}
B = r"(?:^|[/_\-.])"   # a name boundary: these names are snake_case Japanese/English
RULES = [
    ("sky", re.compile(r"/vrbox/")),
    ("light", re.compile(r"/(?:light_al|hikari_cus)\.png$")),
    ("shiny", re.compile(r"/coin/(?!.*number)|coin_(yellow|red|blue)|/star/obj_star|star_body|star_key|power_star|starbox")),
    ("metal", re.compile(B + r"(metal|iron|steel|kinzoku|tetsu|tetu|teppan|kanaami|chain|cage|bolt|silver|gear|haguruma|kusari)")),
    ("water", re.compile(B + r"(water|mizu|wave|nami|taki|sea|umi)(?:$|[/_\-.0-9])")),
    ("ice", re.compile(B + r"(ice|koori|kori|glass|crystal|hyou)(?:$|[/_\-.0-9])")),
    ("lava", re.compile(B + r"(lava|yogan|magma|maguma|fire|honoo)(?:$|[/_\-.0-9])")),
]


def key(path):
    h = 0xCBF29CE484222325
    for r, g, b, a in Image.open(path).convert("RGBA").getdata():
        for v in ((r, g, b, a) if a else (0, 0, 0, 0)):
            h = ((h ^ v) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return "%016x" % h


def classify(rel):
    s = rel.lower()
    if "/number/" in s or "switch" in s or "door" in s:
        return None
    # objects by their model path; the rest by the texture's own name (a
    # level's folder -- fire_land, water_land -- says nothing of each surface)
    name = "/" + os.path.basename(s)
    for cls, rx in RULES:
        if rx.search(s if cls in ("shiny", "metal", "sky") else name):
            return cls
    return None


def main():
    out, dirs = sys.argv[1], sys.argv[2:]
    keys, counts = {}, {}
    for d in dirs:
        for base, _, files in os.walk(d):
            for f in files:
                if not f.endswith(".png"):
                    continue
                rel = os.path.relpath(os.path.join(base, f), d)
                c = classify("/" + rel)
                if not c:
                    continue
                keys[key(os.path.join(base, f))] = CLASSES[c]
                counts.setdefault(c, []).append(rel)
    for c, rels in sorted(counts.items()):
        print("%-6s %4d  e.g. %s" % (c, len(rels), ", ".join(sorted(rels)[:4])))
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "w") as fh:
        json.dump({"version": 1, "classes": CLASSES, "keys": keys}, fh, indent=0)


if __name__ == "__main__":
    main()

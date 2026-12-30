#!/usr/bin/env python3
"""The app's own list of what the game's textures are, for playing without a texture pack.

  python3 -I builtin_materials.py TEXTURE_MATERIALS.json MATERIALS_OVERRIDE.json OUT.inc

The first two are the HD pack's (texture_materials.py's classes, and the pack's corrections and kinds); OUT.inc is
port/game/app/core/pack/builtin_materials.inc, one row a texture: its content key, material class, kind and roughness.
Run it again when either changes. The rows are content keys and this project's own labels: no picture, colour or
other data of the game's. What a part-grass texture's grass part is, the app reads from the player's own picture.
"""
import json
import sys

KINDS = {"grass": "Grass", "hedge": "Hedge", "leaves": "Leaves", "sand": "Sand", "snow": "Snow", "rock": "Rock",
         "gravel": "Rock", "metal": "Metal", "paint": "Paint"}   # (gravel: kelp roots in it as in rock)


def main():
    classes = {k.lower(): int(v) for k, v in json.load(open(sys.argv[1]))["keys"].items()}
    d = json.load(open(sys.argv[2]))
    for k, c in d.get("keys", {}).items():
        classes[k] = int(c)
    for k, w in d.get("water", {}).items():   # the pack's rippled water: water here too, without its ripple maps
        if w.get("style", "none") != "none" and not classes.get(k):
            classes[k] = 3
    kinds = {k: KINDS[v] for k, v in d.get("kind", {}).items() if v in KINDS}
    for k in d.get("no_blades", []):
        if kinds.get(k) == "Grass":
            del kinds[k]
    part = set(d.get("grass_mask", []))
    for k in part:
        kinds.setdefault(k, "None")
    rough = d.get("roughness", {})
    player = set(d.get("player", []))
    with open(sys.argv[3], "w") as f:
        f.write("// What the game's textures are, by content key: made by port/tools/builtin_materials.py, not by hand.\n"
                "// {key, material class (0 none), kind, roughness in hundredths (-1 none), partly grass, a player's own texture}\n")
        n = 0
        for k in sorted(set(kinds) | set(rough) | player | {k for k, c in classes.items() if c}):
            r = round(float(rough[k]) * 100) if k in rough else -1
            f.write("{0x%sull, %d, Kind::%s, %d, %s, %s},\n" % (k, classes.get(k, 0), kinds.get(k, "None"), r, "true" if k in part else "false", "true" if k in player else "false"))
            n += 1
    print("%s: %d textures" % (sys.argv[3], n))


if __name__ == "__main__":
    main()

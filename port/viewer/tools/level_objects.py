#!/usr/bin/env python3
"""List a level's placed objects -- what the game's LoadObjects would spawn.

Walks the LVL_Overlay record (include/LVL_Overlay.h) in the level's overlay:
the level-wide object table and each area's, the standard (category 0, 0x10-byte
StandardEntry) and simple (category 5, 8-byte SimpleEntry) sub-tables. Object
ids go through ov002's sObjToActorIdTable to actor ids, and actor ids through
the arm9 ACTOR_SPAWN_TABLE to the SpawnInfo symbol the decomp has named.

Positions are s16 gameplay units (<< 12 into fx on spawn, as every loader does).

With --scene, also writes what the Metal viewer draws: each placed actor
that has a model in MODELS below, with the files its class loads. That table is
the viewer's stand-in for the actors' own InitResources -- the actor framework
(gate 9) is not hosted yet, so objects are posed by their placement, not run.

Usage:
    python port/viewer/tools/level_objects.py <rom.nds> <overlay> <record-offset>
        [--tsv objects.tsv] [--scene scene.tsv]
"""
import argparse
import pathlib
import re
import struct
import sys

import ndspy.rom

REPO = pathlib.Path(__file__).resolve().parents[3]
OBJ_TO_ACTOR = 0x0210CBF4       # ov002 sObjToActorIdTable (u16[])
SPAWN_TABLE = 0x02090864        # arm9 ACTOR_SPAWN_TABLE (SpawnInfo *[391])
N_ACTORS = 391


# profile -> (model, animation or None, flags). A path is "archive:member" for
# an unpacked NARC (extracted/dsd/archives/) or a plain NitroFS path. Flags:
# "spin" turns the model about Y over time, as coins do.
MODELS = {
    "g_profile_COIN":           ("arc0:data/normal_obj/coin/coin_poly32.bmd", None, "spin"),
    "g_profile_RED_COIN":       ("arc0:data/normal_obj/coin/coin_red_poly32.bmd", None, "spin"),
    "g_profile_TREE":           ("data/normal_obj/tree/bomb_tree.bmd", None, ""),
    "g_profile_KURIBO":         ("data/enemy/kuribo/kuribo_model.bmd", "data/enemy/kuribo/kuribo_walk.bca", ""),
    "g_profile_BOMBHEI":        ("data/enemy/bombhei/bombhei.bmd", "data/enemy/bombhei/bombhei_walk.bca", ""),
    "g_profile_RED_BOMBHEI":    ("data/enemy/bombhei/red_bombhei.bmd", "data/enemy/bombhei/red_wait.bca", ""),
    "g_profile_TATEFUDA":       ("data/normal_obj/obj_tatefuda/obj_tatefuda.bmd", None, ""),
    "g_profile_CANNON_SHUTTER": ("data/normal_obj/obj_cannon_shutter/cannon_shutter.bmd", None, ""),
    "g_profile_PILE":           ("data/normal_obj/obj_pile/pile.bmd", None, ""),
    "g_profile_IRONBALL":       ("ar1:data/enemy/iron_ball/iron_ball.bmd", None, ""),
    "g_profile_YAJIRUSI_R":     ("data/normal_obj/obj_yajirusi_r/yajirusi_r.bmd", None, ""),
    "g_profile_YAJIRUSI_L":     ("data/normal_obj/obj_yajirusi_l/yajirusi_l.bmd", None, ""),
    "g_profile_HATENA_BLOCK":   ("data/normal_obj/obj_hatena_box/hatena_box.bmd", None, ""),
    "g_profile_UPDOWN_LIFT":    ("data/normal_obj/obj_updnlift/obj_updnlift.bmd", None, ""),
    "g_profile_BLOCK_L":        ("data/normal_obj/obj_block/broken_block_l.bmd", None, ""),
    "g_profile_HEART":          ("data/normal_obj/obj_heart/obj_heart.bmd", "data/normal_obj/obj_heart/obj_heart_wait.bca", ""),
    "g_profile_BOMBKING":       ("data/enemy/bombking/bomb_king.bmd", "data/enemy/bombking/bombking_wait1.bca", ""),
    "g_profile_WANWAN2":        ("ar1:data/enemy/wanwan/wanwan.bmd", "ar1:data/enemy/wanwan/wanwan_wait.bca", ""),
    "g_profile_NOKONOKO":       ("data/enemy/nokonoko/nokonoko.bmd", "data/enemy/nokonoko/nokonoko_walk.bca", ""),
    "g_profile_RACE_NOKO":      ("data/enemy/nokonoko/nokonoko.bmd", "data/enemy/nokonoko/nokonoko_wait1.bca", ""),
    "g_profile_RACE_FLAG":      ("data/normal_obj/obj_race_flag/obj_race_flag.bmd",
                                 "data/normal_obj/obj_race_flag/obj_race_flag_wait.bca", ""),
    "g_profile_STARBASE":       ("data/normal_obj/star/star_base.bmd", None, ""),
}


def symbols_by_addr():
    names = {}
    for f in (REPO / "config").rglob("symbols.txt"):
        for line in f.read_text().splitlines():
            m = re.match(r"(\S+) kind:\S+ addr:(0x[0-9a-fA-F]+)", line)
            if m:
                names.setdefault(int(m.group(2), 16), m.group(1))
    return names


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rom")
    ap.add_argument("overlay", type=int)
    ap.add_argument("record", type=lambda s: int(s, 0))
    ap.add_argument("--tsv")
    ap.add_argument("--scene")
    a = ap.parse_args()

    rom = ndspy.rom.NintendoDSRom.fromFile(a.rom)
    ovs = rom.loadArm9Overlays()
    arm9 = rom.loadArm9()
    arm9_bytes = arm9.save(compress=False)
    def arm9_u32(addr):
        return struct.unpack_from("<I", arm9_bytes, addr - arm9.ramAddress)[0]

    o2 = ovs[2]
    def obj_to_actor(i):
        return struct.unpack_from("<H", o2.data, OBJ_TO_ACTOR - o2.ramAddress + i * 2)[0]

    syms = symbols_by_addr()
    def actor_name(actor):
        if actor >= N_ACTORS:
            return f"actor_{actor}"
        info = arm9_u32(SPAWN_TABLE + actor * 4)
        return syms.get(info, f"spawninfo_{info:08x}")

    ov = ovs[a.overlay]
    d, base = ov.data, ov.ramAddress
    rd = lambda fmt, addr: struct.unpack_from(fmt, d, addr - base)
    rec = base + a.record
    clps, objt, model, kcl, _mt, _mp, areas, nareas = rd("<IIHHHHIB", rec)
    tables = [(-1, objt)] + [(i, rd("<I", areas + i * 12)[0]) for i in range(nareas)]

    rows = []
    for area, t in tables:
        if not t:
            continue
        count, ents = rd("<H2xI", t)
        for i in range(count):
            cat, n, sub = rd("<BB2xI", ents + i * 8)
            kind, star = cat & 0x1F, (cat >> 5) & 7
            for k in range(n):
                if kind == 0:
                    raw, x, y, z, rx, ry, rz, param = rd("<Hhhhhhhh", sub + k * 16)
                    obj = raw
                elif kind == 5:
                    raw, x, y, z = rd("<Hhhh", sub + k * 8)
                    obj, param, ry = raw & 0x1FF, raw >> 9, 0
                    if obj == 0x1FF:
                        continue    # minimap-change sentinel, not an actor
                else:
                    continue
                actor = obj_to_actor(obj)
                rows.append((area, star, kind, obj, actor, actor_name(actor), x, y, z, ry, param & 0xFFFF))

    out = open(a.tsv, "w") if a.tsv else sys.stdout
    out.write("area\tstar\tcategory\tobject\tactor\tname\tx\ty\tz\trot_y\tparam\n")
    for r in rows:
        out.write("\t".join(str(v) for v in r) + "\n")
    if a.tsv:
        print(f"{len(rows)} objects -> {a.tsv}", file=sys.stderr)

    if a.scene:
        drawn = 0
        with open(a.scene, "w") as sc:
            sc.write("star\tmodel\tanim\tflags\tx\ty\tz\trot_y\tname\tactor\tparam\tarea\n")
            # The stage KCL's collision properties (LVL_Overlay.clps): the
            # "CLPS" table its triangles' attribute words index -- floor class,
            # surface type, sound, camera. Header (8 bytes) then 8 per entry,
            # written as hex words for the viewer's dBgW_Kc.
            if clps:
                magic, stride, count = rd("<4sHH", clps)
                if magic == b"CLPS" and stride == 8:
                    words = rd(f"<{2 + 2 * count}I", clps)
                    sc.write("#clps\t" + ",".join(f"{w:x}" for w in words) + "\n")
            for area, star, kind, obj, actor, name, x, y, z, ry, param in rows:
                model, anim, flags = MODELS.get(name, ("-", None, ""))
                sc.write(f"{star}\t{model}\t{anim or '-'}\t{flags or '-'}\t{x}\t{y}\t{z}\t{ry}\t{name}"
                         f"\t{actor}\t{param}\t{area}\n")
                drawn += 1
        print(f"{drawn} drawable objects -> {a.scene}", file=sys.stderr)


if __name__ == "__main__":
    main()

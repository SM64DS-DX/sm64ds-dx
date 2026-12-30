#!/usr/bin/env python3
"""The game's ROM data and BSS, in the ROM's own memory layout, as wasm assembly.

romsyms.py emits each data symbol on its own, sized by the gap to the next
name in symbols.txt. For the whole game that is not safe: symbols.txt names
interior labels, so a structure can come out shorter than it is
(OSi_ThreadInfo, 0x54 bytes, came out as 8, and OS_InitThread wrote through it
into its neighbours), and code that runs off one object into the next -- which
the DS tolerates, its layout being fixed -- lands on whatever the host put
there.

So this reproduces the layout: for every module the game needs (arm9, ITCM,
DTCM, each overlay), its data region -- from its first data symbol to the end
of its image -- and its BSS, each as one contiguous section, with every
symbols.txt name a label at its exact offset. Labels are WEAK: a symbol the
host defines (a src/ TU, the HAL) wins, and references resolve to it. Inside
the data, a word is delinked when it points
  * at the start of a function the link defines -> the host function pointer;
  * inside a data symbol (within its extent)     -> that symbol + offset,
otherwise it stays the ROM's number (packed halfwords, colours, ...). A pointer
into another module pulls that module in too.

    python port/tools/rom_layout.py <rom.nds> <out.s> --sigs <game_sigs.json> [--raw SYM]...
"""
import argparse
import bisect
import json
import pathlib
import re
import struct
import sys

import ndspy.rom

REPO = pathlib.Path(__file__).resolve().parents[2]
WASM = {"i32": "i32", "i64": "i64", "f32": "f32", "f64": "f64"}
LABEL_OK = re.compile(r"^[A-Za-z_][\w$.]*$")


def load_symbols():
    out = []
    for f in (REPO / "config").rglob("symbols.txt"):
        m = re.search(r"overlays/(ov\d+)/", str(f))
        module = m.group(1) if m else ("itcm" if "itcm" in str(f) else "dtcm" if "dtcm" in str(f) else "arm9")
        for line in f.read_text().splitlines():
            mm = re.match(r"(\S+) kind:(\S+) addr:(0x[0-9a-fA-F]+)", line)
            if mm:
                out.append((module, mm.group(1), mm.group(2).split("(")[0], int(mm.group(3), 16)))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rom")
    ap.add_argument("out")
    ap.add_argument("--sigs", required=True)
    ap.add_argument("--raw", action="append", default=[], help="tables whose words are never delinked: NAME or NAME:SIZE")
    ap.add_argument("--no-rom-bytes", action="store_true",
                    help="write zeros for the ROM's own bytes (data words, tables, blobs) -- a build to share: "
                         "the game fills them from the player's ROM at start (port/game/rom_fill.cpp), "
                         "guided by the pointer map below")
    ap.add_argument("--verbose-odd", action="store_true", help="report rejected odd-address pointers")
    ap.add_argument("--deny-file", help="names the host's own libraries define (libc's __stdio_exit is a "
                                        "function; the ROM's MSL has data by that name): never a label, never "
                                        "a delink target")
    a = ap.parse_args()

    sigs = json.loads(pathlib.Path(a.sigs).read_text())
    host_funcs = sigs["defined_funcs"]
    host_data = set(sigs["defined_data"])
    called = set(sigs["undefined_funcs"])
    deny = set(pathlib.Path(a.deny_file).read_text().split()) if a.deny_file else set()
    syms = load_symbols()

    # ---- module images: (ram base, bytes, bss size) ---------------------------------
    rom = ndspy.rom.NintendoDSRom.fromFile(a.rom)
    arm9 = rom.loadArm9()
    images = {}
    for sec in arm9.sections:
        base = sec.ramAddress
        mod = "itcm" if base == 0x01FF8000 else "dtcm" if base in (0x027E0000, 0x023C0000) else "arm9"
        if mod == "arm9" and "arm9" in images:
            continue
        images[mod] = (base, bytes(sec.data), getattr(sec, "bssSize", 0) or 0)
    sinit = {}   # overlay -> (start, end) of its static-initializer list
    for n, ov in rom.loadArm9Overlays().items():
        images[f"ov{n:03d}"] = (ov.ramAddress, bytes(ov.data), getattr(ov, "bssSize", 0) or 0)
        if ov.staticInitEnd > ov.staticInitStart:
            sinit[f"ov{n:03d}"] = (ov.staticInitStart, ov.staticInitEnd)

    per_mod = {}
    for module, name, kind, addr in syms:
        per_mod.setdefault(module, []).append((addr, name, kind))
    for v in per_mod.values():
        v.sort()
    mod_addrs = {m: [x[0] for x in v] for m, v in per_mod.items()}
    kind_of = {name: kind for module, name, kind, addr in syms}
    module_of = {}
    for module, name, kind, addr in syms:
        module_of.setdefault(name, module)

    def region(mod):
        base, data, bss = images[mod]
        datas = [x[0] for x in per_mod.get(mod, []) if x[2] in ("data", "bss")]
        lo = (min(datas) if datas else base + len(data)) & ~3
        lo = max(lo, base)
        hi = base + len(data)
        # BSS: the overlay table's size when it has one, else up to the last
        # bss label plus a word
        bss_lo = hi
        bss_hi = bss_lo + bss
        last_bss = [x[0] for x in per_mod.get(mod, []) if x[2] == "bss"]
        if last_bss:
            bss_hi = max(bss_hi, max(last_bss) + 4)
        return lo, hi, (bss_lo + 3) & ~3, (bss_hi + 3) & ~3

    def extent(mod, addr):
        lst, ad = per_mod[mod], mod_addrs[mod]
        i = bisect.bisect_right(ad, addr)
        nxt = lst[i][0] if i < len(lst) else addr + 4
        return max(nxt - addr, 1)

    def find(mod, word):
        """(name, off, module) for a data pointer `word` resolved in `mod`, or None."""
        lst = per_mod.get(mod)
        if not lst:
            return None
        i = bisect.bisect_right(mod_addrs[mod], word) - 1
        if i < 0:
            return None
        addr = lst[i][0]
        # all names at this address; prefer one the host defines
        names = [x for x in lst if x[0] == addr]
        pick = next((x for x in names if x[1] in host_data or x[1] in host_funcs), names[-1])
        off = word - addr
        if off > extent(mod, addr):
            return None
        return pick[1], off, mod, pick[2]

    resident = ("arm9", "itcm", "dtcm", "ov002")

    def is_string(mod, addr):
        base, data, _ = images[mod]
        o = addr - base
        if not (0 <= o < len(data)):
            return False
        end = data.find(b"\0", o, o + 256)
        return end > o + 1 and all(0x20 <= c < 0x7F or c in (9, 10, 13) for c in data[o:end])

    fn_module = {name: module for module, name, kind, addr in syms if kind == "function"}

    def span(mod):
        base, data, bss = images[mod]
        return base, base + len(data) + bss

    def clashes(m1, m2):
        if m1 in resident or m2 in resident or m1 not in images or m2 not in images:
            return False
        a0, a1 = span(m1)
        b0, b1 = span(m2)
        return a0 < b1 and b0 < a1

    def delink(word, self_mod, ptr_neighbour=True):
        """Resolve a ROM word that may be a pointer. Overlays share RAM, so an
        address can name things in several modules; the candidates are
        weighed across all of them (see the ranking at the end), then an
        interior pointer into data -- in the referencing module first."""
        if not (0x01FF8000 <= word < 0x02800000):
            return None, {}
        order = (self_mod,) + resident + tuple(m for m in sorted(images) if m not in resident and m != self_mod)
        exact, interior = [], None
        for rank, m in enumerate(order):
            if m not in per_mod:
                continue
            # an overlay sharing RAM with the pointer's own can never be loaded
            # beside it, so a pointer in one never means the other
            if m != self_mod and clashes(self_mod, m):
                continue
            for w in ((word & ~1, word) if word & 1 else (word,)):
                hit = find(m, w)
                if not hit:
                    continue
                name, off, mod, kind = hit
                group = 0 if m == self_mod else 1 if m in resident else 2
                if kind == "function":
                    if off == 0 and w == word & ~1 and name in host_funcs:
                        exact.append((group, 1, rank, ("fn", name)))
                    continue
                if kind not in ("data", "bss") or not LABEL_OK.match(name) or name in deny or w != word:
                    continue
                # into another overlay's data: real cross-module tables point at
                # aligned objects; an unaligned hit there is byte noise
                if m != self_mod and m not in resident and word & 3:
                    continue
                # an odd address is a string's (BuildInfo's) or byte noise in a
                # table of bytes (camera paths, menu layouts): only a printable,
                # NUL-terminated string there counts as a pointer
                # (a u8 variable's address is one too, but it sits among other
                # pointers: a neighbouring word must look like one)
                if word & 1 and not (is_string(m, word) or
                                     (ptr_neighbour and (kind == "bss" or (off == 0 and extent(m, w) <= 2)))):
                    if a.verbose_odd:
                        print(f"rom_layout: odd {word:#x} -> {name}+{off} ({mod}) rejected", file=sys.stderr)
                    continue
                if off == 0:
                    exact.append((group, 0 if name in host_data else 2, rank, ("data", name, 0, mod)))
                elif interior is None and m in (self_mod,) + resident:
                    interior = ("data", name, off, mod)
        # Exact hits, data or function: the pointer's own module first, then the
        # resident ones, then the other overlays; within a group a host-defined
        # data name, then a host function, then any other data name. (Ranking
        # data above functions across modules turned an actor profile's
        # classInit into another overlay's data label; host-defined first across
        # all modules sent a level's minimap table to another overlay's typeinfo.)
        # A pointer whose targets sit in several overlays that share RAM means
        # whichever one is loaded -- the DS resolves it at run time. The best
        # target per overlay goes to the fixup table FS_StartOverlay applies.
        alts = {}
        for g, k, r, res in sorted(exact, key=lambda x: (x[1], x[2])):
            if g == 2:
                tm = res[3] if res[0] == "data" else fn_module.get(res[1])
                if tm and tm not in alts:
                    alts[tm] = res
        if len(alts) < 2:
            alts = {}
        if exact:
            return min(exact, key=lambda x: (x[0], x[1], x[2]))[3], alts
        return interior, {}

    # ---- which modules ---------------------------------------------------------------
    want = set()
    for name in sigs["undefined_data"]:
        if name in module_of and kind_of.get(name) in ("data", "bss"):
            want.add(module_of[name])
    want &= set(images)
    queue, emitted = sorted(want), set()
    out_sections, fn_decls, warnings, labels_done = [], {}, [], set()
    regions, bss_regions = [], set()
    fixups = []   # (word label, overlay id, target): see delink's alternatives
    # The words dsd's relocs.txt knows as data pointers ("kind:load"), per overlay.
    # Inside an overlay only those are delinked: overlay data is mostly level
    # data -- packed halfword coordinates -- and a pair of them can read as a RAM
    # address that some module names (the pyramid's second object, id 0x108 at
    # x 532, is the word 0x02140108; delinked, the level spawned actor 0x9000).
    # arm9 keeps the value test: its cross-overlay tables (the actor profiles)
    # are pointers relocs.txt does not list.
    ov_relocs = {}
    for f in (REPO / "config" / "arm9" / "overlays").glob("ov*/relocs.txt"):
        got = ov_relocs.setdefault(f.parent.name, set())
        for line in f.read_text().splitlines():
            mm = re.match(r"from:(0x[0-9a-fA-F]+) kind:load", line)
            if mm:
                got.add(int(mm.group(1), 16))

    def not_a_pointer(mod, addr):
        return mod in ov_relocs and addr not in ov_relocs[mod]

    def declare_fn(fn):
        if fn not in fn_decls:
            params, ret = host_funcs[fn].split("->")
            pl = ", ".join(WASM[p] for p in params.split(",") if p)
            fn_decls[fn] = f"\t.functype\t{fn} ({pl}) -> ({WASM.get(ret, '') if ret else ''})"
    ds_lo = {}
    raw_ranges = []
    for r in a.raw:
        # NAME or NAME:SIZE -- a size covers the whole table even when labels the
        # decomp places inside it (code that addresses part of it) would end the
        # symbol's extent early: FX_SinCosTable_'s (sin, cos) pairs read as
        # 0x02xxxxxx wherever cos is 0x200..0x27f, and were delinked there
        r, _, size = r.partition(":")
        if r in module_of:
            m = module_of[r]
            ad = next(x[0] for x in per_mod[m] if x[1] == r)
            raw_ranges.append((m, ad, ad + (int(size, 0) if size else extent(m, ad))))

    # Compressed blobs are never pointers: a data object that starts with an SDK
    # compression header (LZ77 0x10 / LZ 0x11, Huffman 0x24/0x28, RLE 0x30) and a
    # size that fits RAM is raw bytes. Delinking a word of one that happened to
    # look like an address corrupted the boot logo (0x0212ffff in data_020918c4).
    n_blobs = 0
    for m, lst in per_mod.items():
        if m not in images:
            continue
        base, data, _ = images[m]
        for ad, name, kind in lst:
            if kind != "data" or ad & 3 or not (base <= ad < base + len(data) - 4):
                continue
            hdr = int.from_bytes(data[ad - base: ad - base + 4], "little")
            # an embedded particle resource (" APS", SPA 1_01): its header gives
            # its size, labels the decomp placed inside it notwithstanding
            if data[ad - base: ad - base + 4] == b" APS" and ad - base + 0x20 <= len(data):
                psize, tsize = struct.unpack_from("<II", data, ad - base + 0x10)
                raw_ranges.append((m, ad, ad + 0x20 + psize + tsize))
                n_blobs += 1
                continue
            # an embedded NITRO graphics file (NCCG/NCSC/NCCL, RGCN/RLCN/...): a
            # four-letter tag, the 0xFEFF byte-order mark, its size at +8. Tile
            # bytes that look like addresses were delinked (overlay 7's title
            # castle, nine wrong tiles on the file-select screen)
            tag = data[ad - base: ad - base + 4]
            if (len(tag) == 4 and all(0x41 <= c <= 0x5A or c == 0x30 for c in tag)
                    and data[ad - base + 4: ad - base + 6] == b"\xff\xfe" and ad - base + 16 <= len(data)):
                fsize = int.from_bytes(data[ad - base + 8: ad - base + 12], "little")
                if 16 <= fsize <= len(data) - (ad - base):
                    raw_ranges.append((m, ad, ad + fsize))
                    n_blobs += 1
                    continue
            if data[ad - base: ad - base + 4] == b"LZ77":    # the game's own "LZ77"-tagged form
                hdr = int.from_bytes(data[ad - base + 4: ad - base + 8], "little")
            # the size's top byte is zero: a pointer (0x02xxxx10) is not a header
            if (hdr & 0xFF) in (0x10, 0x11, 0x24, 0x28, 0x30) and hdr >> 24 == 0 and (hdr >> 8) >= 16:
                raw_ranges.append((m, ad, ad + extent(m, ad)))
                n_blobs += 1
    print(f"rom_layout: {n_blobs} compressed / embedded-file blobs kept raw", file=sys.stderr)

    def is_raw(mod, addr):
        return any(m == mod and lo <= addr < hi for m, lo, hi in raw_ranges)

    def label_lines(mod, addr, lo_bound, hi_bound):
        lines = []
        for x_addr, name, kind in per_mod.get(mod, []):
            if x_addr != addr or kind not in ("data", "bss") or not LABEL_OK.match(name):
                continue
            if name in host_funcs or name in called or name in labels_done or name in deny:
                continue
            labels_done.add(name)
            size = min(extent(mod, addr), hi_bound - addr)
            lines += [f"\t.weak\t{name}", f"{name}:", f"\t.size\t{name}, {max(size, 1)}"]
        return lines

    ptrmaps = {}
    while queue:
        mod = queue.pop()
        if mod in emitted or mod not in images:
            continue
        emitted.add(mod)
        base, data, bss = images[mod]
        lo, hi, bss_lo, bss_hi = region(mod)
        # FS_StartOverlay (port/game/overlay.cpp) runs the static-initializer
        # list, so the region must hold it
        if mod in sinit:
            lo = min(lo, sinit[mod][0] & ~3)
        ds_lo[mod] = lo
        label_at = {x[0] for x in per_mod.get(mod, []) if x[2] in ("data", "bss")}
        ptrmap = bytearray((hi - lo + 31) // 32)   # a bit per word: 1 where the word is a linked pointer, not ROM bytes
        body = [f"\t.section\t.data.rom_{mod},\"\",@", "\t.p2align\t2", f"__rl_{mod}_d0:\n\t.size\t__rl_{mod}_d0, 0"]
        addr = lo
        while addr < hi:
            # labels inside this word force byte-wise emission
            inner = any((addr + k) in label_at for k in (1, 2, 3))
            body += label_lines(mod, addr, lo, hi)
            chunk = data[addr - base: addr - base + 4].ljust(4, b"\0")
            if inner or addr + 4 > hi:
                for k in range(4):
                    if addr + k >= hi:
                        break
                    if k:
                        body += label_lines(mod, addr + k, lo, hi)
                    body.append(f"\t.byte\t{0 if a.no_rom_bytes else chunk[k]}")
                addr += 4
                continue
            w = int.from_bytes(chunk, "little")
            def ram_word(at):
                if not (base <= at <= base + len(data) - 4):
                    return False
                v = int.from_bytes(data[at - base: at - base + 4], "little")
                return 0x02000000 <= v < 0x02800000
            d, alts = (None, {}) if is_raw(mod, addr) or not_a_pointer(mod, addr) else delink(w, mod, ram_word(addr - 4) or ram_word(addr + 4))
            if alts:
                fx = f".Lfx{len(fixups)}_{mod}"
                body.append(f"{fx}:\n\t.size\t{fx}, 4")
                for tm, res in sorted(alts.items()):
                    ov = int(tm[2:]) if tm.startswith("ov") else -1
                    if res[0] == "fn":
                        declare_fn(res[1])
                        fixups.append((fx, ov, res[1]))
                    else:
                        if res[3] not in emitted:
                            queue.append(res[3])
                        fixups.append((fx, ov, res[1]))
            if d:
                wi = (addr - lo) // 4
                ptrmap[wi >> 3] |= 1 << (wi & 7)
            if d and d[0] == "fn":
                fn = d[1]
                declare_fn(fn)
                body.append(f"\t.int32\t{fn}")
            elif d:
                _, name, off, tmod = d
                if tmod not in emitted:
                    queue.append(tmod)
                body.append(f"\t.int32\t{name}+{off}" if off else f"\t.int32\t{name}")
            else:
                body.append(f"\t.int32\t{0 if a.no_rom_bytes else hex(w)}")
            addr += 4
        body.append(f"__rl_{mod}_d1:\n\t.size\t__rl_{mod}_d1, 0")
        out_sections.append("\n".join(body))
        # a checksum of the ROM's own bytes there (FNV-1a over the words the map leaves to the ROM):
        # the game checks the player's dump against it once filled (a fingerprint, not the bytes)
        hsh = 0x811C9DC5
        for wi in range((hi - lo + 3) // 4):
            if ptrmap[wi >> 3] >> (wi & 7) & 1:
                continue
            at = lo + wi * 4
            for b in data[at - base: at - base + min(4, hi - at)]:
                hsh = ((hsh ^ b) * 0x01000193) & 0xFFFFFFFF
        ptrmaps[mod] = (lo, hi, bytes(ptrmap), hsh)
        regions.append(mod)
        if bss_hi > bss_lo:
            b = [f"\t.section\t.bss.rom_{mod},\"\",@", "\t.p2align\t2", f"__rl_{mod}_b0:\n\t.size\t__rl_{mod}_b0, 0"]
            addr = bss_lo
            stops = sorted({x[0] for x in per_mod.get(mod, []) if x[2] == "bss" and bss_lo <= x[0] < bss_hi})
            for s_addr in stops:
                if s_addr > addr:
                    b.append(f"\t.skip\t{s_addr - addr}")
                    addr = s_addr
                b += label_lines(mod, s_addr, bss_lo, bss_hi)
            if bss_hi > addr:
                b.append(f"\t.skip\t{bss_hi - addr}")
            b.append(f"__rl_{mod}_b1:\n\t.size\t__rl_{mod}_b1, 0")
            out_sections.append("\n".join(b))
            bss_regions.add(mod)

    # Each module's region bounds, for the overlay loader's reset
    # (port/game/overlay.cpp): {overlay id or -1, data lo, hi, bss lo, hi,
    # the data's DS address}.
    table = ["\t.section\t.data.romlayout_table,\"\",@", "\t.p2align\t2",
             "\t.globl\t__romlayout_table", "__romlayout_table:"]
    for mod in regions:
        ov = int(mod[2:]) if mod.startswith("ov") else -1
        b0, b1 = (f"__rl_{mod}_b0", f"__rl_{mod}_b1") if mod in bss_regions else ("0", "0")
        table += [f"\t.int32\t{ov}", f"\t.int32\t__rl_{mod}_d0", f"\t.int32\t__rl_{mod}_d1",
                  f"\t.int32\t{b0}", f"\t.int32\t{b1}", f"\t.int32\t{ds_lo[mod]:#x}"]
    table += ["\t.int32\t-2", "\t.size\t__romlayout_table, " + str(4 * (6 * len(regions) + 1))]
    # The overlay fixups: {word, overlay id, value}, ended by overlay -2.
    fx = ["\t.section\t.data.romlayout_fixups,\"\",@", "\t.p2align\t2",
          "\t.globl\t__romlayout_fixups", "__romlayout_fixups:"]
    for lab, ov, target in fixups:
        fx += [f"\t.int32\t{lab}", f"\t.int32\t{ov}", f"\t.int32\t{target}"]
    fx += ["\t.int32\t0", "\t.int32\t-2", "\t.int32\t0",
           "\t.size\t__romlayout_fixups, " + str(12 * (len(fixups) + 1))]
    # The fill table (port/game/rom_fill.cpp): {module, data lo, data hi, its DS address, pointer map, checksum},
    # module -1 the ARM9's main section, -3 ITCM, -4 DTCM, else the overlay id; ended by module -2.
    # Each word whose map bit is clear is the ROM's own, copied in from the player's ROM at start
    # (with --no-rom-bytes it is written as zero here); a set bit is a pointer the link resolved.
    code_of = lambda m: int(m[2:]) if m.startswith("ov") else {"arm9": -1, "itcm": -3, "dtcm": -4}[m]
    fill = ["\t.section\t.data.romlayout_fill,\"\",@", "\t.p2align\t2", "\t.globl\t__romlayout_fill", "__romlayout_fill:"]
    maps = ["\t.section\t.data.romlayout_ptrmap,\"\",@", "\t.p2align\t2"]
    for mod in regions:
        lo, hi, pm, hsh = ptrmaps[mod]
        fill += [f"\t.int32\t{code_of(mod)}", f"\t.int32\t__rl_{mod}_d0", f"\t.int32\t__rl_{mod}_d1",
                 f"\t.int32\t{lo:#x}", f"\t.int32\t__rl_{mod}_pm", f"\t.int32\t{hsh:#x}"]
        maps.append(f"__rl_{mod}_pm:\n\t.size\t__rl_{mod}_pm, {max(len(pm), 1)}")
        for i in range(0, len(pm), 32):
            maps.append("\t.byte\t" + ",".join(str(b) for b in pm[i:i + 32]))
    fill += ["\t.int32\t-2", "\t.int32\t0", "\t.int32\t0", "\t.int32\t0", "\t.int32\t0", "\t.int32\t0",
             "\t.size\t__romlayout_fill, " + str(4 * (6 * len(regions) + 6))]
    print(f"rom_layout: {len(set(f[0] for f in fixups))} pointers resolved per overlay at load time "
          f"({len(fixups)} fixups)", file=sys.stderr)
    text = ["# GENERATED by port/tools/rom_layout.py from the player's ROM. Not in git." +
            (" Built with --no-rom-bytes: the ROM's own bytes are zeros, filled at start." if a.no_rom_bytes else "")]
    text += sorted(fn_decls.values())
    text += out_sections
    text.append("\n".join(table))
    text.append("\n".join(fx))
    text.append("\n".join(fill))
    text.append("\n".join(maps))
    pathlib.Path(a.out).write_text("\n".join(text) + "\n")
    total = sum(images[m][2] + len(images[m][1]) for m in emitted)
    print(f"rom_layout: {len(emitted)} modules, {len(labels_done)} labels, {len(fn_decls)} functions "
          f"referenced -> {a.out}", file=sys.stderr)
    missing = [n for n in sigs["undefined_data"] if kind_of.get(n) in ("data", "bss") and n not in labels_done
               and n not in host_data]
    for n in missing[:12]:
        print(f"  not laid out: {n} ({module_of.get(n)})", file=sys.stderr)


if __name__ == "__main__":
    main()

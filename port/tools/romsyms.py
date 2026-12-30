#!/usr/bin/env python3
"""Emit ROM data symbols a host slice references, as C, from the player's ROM.

romdata.py carries a hand-picked table list. This is the general form: given
symbol names (from a link log's leftovers), find each in config/**/symbols.txt,
size it by the gap to the next symbol in its module, and emit

  * file-backed data (arm9 main section, or an overlay's file image) as its
    ROM words, with every word that holds the address of a known symbol
    DELINKED into a host address constant (`(u32)&sym + off`), since a DS
    address means nothing on the host;
  * BSS (past the module's file image) as zero storage.

ARM-EABI member pointers and other encodings the delinker cannot see are the
caller's business: such symbols belong in a hand-written HAL file instead.
Names that are not valid C identifiers (C++ statics such as dCc_c::listHead)
are emitted under their mangled spelling via an asm label.

Every symbol is emitted WEAK: once a src/ TU joins a slice and defines the
object for real (with its constructor), that definition wins.

Nintendo bytes stay in the build tree, as with romdata.py.

    python port/tools/romsyms.py <rom.nds> <out.c> <symbol>... [--from-log link.log]
"""
import argparse
import bisect
import pathlib
import re
import subprocess
import sys

import ndspy.rom

REPO = pathlib.Path(__file__).resolve().parents[2]
MAX_SIZE = 0x4000
WHOLE_MAX_SIZE = 0x40000          # whole-game mode: big ROM tables are real
CTYPE = {"i32": "int", "i64": "long long", "f32": "float", "f64": "double"}


def load_symbols():
    """[(module, name, kind, addr)] from every symbols.txt; module = 'arm9' or 'ovNNN'.

    UNALIGNED entries marked `ambiguous` (guesses inside another object, e.g.
    data_ov084_0213020b in the Goomba height table) are returned separately:
    they may be looked up by name, but must not cut a neighbour short.
    """
    out, ambiguous = [], []
    for f in (REPO / "config").rglob("symbols.txt"):
        m = re.search(r"overlays/(ov\d+)/", str(f))
        module = m.group(1) if m else ("itcm" if "itcm" in str(f) else "dtcm" if "dtcm" in str(f) else "arm9")
        for line in f.read_text().splitlines():
            mm = re.match(r"(\S+) kind:(\S+) addr:(0x[0-9a-fA-F]+)", line)
            if mm:
                rec = (module, mm.group(1), mm.group(2), int(mm.group(3), 16))
                bogus = re.search(r"\bambiguous\b", line) and rec[3] % 4
                (ambiguous if bogus else out).append(rec)
    return out, ambiguous


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rom")
    ap.add_argument("out")
    ap.add_argument("symbols", nargs="*")
    ap.add_argument("--from-log", help="take symbols from a link log's 'undefined symbol:' lines")
    ap.add_argument("--skip", action="append", default=[], help="names to leave out (provided elsewhere)")
    ap.add_argument("--raw", action="append", default=[],
                    help="numeric tables whose words must never be delinked (e.g. gArctanTable)")
    ap.add_argument("--show-delinks", action="store_true")
    ap.add_argument("--sigs", help="whole-game mode: port/tools/wasm_sigs.py output. Code pointers into "
                                   "functions the link defines become real host function pointers "
                                   "(declared with their exact signatures); data pointers into ROM "
                                   "symbols the host does not define pull those symbols in too")
    ap.add_argument("--wanted-from-sigs", action="store_true",
                    help="take the symbol list from --sigs' undefined data")
    a = ap.parse_args()
    global MAX_SIZE
    sigs = None
    if a.sigs:
        import json
        sigs = json.loads(pathlib.Path(a.sigs).read_text())
        MAX_SIZE = WHOLE_MAX_SIZE

    wanted = list(a.symbols)
    if sigs is not None and a.wanted_from_sigs:
        wanted += sigs["undefined_data"]
    if a.from_log:
        wanted += re.findall(r"undefined symbol: (\S+)\s*$", pathlib.Path(a.from_log).read_text(), re.M)
    syms, ambiguous = load_symbols()
    named = syms + ambiguous
    names = [s[1] for s in named]
    dem = subprocess.run(["c++filt"], input="\n".join(names), capture_output=True, text=True).stdout.splitlines()
    by_name = {}
    for (module, name, kind, addr), d in zip(named, dem):
        by_name.setdefault(name, (module, name, kind, addr))
        by_name.setdefault(d, (module, name, kind, addr))

    rom = ndspy.rom.NintendoDSRom.fromFile(a.rom)
    arm9 = rom.loadArm9()
    images = {"arm9": (arm9.ramAddress, arm9.sections[0].data)}
    for n, ov in rom.loadArm9Overlays().items():
        images[f"ov{n:03d}"] = (ov.ramAddress, ov.data)

    host_funcs = sigs["defined_funcs"] if sigs else {}
    host_data = set(sigs["defined_data"]) if sigs else set()

    # sorted addresses per module, to size symbols and to delink words
    per_module = {}
    for module, name, kind, addr in syms:
        per_module.setdefault(module, []).append((addr, name, kind))
    for v in per_module.values():
        v.sort()
    all_sorted = sorted((addr, name, module) for module, name, kind, addr in syms)
    all_addrs = [x[0] for x in all_sorted]

    def size_of(module, addr):
        lst = per_module[module]
        i = bisect.bisect_right([x[0] for x in lst], addr)
        nxt = lst[i][0] if i < len(lst) else addr + 4
        return max(4, min(MAX_SIZE, nxt - addr))

    # Overlays share RAM: several modules can own the same address. A word is
    # resolved in the referencing module first, then in the always-resident
    # code (arm9, ITCM/DTCM, ov002 -- the actor runtime), and only then anywhere.
    resident = ("arm9", "itcm", "dtcm", "ov002")
    mod_addrs = {m: [x[0] for x in lst] for m, lst in per_module.items()}

    def lookup(module, word):
        lst = per_module.get(module)
        if not lst:
            return None
        i = bisect.bisect_right(mod_addrs[module], word) - 1
        if i < 0:
            return None
        addr, name, kind = lst[i]
        # several names can share an address: prefer one the host defines, so
        # a ROM pointer reaches the live object rather than a ROM copy of it
        j = i
        while j >= 0 and lst[j][0] == addr:
            if lst[j][1] in host_data or lst[j][1] in host_funcs:
                name = lst[j][1]
                break
            j -= 1
        off = word - addr
        if sigs is not None:
            # whole-game mode: a real pointer lands inside its target (or one
            # past its end); a packed pair of halfwords that merely looks like
            # an address lands far beyond it
            nxt = lst[i + 1][0] if i + 1 < len(lst) else addr + 4
            return (name, off) if off <= nxt - addr else None
        return (name, off) if off <= MAX_SIZE else None

    def delink(word, self_module):
        if not (0x01FF8000 <= word < 0x02400000):
            return None
        if sigs is not None and word & 1:
            # a Thumb code pointer: the function starts at the even address
            hit = delink(word & ~1, self_module)
            if hit and kinds_of(hit[0]).startswith("function") and hit[1] == 0:
                return hit
        for m in (self_module,) + resident:
            hit = lookup(m, word)
            if hit:
                return hit
        i = bisect.bisect_right(all_addrs, word) - 1
        if i < 0:
            return None
        addr, name, module = all_sorted[i]
        off = word - addr
        if sigs is not None:
            # overlays share RAM: the extent comes from the target's own module
            return (name, off) if off <= size_of(module, addr) else None
        return (name, off) if off <= MAX_SIZE else None

    def c_ident(name):
        return re.fullmatch(r"[A-Za-z_]\w*", name) is not None

    def kinds_of(name):
        return kinds.get(name, "")

    fn_decls = {}

    lines = ["/* GENERATED by port/tools/romsyms.py from the player's ROM. Not in git. */",
             "typedef unsigned int u32;", ""]
    externs, bodies, skipped, warnings = set(), [], [], []
    kinds = {name: kind for module, name, kind, addr in named}
    queue = sorted(set(wanted) - set(a.skip))
    done = set()
    while queue:
        want = queue.pop()
        if want in done:
            continue
        done.add(want)
        hit = by_name.get(want)
        if not hit:
            skipped.append(f"{want}: not in config/**/symbols.txt")
            continue
        module, name, kind, addr = hit
        if not kind.startswith("data") and not kind.startswith("bss"):
            skipped.append(f"{want}: {kind}, not data")
            continue
        size = (size_of(module, addr) + 3) & ~3
        label = name if c_ident(name) else f"sym_{addr:08x}"
        asm = "" if c_ident(name) else f' __asm__("{name}")'
        base, image = images.get(module, (None, None))
        if image is None or not (base <= addr < base + len(image)):
            bodies.append(f"u32 {label}[{size // 4}]{asm} __attribute__((aligned(8), weak));   /* {module} BSS, {size:#x} */")
            continue
        off = addr - base
        words = []
        for k in range(size // 4):
            o = off + k * 4
            w = int.from_bytes(image[o:o + 4].ljust(4, b"\0"), "little")
            d = None if (name in a.raw or want in a.raw) else delink(w, module)
            if d and a.show_delinks:
                print(f"  delink {name}+{k * 4:#x}: {w:#010x} -> {d[0]}+{d[1]:#x}", file=sys.stderr)
            if d and kinds.get(d[0], "").startswith("function") and d[1] == 0 and d[0] in host_funcs:
                # a code pointer into a function the link defines: the real
                # host function pointer, declared with its exact signature
                fn = d[0]
                if fn not in fn_decls:
                    params, ret = host_funcs[fn].split("->")
                    pl = ", ".join(CTYPE[x] for x in params.split(",") if x) or "void"
                    fn_decls[fn] = f"fn_{len(fn_decls)}"
                    externs.add(f'extern {CTYPE.get(ret, "void") if ret else "void"} {fn_decls[fn]}({pl}) __asm__("{fn}");')
                words.append(f"(u32)&{fn_decls[fn]}")
                continue
            if d and sigs is not None and not kinds.get(d[0], "").startswith("function"):
                k_ = kinds.get(d[0], "")
                emittable = k_.startswith("data") or k_.startswith("bss")
                if d[0] not in host_data and not emittable:
                    # an asm label or linker symbol nothing will define: not a
                    # pointer the host can reproduce -- keep the number
                    warnings.append(f"{name}+{k * 4:#x}: {w:#010x} -> {d[0]} (undefinable); kept numeric")
                    words.append(f"{w:#x}")
                    continue
                if d[0] not in host_data and d[0] not in done and d[0] not in a.skip:
                    queue.append(d[0])         # a ROM symbol the host lacks: emit it too
            if d and sigs is not None and kinds.get(d[0], "").startswith("function"):
                # whole-game mode: every function is linked, so a word into the
                # MIDDLE of one (or at one the link lacks) is not a code
                # pointer -- packed numbers that look like one. Keep it.
                warnings.append(f"{name}+{k * 4:#x}: {w:#010x} looks like {d[0]}+{d[1]:#x}; kept numeric")
                words.append(f"{w:#x}")
                continue
            if d and kinds.get(d[0], "").startswith("function"):
                # A code address in a raw data table. The decomp's C++ emits the
                # tables that are really callbacks (profiles, vtables, state
                # PMFs); what reaches here is usually a neighbour swallowed by
                # gap-sizing. Null it, loudly, rather than drag that code in.
                warnings.append(f"{name}+{k * 4:#x}: code pointer {d[0]} -> 0")
                words.append("0")
                continue
            if d:
                target, toff = d
                tlabel = target if c_ident(target) else f"sym_{w - toff:08x}"
                if not c_ident(target):
                    externs.add(f'extern char {tlabel}[] __asm__("{target}");')
                else:
                    externs.add(f"extern char {tlabel}[];")
                words.append(f"(u32){tlabel}" + (f" + {toff}" if toff else ""))
            else:
                words.append(f"{w:#x}")
        bodies.append(f"u32 {label}[{size // 4}]{asm} __attribute__((aligned(8), weak)) = {{ {', '.join(words)} }};"
                      f"   /* {module} {addr:#x} */")
    # a symbol defined here is forward-declared with its own type (C needs the
    # declaration before a delinked word uses it); the rest are extern char[]
    defined = {b.split()[1].split("[")[0] for b in bodies}
    for e in sorted(externs):
        label = e.split()[2].split("[")[0]
        lines.append(e.replace("extern char ", "extern u32 ") if label in defined else e)
    lines += [""] + bodies + [""]
    pathlib.Path(a.out).write_text("\n".join(lines))
    print(f"romsyms: {len(bodies)} symbols -> {a.out}", file=sys.stderr)
    for s in skipped:
        print(f"  skipped {s}", file=sys.stderr)
    for w in warnings:
        print(f"  warning {w}", file=sys.stderr)


if __name__ == "__main__":
    main()

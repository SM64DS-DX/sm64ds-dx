#!/usr/bin/env python3
"""Grow a port slice to link closure: read a link log's undefined symbols,
resolve each through tools/srcpath.py, and list the src/ TUs that define them.

    python port/tools/grow_slice.py <link.log> [--deny regex ...] [--have slice.txt ...]

Prints new TU paths (repo-relative) on stdout, and on stderr the symbols that
resolve to no TU (data/BSS for port/tools/romsyms.py, or stubs) and those
whose TU is denied (big subsystems a slice stubs instead of hosting).
"""
import argparse
import pathlib
import re
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import srcpath as SP  # noqa: E402

ASM = re.compile(r"^\s*(?:extern\s+\"C\"\s+)?(?:__)?asm\s", re.MULTILINE)


def demangle_map():
    names = []
    for f in (REPO / "config").rglob("symbols.txt"):
        for line in f.read_text().splitlines():
            m = re.match(r"(\S+) kind:", line)
            if m:
                names.append(m.group(1))
    dem = subprocess.run(["c++filt"], input="\n".join(names), capture_output=True, text=True).stdout.splitlines()
    out = {}
    for n, d in zip(names, dem):
        out.setdefault(d, n)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--deny", action="append", default=[])
    ap.add_argument("--have", action="append", default=[])
    a = ap.parse_args()

    have = set()
    for h in a.have:
        for line in pathlib.Path(h).read_text().splitlines():
            line = line.strip()
            if line and not line.startswith("#"):
                have.add(line)
    undef = sorted(set(re.findall(r"undefined symbol: (.+)", pathlib.Path(a.log).read_text())))
    by_dem = demangle_map()
    deny = [re.compile(d) for d in a.deny]
    new, unresolved, denied = [], [], []
    for u in undef:
        mangled = by_dem.get(u, u)
        try:
            p = SP.path_for(mangled)
        except Exception:
            p = None
        if not p:
            unresolved.append(u)
            continue
        rel = str(pathlib.Path(p).resolve().relative_to(REPO))
        # hand-written ARM (asm void ...) never compiles for a host: the HAL
        # reimplements those, so they are reported, not added
        if ASM.search((REPO / rel).read_text(errors="replace")):
            denied.append(f"{u}  [{rel}: asm]")
            continue
        if any(d.search(rel) for d in deny):
            denied.append(f"{u}  [{rel}]")
            continue
        if rel not in have and rel not in new:
            new.append(rel)
    for n in new:
        print(n)
    print(f"# {len(new)} new TUs, {len(unresolved)} unresolved, {len(denied)} denied", file=sys.stderr)
    for u in unresolved:
        print(f"UNRESOLVED {u}", file=sys.stderr)
    for d in denied:
        print(f"DENIED {d}", file=sys.stderr)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Check a built app carries none of the ROM's own data (port/game/app/package.sh).

Samples distinctive 16-byte windows from the cartridge's ARM9 code file and every ARM9 overlay
(decompressed as the game loads them) -- windows with at least 10 different byte values, so not
runs of zeros, padding or simple counters -- and looks for each in the built executable. A build
made with SM64DS_NO_ROM_BYTES should hold none: its data is filled from the player's dump at start.
Matches that remain come from the decompiled source itself, which the project publishes as its own
work: file names it loads (text -- reported apart, not counted) and the small tables it writes out
(CLPS collision blocks and the like). Measured: a build WITH the ROM's bytes holds about
24% of the windows; one without, 1.4%, nearly all of it those file names, the rest ~0.3% source
tables. More than 0.5% of non-text windows means the ROM's bytes went in.

    python port/tools/check_no_rom_data.py <rom.nds> <executable> [--samples N]
"""
import argparse
import random
import sys

import ndspy.rom


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rom")
    ap.add_argument("exe")
    ap.add_argument("--samples", type=int, default=6000)
    a = ap.parse_args()
    rom = ndspy.rom.NintendoDSRom.fromFile(a.rom)
    blobs = [bytes(s.data) for s in rom.loadArm9().sections]
    blobs += [bytes(ov.data) for ov in rom.loadArm9Overlays().values()]
    exe = open(a.exe, "rb").read()
    rnd = random.Random(64)
    tried = found = text = 0
    hits = []
    while tried < a.samples:
        b = rnd.choice(blobs)
        if len(b) < 64:
            continue
        at = rnd.randrange(0, len(b) - 16) & ~3
        w = b[at:at + 16]
        if len(set(w)) < 10:
            continue
        tried += 1
        if exe.find(w) >= 0:
            if sum(32 <= c < 127 or c == 0 for c in w) >= 14:
                text += 1   # a file name the source loads
                continue
            found += 1
            if len(hits) < 8:
                hits.append(w.hex())
    rate = found / max(tried, 1)
    print(f"check_no_rom_data: of {tried} distinctive 16-byte ROM windows, {text} found as text (file names in the "
          f"source) and {found} otherwise ({rate:.2%}) in {a.exe}")
    for h in hits:
        print("  e.g.", h)
    if rate > 0.005:
        print("check_no_rom_data: too many -- the ROM's data looks to be in the build", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()

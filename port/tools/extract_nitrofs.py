#!/usr/bin/env python3
"""Dump a ROM's NitroFS into extracted/dsd/files/<path>, the layout port/hal/fs.cpp reads.

`dsd extract` produces the same tree; this exists so a host build (macOS, Linux)
can set up assets with only ndspy, without the dsd binary. The catalog paths in
build/assets/files.tsv are the NitroFS paths, so every cataloged file lands where
the HAL looks for it.

Usage:
    python port/tools/extract_nitrofs.py path/to/your-own-sm64ds.nds
"""
import pathlib
import sys

try:
    import ndspy.narc
    import ndspy.rom
except ImportError:
    sys.exit("ndspy not installed. Run: pip install ndspy")

REPO = pathlib.Path(__file__).resolve().parents[2]


def walk(folder, prefix=""):
    """Yield (file_id, path) for every file under a NitroFS folder."""
    for i, name in enumerate(folder.files):
        yield folder.firstID + i, prefix + name
    for name, sub in folder.folders:
        yield from walk(sub, prefix + name + "/")


def main(rom_path: str) -> None:
    rom = ndspy.rom.NintendoDSRom.fromFile(rom_path)
    out = REPO / "extracted" / "dsd" / "files"
    count = 0
    for file_id, rel in walk(rom.filenames):
        dst = out / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(rom.files[file_id])
        count += 1
    print(f"wrote {count} files to {out}")

    # NARC archives (ARCHIVE/*.narc) hold the player's real model and
    # animations, among much else. Unpacked beside the NitroFS tree as
    # extracted/dsd/archives/<archive>/<member path>; hal/fs.cpp can register
    # members under spare file IDs (hal_fs_register_path).
    arch = REPO / "extracted" / "dsd" / "archives"
    members = 0
    for file_id, rel in walk(rom.filenames):
        if not rel.lower().endswith(".narc"):
            continue
        narc = ndspy.narc.NARC(rom.files[file_id])
        stem = pathlib.Path(rel).stem
        index = []
        for mid, mrel in walk(narc.filenames):
            dst = arch / stem / mrel
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(narc.files[mid])
            index.append(f"{mid}\t{mrel}")
            members += 1
        # member index -> path: archive-interior file ids (0x8000 + 0x400 *
        # archive + index, include/private/arm9_archive_table.h) resolve here
        (arch / stem / "members.txt").write_text("\n".join(index) + "\n")
    print(f"wrote {members} archive members to {arch}")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])

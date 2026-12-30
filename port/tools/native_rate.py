#!/usr/bin/env python3
"""Port-only copies of game source files for native 60 (Display -> Frame rate: 60 fps native).

A file converted to run in half steps lives in port/game/native/ at the same path it has under
the repo root (port/game/native/src/...). port/tools/game_sources.py builds the copy instead of
the original -- but only while the original is the one the copy was made from: BASES.json
records each original's sha256, and a change to the original since stops the build, to be
carried into the copy by hand (then `rebase`).

  python3 port/tools/native_rate.py new src/engine/model/d_ext_model.cpp
      copy the original into port/game/native/ and record its base
  python3 port/tools/native_rate.py rebase src/engine/model/d_ext_model.cpp
      record the original's current sha256 (after carrying its change into the copy)
  python3 port/tools/native_rate.py diff src/engine/model/d_ext_model.cpp
      the copy's changes against the original
  python3 port/tools/native_rate.py list
      every copy, and whether its original still matches
"""
import hashlib
import json
import pathlib
import shutil
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parents[2]
NATIVE = REPO / "port/game/native"
BASES = NATIVE / "BASES.json"


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def load():
    return json.loads(BASES.read_text()) if BASES.exists() else {}


def save(bases):
    NATIVE.mkdir(parents=True, exist_ok=True)
    BASES.write_text(json.dumps(dict(sorted(bases.items())), indent=1) + "\n")


def rel_of(arg):
    rel = pathlib.Path(arg)
    if rel.is_absolute():
        rel = rel.relative_to(REPO)
    if not (REPO / rel).is_file():
        sys.exit(f"native_rate: no {rel} in the repo")
    # game_sources.py keys copies by the path under src/'s parent (the repo root)
    return rel


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    cmd = sys.argv[1]
    bases = load()
    if cmd == "list":
        for rel, base in bases.items():
            ok = (REPO / rel).is_file() and sha(REPO / rel) == base
            print(f"{'ok     ' if ok else 'CHANGED'} {rel}")
        return
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    rel = rel_of(sys.argv[2])
    copy = NATIVE / rel
    if cmd == "new":
        if copy.exists():
            sys.exit(f"native_rate: {copy.relative_to(REPO)} already exists")
        copy.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(REPO / rel, copy)
        bases[str(rel)] = sha(REPO / rel)
        save(bases)
        print(f"native_rate: {copy.relative_to(REPO)} made from {rel}")
    elif cmd == "rebase":
        if not copy.exists():
            sys.exit(f"native_rate: no copy of {rel}")
        bases[str(rel)] = sha(REPO / rel)
        save(bases)
        print(f"native_rate: {rel} rebased")
    elif cmd == "diff":
        subprocess.run(["git", "diff", "--no-index", "--", str(REPO / rel), str(copy)])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()

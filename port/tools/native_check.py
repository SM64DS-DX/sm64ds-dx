#!/usr/bin/env python3
"""Check that a port copy (port/game/native/<src path>) still takes the file's port patches the way
game_sources.py applies them: every hostfix_manual.json line exactly once, every hostfix.json
(auto) line at its number or, moved by added lines, clearly nearest it. No build needed.

  python3 port/tools/native_check.py src/game/player/d_a_ply_methods.cpp
"""
import json, pathlib, sys
REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "port/tools"))
import game_sources as gs   # (its patch(), the same rules)
rel = sys.argv[1]
copy = REPO / "port/game/native" / rel
auto = json.loads((REPO / "port/game/hostfix.json").read_text()).get(rel, [])
manual = json.loads((REPO / "port/game/hostfix_manual.json").read_text()).get(rel, [])
import tempfile
with tempfile.TemporaryDirectory() as t:
    out = gs.patch(copy, rel, auto, manual, pathlib.Path(t), native=True)
    print(f"native_check: {rel}: {len(manual)} hand and {len(auto)} auto patches apply ({out.stat().st_size} bytes)")

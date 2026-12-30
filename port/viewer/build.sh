#!/bin/sh
# Build the SM64DS Metal viewer: the wasm32 guest (port/ build), then the
# native host that recompiles it with wasm2c.
#
# Prerequisites (Homebrew): llvm lld wasi-libc wasi-runtimes wabt binaryen cmake ninja
# and, once per ROM, from the repo root with ndspy installed:
#   python tools/unpack.py <eu-rom.nds>
#   python tools/asset_catalog.py generate <eu-rom.nds>
#   python port/tools/extract_nitrofs.py <eu-rom.nds>
#   python port/tools/ntr_manifest.py
#   python port/viewer/tools/level_objects.py <eu-rom.nds> 14 0x2294 \
#          --scene build/viewer/bob_scene.tsv     # Bob-omb Battlefield's objects
set -eu
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO"

# SM64DS_ROM: your EU dump, for the actor runtime's ROM data (port/tools/romsyms.py,
# which needs ndspy -- the venv beside the repo is used when present).
: "${SM64DS_ROM:?set SM64DS_ROM to your EU .nds (the actor runtime reads its data)}"
PYTHON=python3
[ -x "$REPO/../.venv/bin/python" ] && PYTHON="$REPO/../.venv/bin/python"
cmake -S port -B build/port-wasm -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$REPO/port/cmake/wasm32-wasi.cmake" \
      -DSM64DS_ROM="$SM64DS_ROM" -DPython3_EXECUTABLE="$PYTHON"
ninja -C build/port-wasm viewer_guest

cmake -S port/viewer -B build/viewer/host -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DSM64DS_GUEST_WASM="$REPO/build/port-wasm/viewer_guest.wasm"
ninja -C build/viewer/host sm64ds_viewer

[ -f build/viewer/bob_scene.tsv ] || echo "note: no build/viewer/bob_scene.tsv -- level objects off (see header)"
echo
echo "built: build/viewer/host/sm64ds_viewer"
echo "run:   build/viewer/host/sm64ds_viewer"

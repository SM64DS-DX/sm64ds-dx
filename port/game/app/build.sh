#!/bin/sh
# Build the game app: the whole-game wasm32 guest (port/ build), then the native
# macOS host that recompiles it with wasm2c.
#
#   SM64DS_ROM=<your EU .nds> port/game/app/build.sh
#   SM64DS_ROM=<your EU .nds> build/game/app/sm64ds
#
# Prerequisites as for port/viewer/build.sh (Homebrew llvm lld wasi-libc
# wasi-runtimes wabt binaryen cmake ninja; ndspy in the venv beside the repo).
set -eu
REPO=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$REPO"
: "${SM64DS_ROM:?set SM64DS_ROM to your EU .nds}"
PYTHON=$(command -v python3)   # (its full path: CMake looks a bare name up its own way, past a virtual environment)
[ -x "$REPO/../.venv/bin/python" ] && PYTHON="$REPO/../.venv/bin/python"
cmake -S port -B build/port-wasm -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$REPO/port/cmake/wasm32-wasi.cmake" \
      -DSM64DS_ROM="$SM64DS_ROM" -DPython3_EXECUTABLE="$PYTHON"
ninja -C build/port-wasm game_guest

cmake -S port/game/app -B build/game/app -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DSM64DS_GAME_WASM="$REPO/build/port-wasm/game_guest.wasm"
ninja -C build/game/app sm64ds

# the same binary as an app bundle, for Finder / open (and head-tracked
# audio, which macOS grants only to a bundled app): ad-hoc signed
APP=build/game/SM64DS.app
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp build/game/app/sm64ds "$APP/Contents/MacOS/sm64ds"
cp port/game/app/Info.plist "$APP/Contents/Info.plist"
cp port/game/app/platform/apple/AppIcon.icns "$APP/Contents/Resources/AppIcon.icns"
codesign --force --sign - "$APP" >/dev/null 2>&1 || true
echo
echo "built: build/game/app/sm64ds and $APP"
echo "run:   SM64DS_ROM=<rom> build/game/app/sm64ds    or    open $APP"

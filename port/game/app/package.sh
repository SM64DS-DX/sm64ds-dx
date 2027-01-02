#!/bin/sh
# Package the Mac port for unofficial sharing: an app that carries nothing of Nintendo's, and the
# texture pack as its own download.
#
#   SM64DS_ROM=<your EU .nds> port/game/app/package.sh [version]
#
# -> dist/SM64DS-DX-<version>.dmg            the app (ad-hoc signed, Apple silicon), README, Applications link
#    dist/SM64DS-DX-HD-Pack-<version>.zip    the HD Texture Pack (pack.json at its top folder)
#    dist/SM64DS-DX-HD-Voices-<version>.zip  the HD Voice Pack (likewise; built from ../voices/ if it is there)
#
# The ROM is needed to BUILD (the data's layout -- where each word goes, which are pointers -- is
# read from it), but its bytes are left out (SM64DS_NO_ROM_BYTES): the player's own dump fills them
# at start (port/game/rom_fill.cpp). The build checks the result carries none of the ROM's data
# words. The sounds (Pixabay, sounds/CREDITS.md) go inside the app only.
#
# Everything is built and checked in build/package first; the downloads are written to dist/ only once every check
# has passed (an old download of the same version is removed at the start, so a failed run leaves none behind).
# dist/SM64DS-DX-<version>-manifest.txt records the commit, the inputs and each download's SHA-256.
set -eu
REPO=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$REPO"
: "${SM64DS_ROM:?set SM64DS_ROM to your EU .nds (the layout is read from it; its bytes are not shipped)}"
VERSION=${1:-$(date +%Y.%m.%d)}
PYTHON=python3
[ -x "$REPO/../.venv/bin/python" ] && PYTHON="$REPO/../.venv/bin/python"
TEX="$REPO/../textures"
SOUNDS="$REPO/../sounds"
DIST="$REPO/dist"
STAGE="$REPO/build/package"
WABT_LICENSE=$(ls /opt/homebrew/opt/wabt/LICENSE 2>/dev/null || true)
WASI_LIBC=$(ls -d /opt/homebrew/Cellar/wasi-libc/* 2>/dev/null | tail -1)
WASI_RT=$(ls -d /opt/homebrew/Cellar/wasi-runtimes/* 2>/dev/null | tail -1)
MATERIALS="$REPO/build/texture_materials.json"

# 0. before anything: no old downloads of this version, and every input there
mkdir -p "$DIST"
rm -f "$DIST/SM64DS-DX-$VERSION.dmg" "$DIST/SM64DS-DX-HD-Pack-$VERSION.zip" "$DIST/SM64DS-DX-HD-Voices-$VERSION.zip" "$DIST/SM64DS-DX-$VERSION-manifest.txt"
fail() { echo "package: $*" >&2; exit 1; }
[ -n "$WABT_LICENSE" ] || fail "WABT's LICENSE not found (/opt/homebrew/opt/wabt)"
[ -f "$WASI_LIBC/LICENSE-MIT" ] && [ -f "$WASI_RT/LICENSE.TXT" ] || fail "the WASI libc / runtimes licences not found (/opt/homebrew/Cellar/wasi-*)"
for d in rain thunder; do [ -d "$SOUNDS/$d" ] || fail "$SOUNDS/$d missing"; done
[ -d "$TEX/upscaled_4x" ] || fail "$TEX/upscaled_4x missing"
# the materials file (port/tools/texture_materials.py, from the ROM's textures): the one the project build plays with
# (core/pack/materials.cpp) -- it must be there, read as JSON, and hold keys
"$PYTHON" -I - "$MATERIALS" <<'PY' || fail "build/texture_materials.json missing or broken (port/tools/texture_materials.py makes it)"
import json, sys
d = json.load(open(sys.argv[1]))
assert d.get("version") == 1 and len(d.get("keys", {})) > 0
print("package: materials: %d texture keys" % len(d["keys"]))
PY
# the app's own copy of what the textures are (it plays without the pack by it) matches the pack's
"$PYTHON" -I port/tools/builtin_materials.py "$MATERIALS" "$TEX/upscaled_4x/materials_override.json" "$REPO/build/builtin_materials.inc" >/dev/null
cmp -s "$REPO/build/builtin_materials.inc" port/game/app/core/pack/builtin_materials.inc || fail "core/pack/builtin_materials.inc is out of date: run port/tools/builtin_materials.py"

# 1. the game, without the ROM's bytes
cmake -S port -B build/share-wasm -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$REPO/port/cmake/wasm32-wasi.cmake" \
      -DSM64DS_ROM="$SM64DS_ROM" -DPython3_EXECUTABLE="$PYTHON" -DSM64DS_NO_ROM_BYTES=ON
ninja -C build/share-wasm game_guest
cmake -S port/game/app -B build/share-app -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DSM64DS_GAME_WASM="$REPO/build/share-wasm/game_guest.wasm" -DSM64DS_SHARE=ON
ninja -C build/share-app sm64ds
grep -q "Built with --no-rom-bytes" build/share-wasm/game_layout.s || { echo "package: the layout still has the ROM's bytes" >&2; exit 1; }
"$PYTHON" port/tools/check_no_rom_data.py "$SM64DS_ROM" build/share-app/sm64ds

# 2. the app bundle
rm -rf "$STAGE"
APP="$STAGE/dmg/SM64DS DX.app"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources/sounds"
cp build/share-app/sm64ds "$APP/Contents/MacOS/sm64ds"
cp port/game/app/platform/apple/AppIcon.icns "$APP/Contents/Resources/AppIcon.icns"
sed "s|<string>0.1</string>|<string>$VERSION</string>|" port/game/app/Info.plist > "$APP/Contents/Info.plist"
for d in rain thunder; do
    mkdir -p "$APP/Contents/Resources/sounds/$d"
    find "$SOUNDS/$d" -maxdepth 1 -type f ! -name ".*" -exec cp {} "$APP/Contents/Resources/sounds/$d/" \;
done
cp "$SOUNDS/CREDITS.md" "$APP/Contents/Resources/sounds/CREDITS.md"
cp port/game/app/README-dist.txt "$STAGE/dmg/README.txt"
cp port/public/WHATS_IN_IT.md "$STAGE/dmg/What's in it.md"   # (the player's list; port/ENHANCEMENTS.md is the developers')
# the notices and licence texts: beside the app and inside it
LIC="$STAGE/dmg/Licences"
mkdir -p "$LIC"
cp port/game/app/THIRD_PARTY_NOTICES.md "$STAGE/dmg/Third-party notices.md"
cp port/public/LICENSE "$LIC/LICENSE-SM64DS-DX.txt"
cp "$WABT_LICENSE" "$LIC/LICENSE-wabt.txt"
cp "$WASI_LIBC/LICENSE" "$LIC/LICENSE-wasi-libc.txt"
cp "$WASI_LIBC/LICENSE-MIT" "$LIC/LICENSE-wasi-libc-MIT.txt"
cp "$WASI_LIBC/LICENSE-APACHE" "$LIC/LICENSE-wasi-libc-APACHE.txt"
cp "$WASI_LIBC/LICENSE-APACHE-LLVM" "$LIC/LICENSE-wasi-libc-APACHE-LLVM.txt"
cp "$WASI_RT/LICENSE.TXT" "$LIC/LICENSE-llvm-runtimes.txt"
cp -R "$LIC" "$APP/Contents/Resources/Licences"
cp port/game/app/THIRD_PARTY_NOTICES.md "$APP/Contents/Resources/Licences/THIRD_PARTY_NOTICES.md"
ln -s /Applications "$STAGE/dmg/Applications"
codesign --force --deep --sign - "$APP"
# the finished bundle, checked as it ships: signed, named, versioned, its minimum macOS, and the binary inside it free
# of the ROM's data
codesign --verify --deep --strict "$APP" || fail "the app's signature does not verify"
[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleName' "$APP/Contents/Info.plist")" = "SM64DS DX" ] || fail "CFBundleName is not SM64DS DX"
[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$APP/Contents/Info.plist")" = "$VERSION" ] || fail "the version is not $VERSION"
[ "$(/usr/libexec/PlistBuddy -c 'Print :LSMinimumSystemVersion' "$APP/Contents/Info.plist")" = "15.0" ] || fail "LSMinimumSystemVersion is not 15.0"
"$PYTHON" port/tools/check_no_rom_data.py "$SM64DS_ROM" "$APP/Contents/MacOS/sm64ds"

# the newest pack the app tells players of (core/pack/addons.cpp kPackNews) cannot be one that is not out yet
NEWS=$(sed -n 's/^ *{AddonKind::[a-z]*, "\([0-9.]*\)".*/\1/p' port/game/app/core/pack/addons.cpp | sort -t. -k1,1n -k2,2n -k3,3n -k4,4n | tail -1)
[ "$(printf '%s\n%s\n' "$NEWS" "$VERSION" | sort -t. -k1,1n -k2,2n -k3,3n -k4,4n | tail -1)" = "$VERSION" ] || fail "addons.cpp names a pack ($NEWS) newer than this version ($VERSION)"

# 3. the texture pack, as its own download (rollback copies -- *.v<N>, *rollback*, *.bak -- stay out)
PACK="$STAGE/pack/sm64ds-hd"
mkdir -p "$PACK"
cat > "$PACK/pack.json" <<EOF
{
  "format": 1,
  "id": "sm64ds-hd",
  "name": "SM64DS DX HD Texture Pack",
  "version": "$VERSION",
  "author": "justWoody and the SM64DS DX contributors (see CREDITS.md)",
  "game": "Super Mario 64 DS (Europe)",
  "credits": "CREDITS.md"
}
EOF
rsync -a --exclude 'downloaded_orig' --exclude '.*' --exclude '*.v[0-9]*' --exclude '*rollback*' --exclude '*.bak' "$TEX/upscaled_4x/" "$PACK/upscaled_4x/"
for d in ui_tiles_4x_slim ui_tiles_4x_pal ui_font_4x ui_wide sprite_overrides vs_board moving; do rsync -a --exclude '.*' --exclude '*.v[0-9]*' --exclude '*rollback*' --exclude '*.bak' "$TEX/$d/" "$PACK/$d/"; done
cp "$TEX/ui_pad_prompts.json" "$TEX/ui_scoped.json" "$TEX/CREDITS.md" "$TEX/REUSE.md" "$TEX/credits.json" "$PACK/"
# (core/scene/screen_pictures.h, view_pictures.h, round_models.h, mg_figures.cpp, wide_walls.cpp: each read from the pack's top folder)
cp "$TEX/screen_pictures.json" "$TEX/round_models.json" "$TEX/minigame_models.json" "$TEX/wide_walls.json" "$TEX/view_pictures.json" "$PACK/"
cp "$MATERIALS" "$PACK/texture_materials.json"
# Every file these jsons name (ui_scoped's png and emit_png, screen_pictures' png, anything the others name), at the
# same places relative to the pack; then each json read again from the pack and every such path checked there.
# A file path: a string with an extension and no spaces. The game's own files (minigame_models' "data/..." and
# "ARCHIVE/x.narc:data/...", "MG/..." models and animations) come from the player's ROM, not the pack: left out.
"$PYTHON" - "$TEX" "$PACK" <<'PY'
import json, os, re, shutil, sys
tex, pack = sys.argv[1], sys.argv[2]
JSONS = ["ui_scoped.json", "screen_pictures.json", "round_models.json", "minigame_models.json", "wide_walls.json", "view_pictures.json"]
def files(v):
    if isinstance(v, dict):
        for x in v.values(): yield from files(x)
    elif isinstance(v, list):
        for x in v: yield from files(x)
    elif isinstance(v, str) and re.fullmatch(r"\S+\.[A-Za-z0-9]{2,5}", v) and not re.match(r"data/|ARCHIVE/|MG/", v):
        yield v
def named(root):
    out = set()
    for j in JSONS:
        try:
            out |= set(files(json.load(open(os.path.join(root, j)))))
        except (OSError, ValueError) as e:
            sys.exit("package: %s: %s" % (j, e))
    return sorted(out)
missing = []
for f in named(pack):
    src, dst = os.path.join(tex, f), os.path.join(pack, f)
    if not os.path.isfile(src):
        missing.append(f)
        continue
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copyfile(src, dst)
missing = sorted(set(missing) | {f for f in named(pack) if not os.path.isfile(os.path.join(pack, f))})
if missing:
    sys.exit("package: %d file(s) the pack's jsons name are missing, e.g. %s" % (len(missing), ", ".join(missing[:5])))
print("package: the pack's jsons name %d files, all in the pack" % len(named(pack)))
PY
# as small as it goes with every pixel kept: what the game never reads left out, the PNGs packed tighter (needs numpy
# and Pillow; build/png_cache keeps them, so packaging the same art again is quick)
IMGPY="${SM64DS_IMAGE_PYTHON:-$REPO/../.venv-upscale/bin/python3}"
[ -x "$IMGPY" ] || IMGPY="$PYTHON"
"$IMGPY" -I port/tools/pack_slim.py "$PACK" build/png_cache || fail "the texture pack could not be slimmed"
# nothing private or left over in the pack: no hidden files, rollback copies or home/drive paths
"$PYTHON" -I - "$PACK" <<'PY' || fail "the texture pack holds files or paths that must not ship"
import os, re, sys
bad = []
for root, dirs, files in os.walk(sys.argv[1]):
    for f in files:
        p = os.path.join(root, f)
        if f.startswith(".") or re.search(r"\.v\d+|rollback|\.bak$", f): bad.append(p)
        elif f.endswith((".json", ".md", ".txt")) and re.search(r"/Users/|/Volumes/|/home/", open(p, errors="replace").read()): bad.append(p)
for p in bad[:20]: print("  " + p, file=sys.stderr)
sys.exit(1 if bad else 0)
PY

# 4. the voice pack, as its own download (sounds/work/voices_hd/build_pack.py made ../voices/ from the ROM)
VOICES="$REPO/../voices"
if [ -f "$VOICES/voices.json" ]; then
    VP="$STAGE/voicepack/sm64ds-hd-voices"
    mkdir -p "$VP"
    rsync -a --exclude '.*' --exclude '*.v[0-9]*' --exclude '*rollback*' --exclude '*.bak' "$VOICES/" "$VP/"
    sed -i '' -e "s|\"version\": \"[^\"]*\"|\"version\": \"$VERSION\"|" -e "s|\"name\": \"SM64DS HD Voice Pack\"|\"name\": \"SM64DS DX HD Voice Pack\"|" -e "s|\"author\": \"[^\"]*\"|\"author\": \"justWoody and the SM64DS DX contributors (see CREDITS.md)\"|" "$VP/pack.json"
fi

# 5. every check passed: the downloads, and their manifest
hdiutil create -volname "SM64DS DX $VERSION" -srcfolder "$STAGE/dmg" -ov -format UDZO "$DIST/SM64DS-DX-$VERSION.dmg" >/dev/null
(cd "$STAGE/pack" && ditto -c -k --norsrc --noextattr --noqtn --noacl --keepParent sm64ds-hd "$DIST/SM64DS-DX-HD-Pack-$VERSION.zip")
[ -d "$STAGE/voicepack/sm64ds-hd-voices" ] && (cd "$STAGE/voicepack" && ditto -c -k --norsrc --noextattr --noqtn --noacl --keepParent sm64ds-hd-voices "$DIST/SM64DS-DX-HD-Voices-$VERSION.zip")
{
    echo "SM64DS DX $VERSION"
    echo "newest pack the app tells players of: $NEWS (new art this version shows? add a line to addons.cpp kPackNews, and put the pack up first)"
    echo "commit: $(git rev-parse HEAD)$(git diff --quiet HEAD -- port src include 2>/dev/null || echo ' (with uncommitted changes)')"
    echo "built: $(date -u '+%Y-%m-%d %H:%M:%S UTC') on macOS $(sw_vers -productVersion)"
    echo "wasm2c: $(wasm2c --version 2>/dev/null)  wasi-libc: $(basename "$WASI_LIBC")  wasi-runtimes: $(basename "$WASI_RT")"
    echo "materials: $(shasum -a 256 "$MATERIALS" | cut -d' ' -f1)"
    echo "app binary: $(shasum -a 256 "$APP/Contents/MacOS/sm64ds" | cut -d' ' -f1)"
    for f in "$DIST/SM64DS-DX-$VERSION.dmg" "$DIST"/SM64DS-DX-HD-*"-$VERSION.zip"; do [ -f "$f" ] && echo "$(basename "$f"): $(shasum -a 256 "$f" | cut -d' ' -f1)"; done
} > "$DIST/SM64DS-DX-$VERSION-manifest.txt"

echo
ls -la "$DIST/SM64DS-DX-$VERSION.dmg" "$DIST"/SM64DS-DX-HD-*"$VERSION".zip "$DIST/SM64DS-DX-$VERSION-manifest.txt"

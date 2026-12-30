# Texture packs: the format

How to make a texture pack for SM64DS DX, or change an existing one. This describes format 1, the only one so far.

A pack is a folder (or a .zip of one) of ordinary PNG pictures, with JSON files that say which of the game's textures
each picture replaces. The game's own files are never changed. A pack can hold as little as one picture: whatever it
leaves out is drawn with the game's own art.

- [What's in a pack](#whats-in-a-pack)
- [pack.json](#packjson)
- [Fingerprints](#fingerprints)
- [3D textures](#3d-textures)
- [Materials](#materials)
- [2D pictures](#2d-pictures)
- [The smaller files](#the-smaller-files)
- [Finding a texture, and testing](#finding-a-texture-and-testing)
- [Before you share a pack](#before-you-share-a-pack)

## What's in a pack

Only `pack.json` is required.

| File or folder | What it holds |
|---|---|
| `pack.json` | The pack's name, version and author |
| `upscaled_4x/` | The 3D textures: `manifest.json`, the pictures, and their material maps |
| `upscaled_4x/materials_override.json` | What each 3D texture is made of (optional) |
| `texture_materials.json` | Goes with the file above: see [Materials](#materials) |
| `ui_tiles_4x_slim/` | 2D tiles, one picture for each set of colours |
| `ui_tiles_4x_pal/` | 2D tiles that take whatever colours the game is using |
| `ui_scoped.json` | 2D tiles for one place only, and the pictures it names |
| `ui_font_4x/` | The letters used for running text |
| `ui_wide/` | Minigame and menu backdrops painted 16:9 wide |
| `vs_board/`, `sprite_overrides/` | Whole pictures for the VS screens and the map markers |
| `*.json` at the top | A few special cases: see [The smaller files](#the-smaller-files) |
| `CREDITS.md` | Who made what |
| `REUSE.md` | What others may do with the pack. The HD Texture Pack has one; it's a good idea in yours |

The "4x" in the folder names is only a name. 3D textures can be any size; 2D tiles are always four times the DS's.

## pack.json

```json
{
  "format": 1,
  "id": "my-pack",
  "name": "My Pack",
  "version": "1.0",
  "author": "Your name",
  "game": "Super Mario 64 DS (Europe)",
  "credits": "CREDITS.md"
}
```

`id` is the only field the game insists on. It becomes the folder's name, so use letters, digits, `-`, `_` and `.`
only, up to 64 of them, not starting with a full stop. Installing a pack whose id is already installed replaces the
old copy: keep the id the same between versions, and pick a new one for a pack of your own.

In the .zip, `pack.json` is at the top, or inside a single folder at the top. Players install it from the menu:
Add-ons, then Install pack. One texture pack is used at a time.

## Fingerprints

Textures are recognised by what's in them, not by a file name or a place on the cartridge. Each has a key: the FNV-1a
64-bit hash of its pixels at the DS's own size, written as 16 hexadecimal digits. The same picture used in ten levels
has one key, and needs replacing once.

- Pixels are read row by row from the top left, four bytes each: red, green, blue, alpha.
- The DS's 5-bit colours become 8-bit as `(c << 3) | (c >> 2)`.
- A fully clear pixel counts as four zeros, whatever its colour.

2D graphics are keyed the same way, one 8 x 8 tile at a time, with the colours it's drawn in. Colour 0 of the tile's
palette is clear. The tile is taken as it's stored, before the game flips it.

```python
# pip install pillow numpy
import numpy as np
from PIL import Image

def fnv1a64(data):
    k = 0xCBF29CE484222325
    for b in data:
        k = ((k ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return "%016x" % k

def picture_key(png):                     # a 3D texture, or an 8 x 8 tile, at the DS's own size
    px = np.array(Image.open(png).convert("RGBA"))
    px[px[..., 3] == 0] = 0
    return fnv1a64(px.tobytes())

def pattern_key(indices, bpp=4):          # for ui_tiles_4x_pal: the tile's 64 palette numbers, 4 or 8 bits a pixel
    return fnv1a64(bytes([bpp]) + bytes(indices))
```

You don't normally need to work keys out, since the game will write them down for you: see
[Finding a texture](#finding-a-texture-and-testing).

## 3D textures

`upscaled_4x/manifest.json` lists them:

```json
{
  "textures": [
    { "key": "0fd400e704243e59", "file": "grass.png", "src_width": 64, "src_height": 64, "mat": "mat/grass.png" }
  ]
}
```

| Field | |
|---|---|
| `key` | The fingerprint |
| `file` | The picture, relative to `upscaled_4x/` |
| `src_width`, `src_height` | The DS texture's own size. Both must be right, or the picture isn't used |
| `mat` | Its material map, relative to `upscaled_4x/` (optional) |
| `scale`, `sources` | Notes for people and tools; not needed |

The picture:

- An RGBA PNG at a whole multiple of the DS size. 8x is what the HD pack mostly uses.
- Keep the same shapes in the same places. Many textures repeat or are mirrored across a wall, so left must meet right
  and top must meet bottom wherever the original's do.
- Where the DS texture has holes, cut the same holes. Give clear pixels the colour of what's beside them, so no dark
  or white line shows round the edge.

## Materials

These are optional, and only show when the player has the matching effects on.

**A material map** (`mat`) is a second PNG for the same texture, at any size, normally the picture's own. It's data
rather than colour:

| Channel | |
|---|---|
| Red | Height. 128 is flat; higher stands out, lower is pressed in |
| Green | Glow. 0 is none |
| Blue | Shine. 0 is none |
| Alpha | Where the texture's material effect applies. 255 is everywhere |

For a texture listed under `matid` below, alpha is instead a material for each pixel: 32 cloth, 64 skin, 96 leather,
128 metal, 160 hair, 192 plastic, 224 wet or glossy (eyes), and 0 for a plain shine. Use exact values with no
smoothing between them. On these, blue makes the material's own shine weaker (0) or stronger (255).

**`upscaled_4x/materials_override.json`** says what each texture is. Every part is optional, and every key is a
fingerprint:

| Part | |
|---|---|
| `kind` | `"grass"` grows grass, `"hedge"` and `"leaves"` grow or sway, `"sand"` and `"snow"` take footprints, `"metal"` shines. `"paint"` is glossy but not metal. `"rock"`, `"gravel"` and `"sand"` can grow kelp under water. Any other word is a note |
| `roughness` | 0 is a mirror, 1 is matt |
| `keys` | A material class: 1 shiny, 2 metal, 3 water, 4 ice, 5 lava, 6 sky, 7 light, 8 lamp or flame. 0 takes one away |
| `water`, `water_maps` | Rippling water, and the two ripple pictures it uses |
| `grass_mask` | Textures that are partly grass: their material map's alpha says where |
| `no_blades` | Grass that shouldn't grow |
| `matid` | Textures whose material map holds a material for each pixel |
| `player` | The players' own textures |

Two things to know:

- Without this file, the game uses a list of its own, so grass, footprints and shine work in any pack. With it, the
  game's list isn't used at all. Start from the HD pack's file rather than an empty one.
- It's only read when `texture_materials.json` is at the pack's top. Copy the HD pack's, or use `{"keys": {}}`.

## 2D pictures

The DS builds its 2D screens from 8 x 8 tiles. Each one is replaced by a 32 x 32 picture, always the way round the tile
is stored; the game does any flipping. For each tile, the first of these that has it is used:

1. `ui_scoped.json`, art for one place
2. The running-text letters
3. `ui_tiles_4x_slim`, art for one set of colours
4. `ui_tiles_4x_pal`, art that takes the game's colours
5. The DS's own tile

### Tiles by colour: `ui_tiles_4x_slim/`

`index.json` gives each tile's place in one or more 2048 x 2048 sheets, on a 32-pixel grid:

```json
{ "tiles": { "73f99bfe73317124": { "atlas": "atlas_00.png", "x": 64, "y": 32 } } }
```

### Tiles by pattern: `ui_tiles_4x_pal/`

The same layout, for tiles the game draws in several colours or fades. An entry with `"mode": "pal"` is keyed by the
tile's pattern (`pattern_key` above), and its picture holds palette numbers rather than colours:

| Channel | |
|---|---|
| Red | The first palette colour's number |
| Green | The second palette colour's number |
| Blue | The mix between them: 0 is all the first, 255 all the second |
| Alpha | How solid the pixel is |

Fill the clear pixels in with their neighbours' numbers too. An entry without `"mode": "pal"` is an ordinary picture
keyed by colour, as in the other folder.

### One place only: `ui_scoped.json`

Different screens often share a tile, so changing it for one changes them all. An entry here applies in one place:

```json
[
  { "key": "73f99bfe73317124", "tile_addr": "06400040", "pal_addr": "05000200", "png": "art/corner.png" }
]
```

`png` is a 32 x 32 picture, relative to the pack's top. `tile_addr` and `pal_addr` are where the tile and its palette sit
in the DS's video memory, in hexadecimal. An entry can be narrowed further:

| Field | |
|---|---|
| `scene` | One minigame, by its scene number in hexadecimal |
| `lang` | One language: `en`, `fr`, `de`, `it` or `es` |
| `place` | With `scene`, one spot on a minigame's backdrop, by the address of its map entry. Replaces `tile_addr` and `pal_addr` |
| `with` | `[address, pattern]`: only while the tile at that address holds that pattern (FNV-1a 64 of its 32 bytes) |
| `card_cell`, `card_pal`, `card_left` | A tile of a minigame menu card, by row and column. Replaces `tile_addr` and `pal_addr` |
| `png8` | A 64 x 64 version of the picture, for big windows. `png` is still needed |
| `emit`, `emit_tint`, `emit_radius`, `emit_png` | Gives off light when Glowing art is on |

## The smaller files

Most packs won't need these. Each is described in full at the top of the source file named.

| File | What it's for | Described in |
|---|---|---|
| `ui_font_4x/` | Running text: `index.json` and a sheet of letters, in the pattern format above | `core/pack/pack.h` |
| `ui_wide/<scene>_<A or B>_<map address>.png` | A minigame or menu backdrop with 16:9 sides: 768 pixels high, the middle 1024 being the DS screen. The scene is in hex (`186` Loves Me, `5` the minigame menu) | `core/scene/tiles2d.h` |
| `vs_board/` | VS pictures. `course_0.png` to `course_8.png` are the course paintings | `renderer/metal/vs_pictures.mm` |
| `sprite_overrides/` | `map_marker_luigi.png` and `map_marker_wario.png`, 128 x 128 | `renderer/metal/upload.mm` |
| `ui_pad_prompts.json` | Where a tile may have different art when a controller is in use | `core/pack/packs.cpp` |
| `minigame_models.json` | The 3D characters in the minigames | `core/scene/mg_figures.h` |
| `screen_pictures.json` | A picture in place of a texture stretched over the screen | `core/scene/screen_pictures.h` |
| `view_pictures.json` | The views through the castle's doors | `core/scene/view_pictures.h` |
| `round_models.json`, `wide_walls.json` | Wheels drawn round, and walls made longer for widescreen | `core/scene/round_models.h`, `wide_walls.h` |

The source files are in [`port/game/app/`](../game/app).

## Finding a texture, and testing

Started from a terminal, the game can use a pack straight from its folder and write down what it draws. Give full paths,
and make any folder you name first.

| Setting | |
|---|---|
| `SM64DS_PACK_DIR=<folder>` | Use this pack, without installing it. Start the game again to see changes |
| `SM64DS_DUMP_MISSES=<folder>` | Save every 3D texture the pack doesn't have as `<key>.png`, ready to draw over, with a list in `misses.tsv` |
| `SM64DS_TEX_LOG=<file>` | List every 3D texture drawn: key, size, format, whether the pack has it, and the level area |
| `SM64DS_UI_DUMP=<file>` | List every 2D tile drawn |

For example, to collect every 3D texture the pack is missing:

```sh
SM64DS_PACK_DIR="$HOME/my-pack" SM64DS_DUMP_MISSES="$HOME/my-pack-missing" \
  "/Applications/SM64DS DX.app/Contents/MacOS/sm64ds"
```

Each line of the 2D list holds, in order: the frame, the key, 4 or 8 bits a pixel, `tile_addr`, `pal_addr`, whether the
pack has it, the screen (0 is the top one), the tile's 64 palette numbers, and its palette. The list stays empty until
the pack has some 2D art. One entry in `ui_scoped.json` is enough.

The game says in the terminal how many textures and tiles it loaded, and names any picture it can't use.

## Before you share a pack

- Check it in the game, in every place the texture is used.
- Look at repeats and mirrored joins, and at the edges of anything with holes.
- Credit everyone whose work is in it, and check you're allowed to share theirs.
- Don't put anything taken straight from the cartridge in it. Players bring their own copy of the game.
- If it's built on the HD Texture Pack, follow the terms in its `REUSE.md`, and give yours its own `id` and `name`.

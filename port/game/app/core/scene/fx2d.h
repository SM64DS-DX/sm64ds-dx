// The 2D effects: looks and light given to the DS's 2D graphics as the renderer composes them (c2d_*_fx_fs, quad_fs),
// at any scale -- one sprite or a few, a rectangle of the screen, a whole layer, or the whole of a screen's 2D. Portable
// C++: the effect list (JSON), and each frame, per screen, what the shaders read (Fx2DParams: the groups; the local
// mask: each pixel's group in each layer slot). Opt-in: with no effect for a screen it has nothing, and the renderer
// draws as it always did (no new pass, no new picture).
//
// TARGETS -- what an entry applies to, every field it gives narrowing it (none: the whole screen):
//   screen  "top" / "bottom" (either)            scene   a minigame's scene id ("0x172": Bob-omb sorting; any;
//                                                        "game": no minigame -- play, VS, the menus)
//                                                        "minigame": any minigame)
//   layers  ["bg0".."bg3", "obj", "ds"] (all)    -- "obj": the sprites; "ds": the DS's own picture, where the packs
//                                                   have no art for any layer (and the backdrop)
//   rect    [x, y, w, h] in DS pixels            -- a region; with layers, only those layers inside it (the mask)
//   oam     n or [first, last]                   -- sprites: those OAM entries (this screen's engine)
//   tiles   n or [first, last]                   -- sprites whose OAM tile number (attribute 2's) is in that range
//   pal     n                                    -- sprites in that OBJ palette (16-colour sprites)
//   affine  true / false                         -- only sprites drawn rotated / scaled, or only plain ones
//           (SM64DS_FX2D_TRACE=<frame> or <a>-<b> lists the OAM entries on each screen that frame: place, size, tile, palette;
//            the sprite filters pick OAM entries, a pixel is in if it is one of theirs -- a minigame figure in 3D if
//            one of its sprites is)
//   chroma  0-1                                  -- a mask: only pixels whose DS colour is at least that saturated
//                                                   (a panel's coloured lamps in a grey rect; not brightness)
//   hud     "stars" / "power"                    -- sprites: the course HUD's star counter / POWER meter, wherever the
//                                                   game draws them (the sprites dMeter_c drew, HiresPresent::hud_group)
// Its SCOPE follows: oam/tiles/pal a sprite (or group of sprites); rect a region; layers alone a layer; none the scene.
//
// LOOKS -- "exposure" (stops), "saturation" (1 as is), then "tint" [r, g, b] (a linear colour filter), in that order,
// graded in linear light in the
// draw itself, each layer's art before the game's own blends and fades, so it is clipped to its target exactly.
// LIGHT -- "bloom" (intensity: a multiple of the target's own linear colour), "bloom_tint" [r, g, b], "radius" (DS
// pixels, ~where the halo fades out): the target writes its light into one shared emissive buffer a screen (a layer
// drawn over it hides it there, as it hides its colour); the buffer is blurred once at a reduced size and its halo
// added over the screen's 2D in linear light -- so the light spills past the target, the target itself stays sharp.
// Not brightness: only marked targets glow (a white HUD does not). One radius a screen: the largest of its blooms.
// "keep": the target stays sharp -- the scene's looks pass it by and no halo lands on it (HUD text, cursors).
// "override": the target's own looks only (the scene's and its layer's left out there).
// SHADOW -- "shadow" (opacity 0-1), "shadow_offset" [x, y] (DS pixels, default [0.75, 0.75]: down and right),
// "shadow_radius" (DS pixels, ~where its soft edge ends; default 1): the target casts a soft drop shadow on what lies
// under it (the layers beneath and the 3D), never on itself -- the target stays sharp. One offset and softness a
// screen (the last shadow entry's offset, the largest radius): one blur. HUD shadows (Display -> HUD shadows) are this.
//
// DRIVE -- "drive": what turns the entry on and how strongly (its looks and light scaled by 0-1; at 0 it is not there):
// "star_get" -- the star count went up: up over "rise" seconds (default 0.08), out over "fall" (0.5); "low_health" -- the
// POWER meter shows "low" wedges or fewer (default 2, not 0): a pulse every "period" seconds (1), gone over 0.15 s once
// health is back. Game time (HiresPresent::hud_time), from the frame the state changes. Test runs: SM64DS_FX2D_STAR=<frame>
// (as if a new star showed then), SM64DS_DIE=lives,health@frame (game_rt: health 0x200 two wedges).
//
// ORDER -- at a pixel of one layer, the groups that apply are the scene's, then the layer's, then the pixel's own (a
// region's or a sprite's); each grades on top of the one before (narrow over broad); their blooms add. A pixel has one
// own group: sprite entries over region entries, and within each, the later entry in the list over the earlier. Of
// two scene (or two layer) entries the later wins. override / keep cut the broader ones as above.
//
// To come (the same targets and order): a masked ripple or distortion (a per-group offset read in c2d_layer_fx_fs, the
// local mask its clip), a layer blur (the layer drawn alone into a picture and blurred like the bloom), dithering of the
// final picture (quad_fs's last step) -- see port/docs/FX2D.md.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "core/ds.h"
#include "core/scene/hires.h"
#include "renderer/shader_types.h"

namespace json { struct Value; }

namespace scene {

struct FigureFrame;

constexpr uint32_t kFxGame = 0xFFFFFFFFu;   // Fx2DTarget::scene: "game" (no minigame)
constexpr uint32_t kFxMinigame = 0xFFFFFFFEu;   // ... "minigame" (any of them)
constexpr int kFxSlices = 10;   // the local mask's slices: layer slots 0-8 (tiles2d's) and 9, the DS's own picture

struct Fx2DTarget {
    int screen = -1;               // 0 top, 1 bottom, -1 either
    uint32_t scene = 0;            // a minigame's scene id (0x168...), 0 any, kFxGame no minigame, kFxMinigame any minigame
    uint32_t layers = 0;           // bit 0-3 BG0-3, 4 the sprites, 5 the DS's own picture; 0 all
    bool rect = false;
    int x = 0, y = 0, w = 0, h = 0;   // DS pixels
    int oam_lo = -1, oam_hi = -1;  // OAM entries
    int tile_lo = -1, tile_hi = -1;   // OAM tile numbers (attribute 2's character name)
    int pal = -1;                  // OBJ palette number (16-colour sprites)
    int affine = -1;               // 1 only sprites the DS draws rotated / scaled (attribute 0 bit 8), 0 only plain ones
    float chroma = 0;              // (a mask) only pixels whose DS colour is at least this saturated (0-1; 0 all)
    uint64_t sublevels = 0;        // the stages it is for (bit n: gCurrentSublevel n -- 10 Cool, Cool Mountain, 19 Snowman's
                                   // Land); 0 any
    uint32_t hud = 0;              // the HUD's groups: 1 the star counter, 2 the POWER meter, 3 the coin counter, 4 the
                                   // lives (HiresPresent::hud_group)
    bool sprite() const { return oam_lo >= 0 || tile_lo >= 0 || pal >= 0 || affine >= 0 || hud != 0; }
    bool local() const { return sprite() || rect; }
};

struct Fx2DEffect {
    std::string name;
    Fx2DTarget t;
    bool grade = false;
    float tint[3] = {1, 1, 1}, exposure = 0, saturation = 1;
    float bloom = 0, bloom_tint[3] = {1, 1, 1}, radius = 6;
    float shadow = 0, shadow_offset[2] = {0.75f, 0.75f}, shadow_radius = 1;
    bool keep = false, override_ = false;
    // the 3D's look on this screen (world_*: the 3D picture under the 2D -- blurred by world_blur DS pixels, graded)
    bool world = false;
    float world_blur = 0, world_saturation = 1, world_exposure = 0;
    float world_edge[3] = {0, 0, 0}, world_edge_amount = 0;   // a colour filter toward the 3D's edges (a vignette), how much at the corners
    // a glow from the 3D's bright parts (a bloom): world_glow how much (its light, tinted world_glow_tint, added), from
    // brightness world_glow_from (0-1) up, world_glow_radius DS pixels soft
    float world_glow = 0, world_glow_tint[3] = {1, 1, 1}, world_glow_from = 0.4f, world_glow_radius = 8;
    // a frost in its corners (the snow courses): world_frost how much at the very corner (the 3D there softened
    // world_frost_radius DS pixels and filtered toward world_frost_tint), its inner edge gently uneven
    float world_frost = 0, world_frost_tint[3] = {0.9f, 0.96f, 1.0f}, world_frost_radius = 3;
    // the message box on this screen (box_*: while it shows, HiresPresent::text_box): the 3D seen through it blurred
    // box_frost DS pixels; a soft shadow round it, box_shadow dark at most, box_shadow_radius soft, moved box_shadow_offset
    bool box = false;
    float box_frost = 0, box_shadow = 0, box_shadow_radius = 4, box_shadow_offset[2] = {1, 1.5f};
    enum Drive { always, star_get, low_health, paused, hit, text_box, power_up, count_up, got } drive = always;
    int count = 0;                 // count_up: the count it follows (1 stars, 3 coins, 4 lives: as the HUD groups)
    int every = 1;                 // ... a full flash when it passes a multiple of this; smaller rises `small` of one
    float small = 1;
    uint32_t power = 0;            // power_up: the power-ups it is for (HiresPresent::power bits; 0 any)
    float rise = 0.08f, fall = 0.5f, period = 1.0f;
    int low = 2;
    // (the drive's own state, game time: kept by fx2d_frame)
    mutable float d_last = -1, d_t0 = -1, d_off = -1, d_s = 0, d_hold = 0, d_seen = -1;
    mutable int d_stars = -1;
};

struct Fx2DSet {
    std::vector<Fx2DEffect> list;
    std::string source;            // (where it came from, for the log)
    bool art = false;              // the art's own light (ArtEmitTable) is drawn too (Display -> Glowing art)
    bool empty() const { return list.empty() && !art; }
};

// ART-AUTHORED EMISSION -- light the art itself marks (Display -> Glowing art): a textures/ui_scoped.json tile entry
// (key, tile_addr, pal_addr, scene?) may carry
//   "emit"         its light: a multiple of the art's own linear colour, as an entry's "bloom" (0-8)
//   "emit_tint"    [r, g, b] (default [1, 1, 1])
//   "emit_radius"  the halo's reach, DS pixels (default 6; one radius a screen: the largest)
//   "emit_png"     a 32 x 32 mask beside the art (relative to textures/): white (and opaque) where the art gives light,
//                  black or clear where it does not -- taken per DS texel (its 4 x 4 block half lit or more); none: the
//                  whole tile
// so the light is keyed exactly as the art is (that tile, at that address, in that palette, in that minigame) and shows
// wherever and whenever that art is drawn. Each pixel's art is found from the frame's tile references (the stored texel:
// flips applied), the mask at the DS's texel; the light itself is the hi-res art's colour (c2d_*_fx_fs), blurred and
// added as any entry's bloom. An effect list's own entry for the pixel wins over it. Up to 15 groups a screen with the
// effects (art lights of one emit, tint and radius share one).
struct ArtEmit { float emit[3] = {0, 0, 0}; float radius = 6; uint64_t mask = ~0ull; };   // mask: bit (y << 3 | x) per texel
struct ArtEmitTable {
    std::unordered_map<uint64_t, uint16_t> by_key;   // ui_scoped_key (with its scene, or none) -> 1 + its index in list
    std::vector<ArtEmit> list;
    uint64_t scenes = 0;           // the minigame scenes with entries (bit scene - 0x168)
    bool any_scene = false;        // entries for any place (no scene)
    bool empty() const { return list.empty(); }
    void clear() { by_key.clear(); list.clear(); scenes = 0; any_scene = false; }
};

// an effect list from JSON ({"effects": [...]} or a bare array); false: not one (errors to stderr)
bool fx2d_parse(const json::Value &v, Fx2DSet &out);
bool fx2d_parse_text(const char *text, Fx2DSet &out);
// Debug -> 2D effects: the demos (1 local, 2 scene, 3 both: Bob-omb sorting's), 4 the file (SM64DS_FX2D, else
// textures/fx2d.json); hud: bit 0 the HUD's drop shadow (Display -> HUD shadows), bit 1 its highlights (Display -> HUD
// highlights: the star glow, the low-health pulse), bit 2 the pause's softened world (Display -> Pause blur), bit 3 the hit flash (Display -> Hit flash), bit 4
// the message box's frost and shadow (Display -> Text box shadow), bit 5 the power-up edge tint (Display -> Power-up
// tint), bit 6 the coin pop and 1-up flash (Display -> Coin and 1-up flashes), bit 7 the star/key warm bloom (Display ->
// Star glow), bit 8 the snow courses' frost (Display -> Frost corners), bit 9 the minigames' (Display -> Minigame effects)
// added first; bit 10 the art's own light (Display -> Glowing art: Fx2DSet::art). The set for them (empty: off). Read once per choice
const Fx2DSet &fx2d_set_for(int choice, int hud, const std::string &pack_dir);

// one screen's effects this frame (fx2d_frame)
struct Fx2DFrame {
    Fx2DParams params{};
    bool on = false;               // any group applies on this screen
    bool local = false;            // the local mask is used (params.flags 1; mask filled)
    bool bloom = false;            // the emissive buffer is drawn (params.flags 2)
    float radius = 0;              // the bloom's radius, DS pixels
    bool shadow = false;           // a drop shadow is cast (the keep mask's g, blurred)
    float shadow_off[2] = {0, 0}, shadow_radius = 0;   // its offset and softness, DS pixels
    // the 3D under this screen's 2D (world_* entries, each scaled by its drive; the strongest blur, the product of
    // the grades): its blur in DS pixels and how much of it (0-1), its saturation and exposure (stops)
    float world_blur = 0, world_mix = 0, world_sat = 1, world_exp = 0;
    float world_edge[3] = {0, 0, 0}, world_edge_amount = 0;   // the strongest edge colour (scaled by its drive)
    float world_glow = 0, world_glow_tint[3] = {1, 1, 1}, world_glow_from = 0.4f, world_glow_radius = 0;   // the strongest glow
    float world_frost = 0, world_frost_tint[3] = {1, 1, 1}, world_frost_radius = 0;   // the strongest corner frost
    // the message box (box_* entries) when it shows on this screen: its window (DS pixels: left, top, right, bottom --
    // right and bottom past it), the 3D through it blurred box_frost DS pixels (box_mix of it), its shadow
    bool box = false;
    float box_rect[4] = {0, 0, 0, 0}, box_frost = 0, box_mix = 0, box_shadow = 0, box_radius = 0, box_off[2] = {0, 0};
    int lw = 0;                    // the layer maps' width (ScreenTiles::LW)
    std::vector<uint8_t> mask;     // lw x 192 x kFxSlices, a group (0-15) per pixel and slot
};
// the screen's layer maps as tiles2d leaves them to be drawn (its llay_px and lsrc, 256 + 2 lx x 192 a slot; its figures)
struct Fx2DLayers {
    const uint32_t *llay;          // each slot's TileRefs::lay, after tiles2d's changes to the sprites' stack
    const uint16_t *lsrc;          // each entry's origin (Tiles2D::lsrc)
    const FigureFrame *figures;    // the minigame figures, by engine (a figure's own entries: its OAM pieces)
    const HiresPresent *hp;        // the frame's state: the HUD's groups and state, the game's clock (the drives)
    int lx;                        // the maps' column of the screen's x 0
    const ArtEmitTable *art = nullptr;   // the art's own light (with Fx2DSet::art)
};
// The screen's effects: the entries for it (screen, scene) to groups, and the local ones to the mask -- from the layer
// maps as drawn (L), their sprites' tiles from the frame's tile references (tr: the screen's TileRefs; mem: the game's
// memory, for OAM). frame: for the trace (SM64DS_FX2D_TRACE). Called by Tiles2D::build for each screen with art
void fx2d_frame(const Fx2DSet &set, const uint8_t *mem, const TileRefs *tr, const Fx2DLayers &L, int screen, uint32_t scene,
                uint32_t frame, Fx2DFrame &out);

}  // namespace scene

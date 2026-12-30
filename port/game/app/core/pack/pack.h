// The texture packs: the upscaled 3D textures and their material data,
// the 2D tile packs, the hi-res font, the button-prompt regions, the texture and tile keys, cut-out smoothing, and
// the 2D pack makers' dumps. Portable C++: files are read with core/util/json, images through plat::. Where the
// active pack is: addon_textures_dir() (addons.h).
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "platform/platform.h"

namespace pack {

// ---- the material data (materials.cpp) --------------------------------------------------------------------
// What each texture is, by its content key: the pack's texture_materials.json and materials_override.json, or,
// without a pack, the app's own list (builtin_materials.inc, which port/tools/builtin_materials.py makes from those
// two) -- so grass, flowers, footprints and shine need no pack. SM64DS_MATERIALS overrides the first one's path.
// Material classes:
extern std::unordered_map<uint64_t, int> g_materials;
extern std::unordered_map<uint64_t, float> g_roughness;   // the pack's per-texture roughness, 0 mirror .. 1 matte
struct WaterParams { float par[4], shallow[4], deep[4]; };   // B3's wpar, wshallow, wdeep
extern std::unordered_map<uint64_t, WaterParams> g_water;   // the pack's ripple water, by texture key
extern std::string g_water_maps[2];                          // its two ripple normal maps
extern std::unordered_set<uint64_t> g_grass;                 // textures that grow 3D grass (kind "grass", not "no_blades")
extern std::unordered_set<uint64_t> g_grass_mask;            // textures partly grass: their material map's A says where, else their own colours ("grass_mask")
extern std::unordered_set<uint64_t> g_soft;                  // textures that take footprints (kind "sand" or "snow")
extern std::unordered_set<uint64_t> g_seabed;                // natural ground kelp can root in (kind "sand", "gravel" or "rock")
extern std::unordered_set<uint64_t> g_matid;                 // material maps whose alpha is a material per texel (materials_override "matid")
extern std::unordered_set<uint64_t> g_player_tex;            // the players' own textures (materials_override "player"): settling into snow, map renders
extern std::unordered_set<uint64_t> g_leaves;                // foliage that sways in the wind (kind "leaves")
extern std::unordered_set<uint64_t> g_hedge;                 // hedges, which grow 3D leaves (kind "hedge"; or a "kakine" texture)
void load_materials();                                       // reads the files on the first call only (thread-safe)

// ---- texels (texels.cpp) ----------------------------------------------------------------------------------
// an upscaled cut-out's all-or-nothing alpha smoothed (premultiplied BGRA in and out)
void smooth_cutout(std::vector<uint32_t> &px, uint32_t w, uint32_t h, uint32_t scale);
std::vector<uint32_t> bleed_edges(const uint32_t *argb, uint32_t w, uint32_t h);   // clear texels take opaque neighbours' colour
void premultiply(std::vector<uint32_t> &px);
// The textures' content key: FNV-1a 64 over the texels as RGBA8, colour cleared
// where alpha is 0 -- the upscaled texture pack's key too.
uint64_t texture_key(const uint32_t *argb, uint32_t w, uint32_t h);
// (PNG load and save: the platform's)
inline bool load_png_premultiplied(const std::string &path, std::vector<uint32_t> &px, uint32_t &w, uint32_t &h) {
    return plat::load_image_premultiplied(path, px, w, h);
}
inline bool load_png_raw(const std::string &path, std::vector<uint8_t> &px, uint32_t &w, uint32_t &h) {
    return plat::load_png_raw(path, px, w, h);
}
inline void write_argb_png(const char *path, const uint32_t *argb, uint32_t w, uint32_t h) { plat::write_png_rgb(path, argb, w, h); }
inline void write_rgba_png(const char *path, const uint32_t *argb, uint32_t w, uint32_t h) { plat::write_png_rgba(path, argb, w, h); }

// ---- the upscaled texture pack (packs.cpp) ----------------------------------------------------------------
// manifest.json from the texture-upscaling work: {textures: [{key, file,
// src_width, src_height, scale, sources}]}, key = texture_key() of the
// texture as the game decodes it. A texture the pack lacks keeps its own
// texels. SM64DS_TEXTURES names the pack's folder (default: the DSPorts
// textures/upscaled_4x beside the repo); T switches it off and on, re-reading
// the manifest -- a pack still being made picks up its new textures.
struct PackEntry { std::string file; uint32_t w, h; std::string mat; };   // mat: the material map, if any
struct TexturePack {
    std::string dir;
    std::unordered_map<uint64_t, PackEntry> entries;
    double mtime = 0;
    std::string manifest() const { return dir + "/manifest.json"; }
    static double mtime_of(const std::string &path) { return plat::file_mtime(path); }
    // Re-reads the manifest when it changed; true when the set may differ.
    bool load();
    const PackEntry *find(uint64_t key, uint32_t w, uint32_t h) const {
        auto it = entries.find(key);
        return it != entries.end() && it->second.w == w && it->second.h == h ? &it->second : nullptr;
    }
};
extern TexturePack g_pack;

// ---- the upscaled 2D tiles --------------------------------------------------------------------------------
// ui_tiles_4x: atlas_NN.png (2048x2048, 32x32 cells: each an 8x8 tile at 4x)
// and index.json {tiles: {key: {atlas, x, y}}}, key = FNV-1a 64 over the tile
// as stored (unflipped), decoded with the palette it is drawn with (RGBA8,
// index 0 transparent and all zero). The atlases are stacked into one texture (atlas_page_x/y).
// SM64DS_UI_TILES names the folder (default: textures/ui_tiles_4x_slim beside the repo:
// every tile seen drawn plus every redesign; speculative palette variants are left
// to the palette pack below, which recolours them in any palette).
// The palette-indexed pack (ui_tiles_4x_pal, SM64DS_UI_TILES_PAL) has the same
// layout: its "mode": "pal" tiles are keyed by the tile's palette indices
// (ui_index_key) and go to icell, its "rgba" ones by colour as above.
// A pack's atlases in one texture: page p (2048 square) at x 2048 (p / 8), y 2048 (p % 8) -- eight down a column
// (16384 rows: Metal's largest texture, and the tile maps' 14-bit atlas y), any more in further columns, up to 8 of
// them. A cell's place is atlas x | y << 16 (x, y multiples of 32). In a layer map's texel (tiles2d) x goes as its
// place within the page's column (bits 5-10) | the page's column (bits 0-4, always clear in a cell's own x):
// atlas_map_x, unpacked by the 2D shader's atlas_origin (twod_common.slang). Up to 8 pages it is the old single column.
constexpr size_t kAtlasPagesMax = 64;
inline uint32_t atlas_page_x(size_t p) { return (uint32_t)(p / 8) * 2048u; }
inline uint32_t atlas_page_y(size_t p) { return (uint32_t)(p % 8) * 2048u; }
inline uint32_t atlas_width(size_t pages) { return 2048u * (uint32_t)((pages + 7) / 8 ? (pages + 7) / 8 : 1); }
inline uint32_t atlas_height(size_t pages) { return 2048u * (uint32_t)(pages < 1 ? 1 : pages > 8 ? 8 : pages); }
inline uint16_t atlas_map_x(uint32_t cell) {
    const uint32_t x = cell & 0xFFFFu;
    return (uint16_t)((x & 0x7E0u) | ((x >> 11) & 0x1Fu));
}
// cell n (0-4095) of page p
inline uint32_t atlas_cell(size_t p, uint32_t n) {
    return (atlas_page_x(p) + (n % 64) * 32) | (atlas_page_y(p) + (n / 64) * 32) << 16;
}

struct UiPack {
    const char *env, *def;
    std::unordered_map<uint64_t, uint32_t> cell;    // colour key -> atlas x | y << 16
    std::unordered_map<uint64_t, uint32_t> icell;   // index key -> atlas x | y << 16 ("mode": "pal")
    std::vector<std::string> atlases;
    double mtime = 0;
    std::string dir() const;
    bool changed() const { return TexturePack::mtime_of(dir() + "/index.json") != mtime; }
    bool load();
};
extern UiPack g_ui, g_uip;

// The hi-res font atlas for running text (textures/ui_font_4x, SM64DS_UI_FONT):
// glyphs_00.png, texels (index A, index B, t, alpha) as the palette pack's, and
// index.json {"glyphs": {"font:code": {x, y, w, h, ink_w}}} -- font 0 the 8x16
// message font (32x64 cells), font 1 the 16x16 big font (64x64), each cell the
// native glyph cell x4 at the same pen position.
struct GlyphFont {
    std::vector<uint8_t> px;
    uint32_t w = 0, h = 0;
    struct G { uint16_t x, y, w, h; std::vector<uint8_t> ink; };   // ink: the native cell's pixels (hi-res 4x4 blocks half covered)
    std::unordered_map<uint32_t, G> glyph;   // font << 8 | code
    bool load();
};
extern GlyphFont g_font;

// Button prompts for touch prompts: the packs may hold, besides a tile's own art,
// a version for playing with a controller ("PRESS START" for "TOUCH TO START")
// under the tile's key XOR this; with a controller connected, that comes first.
constexpr uint64_t kPadArtSalt = 0x5041445052544950ull;   // "PADPRTIP"
// A tile the map draws mirrored may have its own art there (a screen built from a half and the same tiles flipped,
// the art of each side its own): under the tile's key XOR this times the flips (1 horizontal, 2 vertical, 3 both),
// in the palette pack's plain tiles, kept the tile's own way round (the map's flips still turn it).
constexpr uint64_t kMirrorArtSalt = 0x4D4952524F524544ull;   // "MIRRORED"
// Where button art may apply: textures/ui_pad_prompts.json (packs.cpp)
struct PadRegion { int screen; uint32_t lo, hi; };
extern std::vector<PadRegion> g_pad_regions;
void load_pad_regions();
bool in_pad_region(int screen, uint64_t ref);
// The palette-indexed pack's key: FNV-1a 64 over the bpp byte and the tile's 64
// palette indices as stored (unflipped), one byte each.
uint64_t ui_index_key(const uint8_t *mem, uint64_t ref);
// FNV-1a 64 of an 8x8 2D tile in guest memory, as the pack keys it.
uint64_t ui_tile_key(const uint8_t *mem, uint64_t ref);

// ---- the 2D pack makers' dumps (dumps.cpp) ----------------------------------------------------------------
void oam_dump(uint32_t frame);        // SM64DS_OAM_DUMP: every distinct sprite the game draws
void affine_survey(uint32_t frame);   // SM64DS_AFFINE_SURVEY: every sprite drawn scaled or turned

}  // namespace pack

// The texture packs' files (core/pack/pack.h): the upscaled texture pack's manifest, the 2D tile packs' indexes, the
// hi-res font, the button-prompt regions, and the tile keys.
#include "core/pack/pack.h"

#include <cstdio>
#include <cstdlib>
#include <iterator>
#include "core/pack/addons.h"
#include "core/util/json.h"

namespace pack {

namespace {
uint64_t hex_key(const std::string &s) { return std::strtoull(s.c_str(), nullptr, 16); }
}  // namespace

// ---- the upscaled texture pack ---------------------------------------------------------
bool TexturePack::load() {
    if (dir.empty()) {
        const char *env = std::getenv("SM64DS_TEXTURES");
        dir = env ? env : addon_textures_dir() + "/upscaled_4x";
    }
    const double m = mtime_of(manifest());
    if (m == mtime) return false;
    mtime = m;
    entries.clear();
    json::Value root;
    if (!json::parse_file(manifest(), root) && m == 0) return true;   // (no manifest)
    const json::Value &list = root["textures"];
    for (const json::Value &t : list.arr) {
        if (!t.is_object()) continue;
        const json::Value &key = t["key"], &file = t["file"];
        if (!key.is_string() || !file.is_string()) continue;
        const uint64_t k = hex_key(key.str);
        const json::Value &mat = t["mat"];
        for (const json::Value &src : t["sources"].arr)   // hedges, until the pack says "hedge"
            if (src["texture"].is_string() && src["texture"].str.find("kakine") != std::string::npos)
                g_hedge.insert(k);
        entries[k] = PackEntry{dir + "/" + file.str, t["src_width"].as_uint(), t["src_height"].as_uint(),
                               mat.is_string() ? dir + "/" + mat.str : std::string()};
    }
    std::fprintf(stderr, "sm64ds: texture pack %s: %zu textures\n", dir.c_str(), entries.size());
    return true;
}
TexturePack g_pack;

// ---- the upscaled 2D tiles ---------------------------------------------------------------
std::string UiPack::dir() const {
    const char *e = std::getenv(env);
    return e ? e : addon_textures_dir() + "/" + def;
}
bool UiPack::load() {
    cell.clear();
    icell.clear();
    atlases.clear();
    const std::string dir = this->dir();
    mtime = TexturePack::mtime_of(dir + "/index.json");
    json::Value root;
    if (!json::parse_file(dir + "/index.json", root)) return false;
    const json::Value &tiles = root["tiles"];
    if (!tiles.is_object()) return false;
    std::unordered_map<std::string, uint32_t> atlas_index;
    for (const auto &kv : tiles.obj) {
        const json::Value &t = kv.second;
        const json::Value &atlas = t["atlas"];
        if (!atlas.is_string()) continue;
        auto it = atlas_index.find(atlas.str);
        if (it == atlas_index.end()) {
            if (atlases.size() >= kAtlasPagesMax) {   // the texture tops out at 8 columns of 8 pages
                std::fprintf(stderr, "sm64ds: 2D tile pack %s: more than %zu atlases, %s not used\n", dir.c_str(),
                             kAtlasPagesMax, atlas.str.c_str());
                atlas_index.emplace(atlas.str, ~0u);
                continue;
            }
            it = atlas_index.emplace(atlas.str, (uint32_t)atlases.size()).first;
            atlases.push_back(dir + "/" + atlas.str);
        }
        if (it->second == ~0u) continue;
        const uint32_t x = t["x"].as_uint() + atlas_page_x(it->second), y = t["y"].as_uint() + atlas_page_y(it->second);
        const json::Value &mode = t["mode"];
        const bool pal = mode.is_string() && mode.str == "pal";
        (pal ? icell : cell)[hex_key(kv.first)] = x | (y << 16);
    }
    std::fprintf(stderr, "sm64ds: 2D tile pack %s: %zu colour-keyed and %zu palette-indexed tiles in %zu atlases\n",
                 dir.c_str(), cell.size(), icell.size(), atlases.size());
    return !cell.empty() || !icell.empty();
}
UiPack g_ui{"SM64DS_UI_TILES", "ui_tiles_4x_slim"};
UiPack g_uip{"SM64DS_UI_TILES_PAL", "ui_tiles_4x_pal"};

// ---- the hi-res font ------------------------------------------------------------------------
bool GlyphFont::load() {
    px.clear(); glyph.clear();
    const char *e = std::getenv("SM64DS_UI_FONT");
    const std::string dir = e ? e : addon_textures_dir() + "/ui_font_4x";
    json::Value root;
    json::parse_file(dir + "/index.json", root);
    const json::Value &gl = root["glyphs"];
    if (!gl.is_object()) return false;
    const std::string atlas = root["atlas"].is_string() ? root["atlas"].str : std::string("glyphs_00.png");
    if (!load_png_raw(dir + "/" + atlas, px, w, h)) return false;
    for (const auto &kv : gl.obj) {
        const json::Value &g = kv.second;
        if (!g.is_object()) continue;
        const uint32_t f = g["font"].as_uint(), c = g["code"].as_uint();
        G e{(uint16_t)g["x"].as_uint(), (uint16_t)g["y"].as_uint(), (uint16_t)g["w"].as_uint(), (uint16_t)g["h"].as_uint(), {}};
        const int nw = e.w / 4, nh = e.h / 4;
        e.ink.assign((size_t)nw * nh, 0);
        for (int ny = 0; ny < nh; ++ny)
            for (int nx = 0; nx < nw; ++nx) {
                int a = 0;
                for (int j = 0; j < 4; ++j)
                    for (int i = 0; i < 4; ++i)
                        if (e.x + nx * 4 + i < w && e.y + ny * 4 + j < h)
                            a += px[((size_t)(e.y + ny * 4 + j) * w + e.x + nx * 4 + i) * 4 + 3];
                e.ink[ny * nw + nx] = a >= 16 * 128;
            }
        glyph[f << 8 | c] = std::move(e);
    }
    std::fprintf(stderr, "sm64ds: hi-res font %s: %zu glyphs\n", dir.c_str(), glyph.size());
    return !glyph.empty();
}
GlyphFont g_font;

// ---- button prompts ---------------------------------------------------------------------------
// Where button art may apply: textures/ui_pad_prompts.json, {"regions": [{"screen": 0|1,
// "lo": "06400000", "hi": "06400800"}, ...]} -- the VRAM span (hex, end exclusive) a
// prompt's tiles are loaded to, on that screen (0 top, 1 bottom) -- so tiles whose pixels
// other text shares swap only there. Without the file, nowhere.
std::vector<PadRegion> g_pad_regions;
static double g_pad_regions_mtime = -1;
void load_pad_regions() {
    const std::string path = addon_textures_dir() + "/ui_pad_prompts.json";
    const double m = TexturePack::mtime_of(path);
    if (m == g_pad_regions_mtime) return;
    g_pad_regions_mtime = m;
    g_pad_regions.clear();
    json::Value root;
    json::parse_file(path, root);
    for (const json::Value &r : root["regions"].arr) {
        if (!r.is_object() || !r["lo"].is_string() || !r["hi"].is_string()) continue;
        g_pad_regions.push_back(PadRegion{r["screen"].as_int(), (uint32_t)std::strtoul(r["lo"].str.c_str(), nullptr, 16),
                                          (uint32_t)std::strtoul(r["hi"].str.c_str(), nullptr, 16)});
    }
    if (!g_pad_regions.empty()) std::fprintf(stderr, "sm64ds: %zu button-prompt regions\n", g_pad_regions.size());
}
bool in_pad_region(int screen, uint64_t ref) {
    const uint32_t data = 0x06000000u + (uint32_t)(((ref >> 10) & 0xFFFFF) << 5);
    for (const PadRegion &r : g_pad_regions)
        if (r.screen == screen && data >= r.lo && data < r.hi) return true;
    return false;
}
uint64_t ui_index_key(const uint8_t *mem, uint64_t ref) {
    const uint32_t data = 0x06000000u + (uint32_t)(((ref >> 10) & 0xFFFFF) << 5);
    const bool bpp8 = ref & 0x100;
    uint64_t k = 0xcbf29ce484222325ull;
    k = (k ^ (bpp8 ? 8u : 4u)) * 0x100000001b3ull;
    for (int i = 0; i < 64; ++i) {
        const unsigned idx = bpp8 ? mem[data + i] : (mem[data + i / 2] >> ((i & 1) * 4)) & 0xF;
        k = (k ^ idx) * 0x100000001b3ull;
    }
    return k;
}

uint64_t ui_tile_key(const uint8_t *mem, uint64_t ref) {
    const uint32_t data = 0x06000000u + (uint32_t)(((ref >> 10) & 0xFFFFF) << 5);
    const uint32_t pal = 0x05000000u + (uint32_t)(((ref >> 34) & 0xFFFFFF) << 1);
    const bool bpp8 = ref & 0x100;
    uint64_t k = 0xcbf29ce484222325ull;
    for (int i = 0; i < 64; ++i) {
        const unsigned idx = bpp8 ? mem[data + i] : (mem[data + i / 2] >> ((i & 1) * 4)) & 0xF;
        uint8_t b4[4] = {0, 0, 0, 0};
        if (idx) {
            const uint16_t c = (uint16_t)(mem[pal + idx * 2] | (mem[pal + idx * 2 + 1] << 8));
            const uint32_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
            b4[0] = (uint8_t)(r << 3 | r >> 2); b4[1] = (uint8_t)(g << 3 | g >> 2); b4[2] = (uint8_t)(b << 3 | b >> 2);
            b4[3] = 255;
        }
        for (uint8_t v : b4) { k ^= v; k *= 0x100000001b3ull; }
    }
    return k;
}

}  // namespace pack

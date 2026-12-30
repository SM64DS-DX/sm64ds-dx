// The textures' material data (core/pack/pack.h): classes by texture key, and the pack's overrides -- roughness,
// rippled water, what grows grass or leaves, takes footprints, roots kelp, the players' own textures.
#include "core/pack/pack.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include "core/pack/addons.h"
#include "core/util/json.h"

namespace pack {

std::unordered_map<uint64_t, int> g_materials;
std::unordered_map<uint64_t, float> g_roughness;
std::unordered_map<uint64_t, WaterParams> g_water;
std::string g_water_maps[2];
std::unordered_set<uint64_t> g_grass;
std::unordered_set<uint64_t> g_grass_mask;
std::unordered_set<uint64_t> g_soft;
std::unordered_set<uint64_t> g_seabed;
std::unordered_set<uint64_t> g_matid;
std::unordered_set<uint64_t> g_player_tex;
std::unordered_set<uint64_t> g_leaves;
std::unordered_set<uint64_t> g_hedge;

namespace {
uint64_t hex_key(const std::string &s) { return std::strtoull(s.c_str(), nullptr, 16); }

// The app's own list, for playing without a pack: what grows grass and leaves, takes footprints, roots kelp, shines.
// (A pack with its own materials_override.json is read instead: load_materials_once.)
enum class Kind : uint8_t { None, Grass, Hedge, Leaves, Sand, Snow, Rock, Metal, Paint };
struct BuiltIn { uint64_t key; uint8_t cls; Kind kind; int8_t rough; bool part_grass, player; };
constexpr BuiltIn kBuiltIn[] = {
#include "core/pack/builtin_materials.inc"
};

void load_builtin() {
    for (const BuiltIn &b : kBuiltIn) {
        if (b.cls) g_materials[b.key] = b.cls;
        if (b.rough >= 0) g_roughness[b.key] = b.rough / 100.0f;
        if (b.player) g_player_tex.insert(b.key);
        if (b.part_grass) { g_grass_mask.insert(b.key); g_grass.insert(b.key); }
        switch (b.kind) {
        case Kind::None: break;
        case Kind::Grass: g_grass.insert(b.key); break;
        case Kind::Hedge: g_hedge.insert(b.key); break;
        case Kind::Leaves: g_leaves.insert(b.key); break;
        case Kind::Sand: g_soft.insert(b.key); g_seabed.insert(b.key); break;
        case Kind::Snow: g_soft.insert(b.key); break;
        case Kind::Rock: g_seabed.insert(b.key); break;
        case Kind::Metal: g_materials.try_emplace(b.key, 2); break;
        case Kind::Paint: g_materials.erase(b.key); break;
        }
    }
}
}  // namespace

// Read once per run. Every GameRenderer calls this as it is made, and split screen makes its views'
// renderers while the views already drawn upload textures on their worker threads, which read these
// tables (renderer/metal/upload.mm): a second load rewrote them under those readers. The files do not
// change during a run, so the first load is the only one; the workers start after it.
static void load_materials_once();

void load_materials() {
    static std::once_flag once;
    std::call_once(once, load_materials_once);
}

static void load_materials_once() {
    const char *env = std::getenv("SM64DS_MATERIALS");
    const std::string in_pack = addon_textures_dir() + "/texture_materials.json";
    const std::string path = env ? env : [&] {
        if (FILE *f = std::fopen(in_pack.c_str(), "rb")) { std::fclose(f); return in_pack; }
        return std::string(SM64DS_REPO_ROOT) + "/build/texture_materials.json";
    }();
    // the texture pack's corrections over the name rules: materials_override.json
    // beside its manifest, {"keys": {key: class}}, class 0 taking a key's class away
    const char *tp = std::getenv("SM64DS_TEXTURES");
    const std::string opath = (tp ? std::string(tp) : addon_textures_dir() + "/upscaled_4x") +
                              "/materials_override.json";
    static const bool no_maps = std::getenv("SM64DS_NO_MAT_MAPS") != nullptr;   // debugging: without the pack's material data
    json::Value oroot;
    if (!no_maps && !json::parse_file(opath, oroot)) {   // no pack, or one that says nothing of its materials
        load_builtin();
        std::fprintf(stderr, "sm64ds: the built-in materials: %zu with classes, %zu with roughness, %zu growing grass\n",
                     g_materials.size(), g_roughness.size(), g_grass.size());
        if (!env) return;
    }
    json::Value root;
    json::parse_file(path, root);
    const json::Value &keys = root["keys"];
    if (!keys.is_object()) return;
    for (const auto &kv : keys.obj) g_materials[hex_key(kv.first)] = kv.second.as_int();
    const json::Value &okeys = oroot["keys"];
    size_t over = 0;
    for (const auto &kv : okeys.obj) {
        const uint64_t key = hex_key(kv.first);
        const int c = kv.second.as_int();
        if (c) g_materials[key] = c; else g_materials.erase(key);
        ++over;
    }
    for (const auto &kv : oroot["roughness"].obj) g_roughness[hex_key(kv.first)] = std::clamp(kv.second.as_float(), 0.0f, 1.0f);
    for (const auto &kv : oroot["water"].obj) {
        const json::Value &w = kv.second;
        if (!w.is_object() || !w["style"].is_string() || w["style"].str == "none") continue;
        auto rgb = [](const json::Value &v, float *o) {
            for (size_t i = 0; i < 3; ++i) o[i] = v.is_array() && v.size() > i ? v[i].as_float() / 255.0f : 0.0f;
        };
        WaterParams p{};
        p.par[0] = w["scale"].as_float();
        p.par[1] = w["speed"].as_float();
        p.par[2] = w["dir"].as_float() * 3.14159265f / 180.0f;
        p.par[3] = w["strength"].as_float();
        rgb(w["shallow"], p.shallow);
        rgb(w["deep"], p.deep);
        p.shallow[3] = w["clarity"].as_float();
        g_water[hex_key(kv.first)] = p;
    }
    std::unordered_set<uint64_t> bare;
    for (const json::Value &k : oroot["no_blades"].arr) if (k.is_string()) bare.insert(hex_key(k.str));
    for (const auto &kv : oroot["kind"].obj) {
        if (!kv.second.is_string()) continue;
        const std::string &kind = kv.second.str;
        const uint64_t key = hex_key(kv.first);
        if (kind == "hedge")
            g_hedge.insert(key);
        else if (kind == "leaves")
            g_leaves.insert(key);
        else if (kind == "sand" || kind == "snow") {
            g_soft.insert(key);
            if (kind == "sand") g_seabed.insert(key);
        }
        else if (kind == "rock" || kind == "gravel")
            g_seabed.insert(key);   // (gravel too: the castle bay's sandy floor, mc_sand, is kind gravel)
        else if (kind == "metal") {
            // metal (the clock's brass gears and steel shafts, grates, Bowser's ironwork): the metal
            // class unless the name rules or the pack gave it another (it had none: no glint at all)
            if (!g_materials.count(key)) g_materials[key] = 2;
        }
        else if (kind == "paint") {
            // painted (a warp pipe's green): glossy, its map's shine, but not metal -- a weak, untinted
            // reflection that grows toward grazing angles. (As metal, a low-poly pipe mirrored a
            // different spot of the grass in each of its facets: dark and light streaks down it.)
            g_materials.erase(key);
        }
        else if (kind == "grass") {
            if (!bare.count(key)) g_grass.insert(key);
        }
    }
    for (const json::Value &k : oroot["player"].arr) if (k.is_string()) g_player_tex.insert(hex_key(k.str));
    for (const json::Value &k : oroot["matid"].arr) if (k.is_string()) g_matid.insert(hex_key(k.str));
    for (const json::Value &k : oroot["grass_mask"].arr)
        if (k.is_string()) {
            const uint64_t key = hex_key(k.str);
            g_grass_mask.insert(key);
            g_grass.insert(key);
        }
    const json::Value &omaps = oroot["water_maps"];
    const std::string pack = tp ? std::string(tp) : addon_textures_dir() + "/upscaled_4x";
    if (omaps["a"].is_string() && omaps["b"].is_string()) {
        g_water_maps[0] = pack + "/" + omaps["a"].str;
        g_water_maps[1] = pack + "/" + omaps["b"].str;
    }
    std::fprintf(stderr, "sm64ds: %zu textures with material classes (%zu from the pack's overrides), %zu with roughness, %zu rippled water, %zu growing grass\n",
                 g_materials.size(), over, g_roughness.size(), g_water.size(), g_grass.size());
}

}  // namespace pack

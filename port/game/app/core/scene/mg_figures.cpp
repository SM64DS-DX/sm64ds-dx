// A minigame's 2D character drawn live from its 3D model (mg_figures.h).
#include "core/scene/mg_figures.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <tuple>
#include <memory>
#include <mutex>
#include "core/pack/addons.h"
#include "core/scene/models.h"
#include "core/util/json.h"

namespace scene {

namespace {

struct Pose {
    std::string name, anim;
    std::vector<int> keys, tiles;
    bool flip = false;
    int reach = 95;   // (DS pixels: how far its sprites lie from its key entry)
    int keep_top = 0;   // (DS pixels: its sprites' top rows kept 2D, in front of the model -- a Bob-omb's fuse sparks)
    double frame = 0, play = 0, yaw = 0, pitch = 0, roll = 0, k = 1, ax = 0, ay = 0;
    double persp[4] = {0, 0, 0, 0};   // (mg_figures.h: "persp")
    double ease = 8, enter_from = -1, enter_rate = 1, leave_to = -1, leave_rate = 1;   // (mg_figures.h: between poses)
    bool linear = false;   // (mg_figures.h: "linear")
    // (mg_figures.h: "hop" -- tile, and where the ground is from the key entry then: x, y DS pixels)
    struct Hop { std::vector<std::array<int, 3>> at; double rise = 0, frames = 1; std::string land; } hop;
    std::vector<models::Extra> extras;
    bool mirror = false;
    // the game's particle effects (mg_particles): emitted from a bone while shown (a lit fuse's smoke), and once where
    // the key sprite first shows (an explosion); any_tile: every sprite of its palette near the key is its own (an
    // effect's pieces); unit: DS pixels a particle unit for a figure with no model (else its k)
    // (size: the effect drawn smaller than the game's own -- 1 the game's, particle units the model's; the DS's minigame
    //  draws its blasts and smoke far smaller than the 3D game's)
    struct Emit { int fx; std::string bone; double off[3]; double size = 1.0; };
    std::vector<Emit> emit;
    std::vector<std::pair<int, double>> burst;   // (each effect and its size, as an Emit's)
    bool any_tile = false;
    bool any_pal = false;   // (its pieces in any of the figure's palettes, not only its key's: Luigi's face, cap and torch)
    double unit = 0;
    uint32_t emi = 0;   // (0xRRGGBB: a glow its whole model takes -- a Bob-omb lit up before it goes off)
    float gain[3] = {1, 1, 1};   // (mg_figures.h: "gain" -- its pictures' colours times these)
    std::vector<std::string> gain_mats;   // (... only these materials' -- none: all)
    double water_y = std::nan(""), water_alpha = 0.6, water_soft = 1.0;   // (mg_figures.h: "water")
    bool behind = false;   // (mg_figures.h: "behind")
    bool anim_mirror = false;   // (mg_figures.h: "anim_mirror")
    std::vector<std::string> hold;   // (mg_figures.h: "hold")
    // (mg_figures.h: "parts" -- bones whose names start so taken from another animation's frame, "" the rest pose)
    struct Part { std::string anim; double frame = 0; std::vector<std::string> bones; };
    std::vector<Part> parts;
    double floor[3] = {0, 0, 0};   // (mg_figures.h: "floor" -- its depth's 0, a model point under the view alone)
    // textures swapped in, material name -> texture name (as the game's .btp does: Wiggler's blinking or angry face)
    std::vector<std::pair<std::string, std::string>> tex;
    // things held (a model of the table's own -- Luigi's torch, which the game has no model of): each on a bone of the
    // figure's model, turned (degrees, x y z as a bone's), moved and scaled in that bone's space
    struct Prop { std::string model, bone; double rot[3] = {0, 0, 0}, tr[3] = {0, 0, 0}, scale = 1; };
    std::vector<Prop> props;
    // a body in links (Wiggler): the key sprite the head, then its segments -- each the nearest sprite (the figure's
    // palettes) of a link's tile within `step` DS pixels of the last, up to `max` -- each its own model (the game's segment
    // for that marking) where its sprite is, turned as its sprite is; the whole one figure
    // spots: where the DS's marking has its spots (directions from the ball's middle in the sprite's frame: x right, y up
    // the picture -- toward the head --, z toward the viewer); the game's spot disc is turned round the ball to each (none:
    // the game's spots where they are)
    struct Link { int tile; std::string model, anim; std::vector<std::array<double, 3>> spots; };
    std::vector<Link> chain;
    int chain_step = 34, chain_max = 4;
    double chain_radius = 0;   // (each segment's round body this many DS pixels across its middle -- the DS's ball; 0: the game's size)
    double chain_view[3] = {NAN, NAN, NAN};
    // (each part of a linked body coloured as its own sprite: its palette's colour `entry` over `from`, on the `mats`;
    // a part in one of `pals` drawn with that pose's textures instead -- Wiggler going yellow, orange, red from the tail)
    struct Tint {
        int entry = -1; double from[3] = {0, 0, 0}; std::vector<std::string> mats; std::vector<std::pair<int, std::string>> pals;
        // (the head's dark texels of `mats` -- Wiggler's nose in its face's picture -- drawn with `pose`'s picture, its
        // colour eased from this pose's to that one's as the palette colour `entry` goes from `from` to `to`)
        struct Blend { int entry = -1; double dark = 0.45, from[3] = {0, 0, 0}, to[3] = {0, 0, 0}; std::vector<std::string> mats; std::string pose; } blend;
    };
    Tint tint;   // (the segments' yaw, pitch, roll when not the head's: an angry head reared up at the player)
};
struct Figure {
    uint32_t scene = 0;
    std::string model;
    int engine = 0;
    std::vector<int> pals;
    bool bpp8 = false;   // (mg_figures.h: "bpp8" -- its sprites 256-colour; else 16-colour)
    uint64_t data = 0;   // (mg_figures.h: "data" -- its key sprite's picture, FNV-1a 64 of its tiles' bytes; 0 any)
    std::vector<Pose> poses;
    // a shadow of its own, cast by the model as posed (mg_figures.h "shadow"): the floor's tilt from pose `ref`'s view,
    // light the way the light travels (the screen's x right, y down, z toward the viewer), colour and see-through
    struct Shadow { int ref = -1; double light[3] = {0, 0, 0}; uint32_t rgb = 0; double alpha = 0.5; };
    Shadow shadow;
    std::string depth;   // (mg_figures.h: "depth" -- the figures of one depth hide each other as solids do)
    double light[3] = {0, 0, 0};   // (mg_figures.h: "light"; none: the figures' own)
    bool self_shadow = true;       // (mg_figures.h: "self_shadow")
    uint32_t front_pals = 0;   // (mg_figures.h: "front" -- these palettes' sprites in front of it)
};
struct ModelSet {
    bool tried = false, ok = false;
    models::Model body, head;
    bool has_head = false;
    int head_bone = -1;
    std::vector<int> tuck;   // (head bones folded away: Yoshi's tongue, out in the rest pose, in the mouth in the game)
    std::vector<std::string> anim_dirs;
    std::map<std::string, std::unique_ptr<models::Anim>> anims;   // (null: not found)
    std::vector<const models::Material *> mats;   // the body's, then the head's (MeshVert::mat)
};
struct Table {
    std::mutex m;   // (the renderers of split screen may build at once: one draws at a time)
    bool loaded = false;
    std::vector<Figure> figures;
    std::map<std::string, json::Value> model_specs;
    std::map<std::string, ModelSet> sets;
    uint64_t gen = 0;
};
Table g_table;

// a figure's own shadow: its posed corners (vs: x, y the screen's DS pixels, z model units toward the viewer, v's size)
// along the light onto the floor -- the plane square to the model's up as pose `ref` views it (the camera's floor: the
// same whatever way the model itself has turned since), under its lowest corner -- and the outline round them (x, y
// pairs, the screen's DS pixels, convex: one fan, nothing drawn twice)
void cast_shadow(const Pose &ref, double turn, const models::View &v, const double light[3], const std::vector<models::MeshVert> &vs,
                 std::vector<float> &out) {
    out.clear();
    constexpr double kPi = 3.14159265358979;
    const double y = ref.yaw * kPi / 180, p = ref.pitch * kPi / 180, r = (ref.roll - turn) * kPi / 180;
    // (models::project's view: flip(y) . Rz . Rx . Ry; the model's up is its second column)
    const double cy = std::cos(y), sy = std::sin(y), cp = std::cos(p), sp = std::sin(p), cr = std::cos(r), sr = std::sin(r);
    const double Ry1[3] = {0, 1, 0};
    const double Rx1[3] = {Ry1[0], cp * Ry1[1] - sp * Ry1[2], sp * Ry1[1] + cp * Ry1[2]};
    double up[3] = {cr * Rx1[0] - sr * Rx1[1], sr * Rx1[0] + cr * Rx1[1], Rx1[2]};
    up[1] = -up[1];
    (void)cy; (void)sy;   // (yaw turns round the up axis: no change to it)
    const double sx = v.mirror ? -1.0 : 1.0;
    const double g[3] = {-up[0] * sx, -up[1], -up[2]};   // (down)
    double L[3] = {light[0] * sx, light[1], light[2]};
    const double ln = std::sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
    if (ln < 1e-9) return;
    for (double &c : L) c /= ln;
    const double gl = g[0] * L[0] + g[1] * L[1] + g[2] * L[2];
    if (gl < 0.05) return;   // (the light along the floor or up from it: no shadow)
    double dmax = -1e30;
    for (const models::MeshVert &m : vs) dmax = std::max(dmax, g[0] * m.x + g[1] * m.y + g[2] * m.z * v.k);
    std::vector<std::pair<double, double>> pts;
    pts.reserve(vs.size());
    for (const models::MeshVert &m : vs) {
        const double Q[3] = {m.x, m.y, m.z * v.k};
        const double t = (dmax - (g[0] * Q[0] + g[1] * Q[1] + g[2] * Q[2])) / gl;
        pts.push_back({Q[0] + L[0] * t, Q[1] + L[1] * t});
    }
    // (the outline: Andrew's monotone chain)
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) return;
    auto cross = [](const std::pair<double, double> &o, const std::pair<double, double> &a, const std::pair<double, double> &b) {
        return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
    };
    std::vector<std::pair<double, double>> h(2 * pts.size());
    size_t n = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (n >= 2 && cross(h[n - 2], h[n - 1], pts[i]) <= 0) --n;
        h[n++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = n + 1; i-- > 0;) {
        while (n >= t && cross(h[n - 2], h[n - 1], pts[i]) <= 0) --n;
        h[n++] = pts[i];
    }
    h.resize(n - 1);
    for (const auto &q : h) out.push_back((float)q.first), out.push_back((float)q.second);
}

void load_table() {   // (under g_table.m)
    if (g_table.loaded) return;
    g_table.loaded = true;
    const char *ov = std::getenv("SM64DS_MG_MODELS");
    const std::string path = ov && *ov ? ov : addon_textures_dir() + "/minigame_models.json";
    json::Value root;
    if (!json::parse_file(path, root)) return;
    for (const auto &[name, spec] : root["models"].obj) g_table.model_specs[name] = spec;
    const json::Value &figs = root["figures"];
    for (size_t i = 0; i < figs.size(); ++i) {
        const json::Value &f = figs[i];
        Figure fg;
        fg.scene = (uint32_t)std::strtoul(f["scene"].str.c_str(), nullptr, 16);
        fg.model = f["model"].str;
        fg.engine = f["engine"].as_int();
        auto ints = [](const json::Value &v, std::vector<int> &o) {
            if (v.is_array())
                for (size_t t = 0; t < v.size(); ++t) o.push_back(v[t].as_int());
            else if (!v.is_null())
                o.push_back(v.as_int());
        };
        auto flag = [](const json::Value &v) { return v.type == json::Value::boolean ? v.b : v.as_int() != 0; };
        ints(f["pal"], fg.pals);
        fg.bpp8 = flag(f["bpp8"]);
        fg.data = std::strtoull(f["data"].str.c_str(), nullptr, 16);
        const json::Value &ps = f["poses"];
        for (size_t j = 0; j < ps.size(); ++j) {
            const json::Value &p = ps[j];
            Pose po;
            po.name = p["name"].str;
            po.anim = p["anim"].str;
            ints(p["key"], po.keys);
            ints(p["tiles"], po.tiles);
            po.flip = flag(p["flip"]);
            if (!p["reach"].is_null()) po.reach = p["reach"].as_int();
            po.keep_top = p["keep_top"].as_int();
            po.frame = p["frame"].as_double();
            po.play = p["play"].as_double();
            po.yaw = p["yaw"].as_double();
            po.pitch = p["pitch"].as_double();
            po.roll = p["roll"].as_double();
            po.k = p["k"].as_double();
            for (size_t q = 0; q < 4 && q < p["persp"].size(); ++q) po.persp[q] = p["persp"][q].as_double();
            po.ax = p["ax"].as_double();
            po.ay = p["ay"].as_double();
            po.mirror = flag(p["mirror"]);
            if (!p["ease"].is_null()) po.ease = p["ease"].as_double();
            po.linear = flag(p["linear"]);
            if (p["enter"].size() > 0) po.enter_from = p["enter"][(size_t)0].as_double();
            if (p["enter"].size() > 1) po.enter_rate = p["enter"][(size_t)1].as_double();
            if (p["leave"].size() > 0) po.leave_to = p["leave"][(size_t)0].as_double();
            if (p["leave"].size() > 1) po.leave_rate = p["leave"][(size_t)1].as_double();
            const json::Value &hp = p["hop"];
            for (size_t q = 0; q < hp["at"].size(); ++q) {
                const json::Value &a = hp["at"][q];
                po.hop.at.push_back({a[(size_t)0].as_int(), a[(size_t)1].as_int(), a[(size_t)2].as_int()});
            }
            po.hop.rise = hp["rise"].as_double();
            po.hop.frames = std::max(1.0, hp["frames"].as_double());
            po.hop.land = hp["land"].str;
            for (size_t q = 0; q < p["emit"].size(); ++q) {
                const json::Value &em = p["emit"][q];
                Pose::Emit e{em[(size_t)0].as_int(), em[(size_t)1].str, {0, 0, 0}, 1.0};
                for (int k = 0; k < 3 && em.size() > (size_t)(2 + k); ++k) e.off[k] = em[(size_t)(2 + k)].as_double();
                if (em.size() > 5 && em[(size_t)5].as_double() > 0) e.size = em[(size_t)5].as_double();
                po.emit.push_back(e);
            }
            for (size_t q = 0; q < p["burst"].size(); ++q) {   // (an effect, or [effect, size])
                const json::Value &b = p["burst"][q];
                if (b.size() >= 2) po.burst.push_back({b[(size_t)0].as_int(), b[(size_t)1].as_double() > 0 ? b[(size_t)1].as_double() : 1.0});
                else po.burst.push_back({b.as_int(), 1.0});
            }
            po.any_tile = flag(p["any_tile"]);
            po.any_pal = flag(p["any_pal"]);
            po.unit = p["unit"].as_double();
            for (const auto &kv : p["tex"].obj) po.tex.push_back({kv.first, kv.second.str});
            for (size_t q = 0; q < p["props"].size(); ++q) {
                const json::Value &h = p["props"][q];
                Pose::Prop pr;
                pr.model = h["model"].str;
                pr.bone = h["bone"].str;
                for (size_t a = 0; a < 3 && a < h["rot"].size(); ++a) pr.rot[a] = h["rot"][a].as_double();
                for (size_t a = 0; a < 3 && a < h["tr"].size(); ++a) pr.tr[a] = h["tr"][a].as_double();
                if (h["scale"].as_double() > 0) pr.scale = h["scale"].as_double();
                po.props.push_back(pr);
            }
            for (size_t q = 0; q < p["chain"]["parts"].size(); ++q) {
                const json::Value &l = p["chain"]["parts"][q];
                po.chain.push_back({l[(size_t)0].as_int(), l[(size_t)1].str, l[(size_t)2].str, {}});
                for (size_t d = 0; d < l[(size_t)3].size(); ++d) {
                    const json::Value &dv = l[(size_t)3][d];
                    std::array<double, 3> a{dv[(size_t)0].as_double(), dv[(size_t)1].as_double(), dv[(size_t)2].as_double()};
                    const double n = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                    if (n > 1e-6) { for (double &c : a) c /= n; po.chain.back().spots.push_back(a); }
                }
            }
            if (!p["chain"]["step"].is_null()) po.chain_step = p["chain"]["step"].as_int();
            if (!p["chain"]["max"].is_null()) po.chain_max = p["chain"]["max"].as_int();
            po.chain_radius = p["chain"]["radius"].as_double();
            if (p["chain"]["view"].size() >= 3)
                for (size_t q = 0; q < 3; ++q) po.chain_view[q] = p["chain"]["view"][q].as_double();
            if (p["tint"].is_object()) {
                const json::Value &t = p["tint"];
                po.tint.entry = t["entry"].as_int();
                for (size_t q = 0; q < 3 && q < t["from"].size(); ++q) po.tint.from[q] = t["from"][q].as_double();
                for (size_t q = 0; q < t["mats"].size(); ++q) po.tint.mats.push_back(t["mats"][q].str);
                for (const auto &kv : t["pals"].obj) po.tint.pals.push_back({std::atoi(kv.first.c_str()), kv.second.str});
                if (t["blend"].is_object()) {
                    const json::Value &b = t["blend"];
                    Pose::Tint::Blend &B = po.tint.blend;
                    B.entry = b["entry"].as_int();
                    if (!b["dark"].is_null()) B.dark = b["dark"].as_double();
                    for (size_t q = 0; q < 3 && q < b["from"].size(); ++q) B.from[q] = b["from"][q].as_double();
                    for (size_t q = 0; q < 3 && q < b["to"].size(); ++q) B.to[q] = b["to"][q].as_double();
                    for (size_t q = 0; q < b["mats"].size(); ++q) B.mats.push_back(b["mats"][q].str);
                    B.pose = b["pose"].str;
                }
            }
            po.behind = flag(p["behind"]);
            po.anim_mirror = flag(p["anim_mirror"]);
            for (size_t q = 0; q < p["hold"].size(); ++q) po.hold.push_back(p["hold"][q].str);
            for (size_t q = 0; q < 3 && q < p["gain"].size(); ++q) po.gain[q] = (float)p["gain"][q].as_double();
            for (size_t q = 0; q < p["gain_mats"].size(); ++q) po.gain_mats.push_back(p["gain_mats"][q].str);
            for (size_t q = 0; q < p["parts"].size(); ++q) {
                const json::Value &h = p["parts"][q];
                Pose::Part pt{h["anim"].str, h["frame"].as_double(), {}};
                for (size_t b = 0; b < h["bones"].size(); ++b) pt.bones.push_back(h["bones"][b].str);
                po.parts.push_back(std::move(pt));
            }
            for (size_t q = 0; q < 3 && q < p["floor"].size(); ++q) po.floor[q] = p["floor"][q].as_double();
            if (p["water"].is_object()) {
                const json::Value &w = p["water"];
                po.water_y = w["y"].as_double();
                if (!w["alpha"].is_null()) po.water_alpha = std::clamp(w["alpha"].as_double(), 0.0, 1.0);
                if (!w["soft"].is_null()) po.water_soft = std::max(0.0, w["soft"].as_double());
            }
            if (p["emi"].size() >= 3) {
                auto c8 = [](double v) { return (uint32_t)std::lround(std::clamp(v, 0.0, 1.0) * 255.0); };
                po.emi = c8(p["emi"][(size_t)0].as_double()) << 16 | c8(p["emi"][(size_t)1].as_double()) << 8 | c8(p["emi"][(size_t)2].as_double());
            }
            for (const auto &[bone, v] : p["extras"].obj) {
                models::Extra e;
                e.bone = bone;
                for (int k = 0; k < 3; ++k) e.rot[k] = v[(size_t)k].as_double();
                for (int k = 0; k < 3; ++k) e.tr[k] = v[(size_t)k + 3].as_double();
                po.extras.push_back(e);
            }
            fg.poses.push_back(std::move(po));
        }
        fg.depth = f["depth"].str;
        for (size_t j = 0; j < f["front"].size(); ++j) {
            const int p = (int)f["front"][j].as_double();
            if (p >= 0 && p < 16) fg.front_pals |= 1u << p;
        }
        for (size_t a = 0; a < 3 && a < f["light"].size(); ++a) fg.light[a] = f["light"][a].as_double();
        fg.self_shadow = f["self_shadow"].is_null() || f["self_shadow"].b;
        if (f["shadow"].is_object()) {
            const json::Value &s = f["shadow"];
            for (size_t j = 0; j < fg.poses.size(); ++j)
                if (fg.poses[j].name == s["pose"].str) fg.shadow.ref = (int)j;
            for (size_t a = 0; a < 3 && a < s["light"].size(); ++a) fg.shadow.light[a] = s["light"][a].as_double();
            auto c8 = [](double v) { return (uint32_t)std::lround(std::clamp(v, 0.0, 1.0) * 255.0); };
            if (s["color"].size() >= 3)
                fg.shadow.rgb = c8(s["color"][(size_t)0].as_double()) << 16 | c8(s["color"][(size_t)1].as_double()) << 8 | c8(s["color"][(size_t)2].as_double());
            if (!s["alpha"].is_null()) fg.shadow.alpha = std::clamp(s["alpha"].as_double(), 0.0, 1.0);
            if (fg.shadow.light[0] == 0 && fg.shadow.light[1] == 0 && fg.shadow.light[2] == 0) fg.shadow.ref = -1;
        }
        g_table.figures.push_back(std::move(fg));
    }
    // (the shell games draw each shell on both screens, by both engines: its other one's figure, where the table has none)
    for (size_t i = 0, n = g_table.figures.size(); i < n; ++i) {
        const Figure &F = g_table.figures[i];
        if (F.scene != 0x176 && F.scene != 0x177) continue;
        bool has = false;
        for (size_t k = 0; k < n; ++k) has = has || (g_table.figures[k].scene == F.scene && g_table.figures[k].model == F.model && g_table.figures[k].engine != F.engine);
        if (has) continue;
        Figure other = F;
        other.engine = 1 - F.engine;
        g_table.figures.push_back(std::move(other));
    }
    std::fprintf(stderr, "sm64ds: minigame models: %zu figures (%s)\n", g_table.figures.size(), path.c_str());
}

// A model the table makes itself (a held thing the game has no model of): parts turned on a lathe round its y axis --
// each a profile of [radius, height] points (model units) and a colour, its ends closed -- one bone, one plain lit
// material; the colours the vertices'.  {"sides": 20, "parts": [{"profile": [[r, y], ...], "rgb": [r, g, b]}, ...],
// "ambient": 0-31 (optional)}
bool made_model(const json::Value &spec, models::Model &m) {
    m = models::Model{};
    models::Bone bn;
    bn.name = "made";
    for (int k = 0; k < 3; ++k) { bn.sc[k] = 1; bn.rot[k] = 0; bn.tr[k] = 0; }
    m.bones.push_back(bn);
    models::Material mt;
    mt.name = "made";
    mt.polyattr = 0x1F0081u;   // (light 0, its front, solid)
    m.mats.push_back(mt);
    // ("ambient", 0-31: each part its own material, as the DS colours an untextured model -- the part's colour its
    // diffuse, that times ambient/31 its ambient, so its shaded side keeps its colour as the game's models' 0x4210 (16)
    // do. None: the one white material, the colour only the vertices')
    const int amb = std::clamp(spec["ambient"].as_int(), 0, 31);
    auto c555 = [](const float c[3], float f) {
        uint32_t o = 0;
        for (int k = 0; k < 3; ++k) o |= (uint32_t)std::clamp((int)std::lround(c[k] * f * 31.0f), 0, 31) << (5 * k);
        return o;
    };
    // (its triangles' front: counter-clockwise seen from outside, as the figure pass draws a game model's front -- the
    // first made models were wound the other way, drawn inside out: their far side's inside showed, unlit)
    const int n = std::max(6, spec["sides"].as_int() > 0 ? spec["sides"].as_int() : 20);
    const double tau = 6.283185307179586;
    for (size_t pi = 0; pi < spec["parts"].size(); ++pi) {
        const json::Value &part = spec["parts"][pi];
        std::vector<std::array<double, 2>> pr;
        for (size_t q = 0; q < part["profile"].size(); ++q) pr.push_back({part["profile"][q][(size_t)0].as_double(), part["profile"][q][(size_t)1].as_double()});
        if (pr.size() < 2) continue;
        float col[3] = {1, 1, 1};
        for (size_t k = 0; k < 3 && k < part["rgb"].size(); ++k) col[k] = (float)(part["rgb"][k].as_double() / 255.0);
        int mi = 0;
        if (amb > 0) {
            models::Material pm = mt;
            pm.name = "made_" + std::to_string(pi);
            pm.difamb = c555(col, 1.0f) | c555(col, amb / 31.0f) << 16;
            m.mats.push_back(pm);
            mi = (int)m.mats.size() - 1;
        }
        auto vert = [&](double r, double y, double a, double nr, double ny) {
            models::Vertex v{};
            v.pos[0] = (float)(r * std::cos(a)); v.pos[1] = (float)y; v.pos[2] = (float)(r * std::sin(a));
            const double l = std::hypot(nr, ny) + 1e-12;
            v.nrm[0] = (float)(nr / l * std::cos(a)); v.nrm[1] = (float)(ny / l); v.nrm[2] = (float)(nr / l * std::sin(a));
            for (int k = 0; k < 3; ++k) v.col[k] = col[k];
            v.bone = 0;
            return v;
        };
        for (size_t q = 0; q + 1 < pr.size(); ++q) {   // (each band: its slope's normal)
            const double r0 = pr[q][0], y0 = pr[q][1], r1 = pr[q + 1][0], y1 = pr[q + 1][1];
            const double nr = y1 - y0, ny = -(r1 - r0);
            for (int i = 0; i < n; ++i) {
                const double a0 = tau * i / n, a1 = tau * (i + 1) / n;
                const models::Vertex A = vert(r0, y0, a0, nr, ny), B = vert(r0, y0, a1, nr, ny), C = vert(r1, y1, a1, nr, ny), D = vert(r1, y1, a0, nr, ny);
                m.tris.push_back({mi, {A, C, B}});
                m.tris.push_back({mi, {A, D, C}});
            }
        }
        for (int end = 0; end < 2; ++end) {   // (its ends closed)
            const auto &e = end ? pr.back() : pr.front();
            if (e[0] <= 1e-6) continue;
            const double ny = end ? (pr.back()[1] >= pr[pr.size() - 2][1] ? 1 : -1) : (pr.front()[1] <= pr[1][1] ? -1 : 1);
            const models::Vertex O = vert(0, e[1], 0, 0, ny);
            for (int i = 0; i < n; ++i) {
                const models::Vertex A = vert(e[0], e[1], tau * i / n, 0, ny), B = vert(e[0], e[1], tau * (i + 1) / n, 0, ny);
                if (ny > 0) m.tris.push_back({mi, {O, B, A}});
                else m.tris.push_back({mi, {O, A, B}});
            }
        }
    }
    return !m.tris.empty();
}

ModelSet *model_set(const std::string &name) {   // (under g_table.m)
    ModelSet &s = g_table.sets[name];
    if (s.tried) return s.ok ? &s : nullptr;
    s.tried = true;
    const json::Value &spec = g_table.model_specs[name];
    auto paths = [](const json::Value &v) {
        std::vector<std::string> o;
        for (size_t i = 0; i < v.size(); ++i) o.push_back(v[i].str);
        return o;
    };
    std::vector<uint8_t> b;
    if (!spec["made"].is_null()) {   // (a model of the table's own, not the game's: no Nintendo data)
        s.ok = made_model(spec["made"], s.body);
        for (const models::Material &m : s.body.mats) s.mats.push_back(&m);
        return s.ok ? &s : nullptr;
    }
    if (!models::rom_file_any(paths(spec["body"]), b) || !s.body.load(b)) {
        std::fprintf(stderr, "sm64ds: minigame models: %s: no model in the ROM\n", name.c_str());
        return nullptr;
    }
    if (spec["head"].size() && models::rom_file_any(paths(spec["head"]), b) && s.head.load(b)) {
        s.has_head = true;
        s.head_bone = s.body.bone(spec["head_bone"].str);
        for (size_t i = 0; i < spec["tuck"].size(); ++i)
            if (const int t = s.head.bone(spec["tuck"][i].str); t >= 0) s.tuck.push_back(t);
    }
    s.anim_dirs = paths(spec["anims"]);
    if (const json::Value &on = spec["only"]; !on.is_null()) {   // (one bone's part of the model: a head off its body)
        const int b = s.body.bone(on.str);
        auto &t = s.body.tris;
        t.erase(std::remove_if(t.begin(), t.end(), [&](const models::Tri &q) {
                    for (const models::Vertex &v : q.v)
                        if ((v.bone < 0 ? -1 - v.bone : v.bone) != b) return true;
                    return false;
                }), t.end());
    }
    if (const json::Value &am = spec["ambient"]; !am.is_null()) {   // (its materials' ambient colour, a grey of 0-31)
        const uint32_t v = (uint32_t)std::clamp(am.as_int(), 0, 31);
        for (models::Material &m : s.body.mats) m.difamb = (m.difamb & 0x8000FFFFu) | (v | v << 5 | v << 10) << 16;
    }
    for (const auto &kv : spec["split"].obj)   // (a material's triangles on the bone's other side: a material of their own)
        for (size_t i = 0, n = s.body.mats.size(); i < n; ++i) {
            if (s.body.mats[i].name != kv.first) continue;
            const int ax = std::clamp(kv.second.as_int(), 0, 2);
            models::Material other = s.body.mats[i];
            other.name += "_2";
            s.body.mats.push_back(other);
            for (models::Tri &t : s.body.tris)
                if (t.mat == (int)i && t.v[0].pos[ax] + t.v[1].pos[ax] + t.v[2].pos[ax] < 0) t.mat = (int)s.body.mats.size() - 1;
        }
    for (const auto &kv : spec["look"].obj)   // (its picture moved, in texels: an eye turned)
        for (models::Tri &t : s.body.tris)
            if (s.body.mats[t.mat].name == kv.first)
                for (models::Vertex &v : t.v)
                    for (int a = 0; a < 2; ++a) v.uv[a] += (float)kv.second[(size_t)a].as_double();
    for (const auto &kv : spec["art"].obj)   // (a material's own pack art: the name's FNV-1a 64 mixed into its key)
        for (models::Material &m : s.body.mats)
            if (m.name == kv.first) {
                m.art = 1469598103934665603ull;
                for (const char c : kv.second.str) m.art = (m.art ^ (uint8_t)c) * 1099511628211ull;
            }
    if (const json::Value &cv = spec["curve"]; !cv.is_null()) s.body.curve(cv.as_int());   // (rounded as a level's models are)
    if (const json::Value &sm = spec["smooth"]; !sm.is_null())   // (a low-poly model rounded for its big picture)
        s.body.smooth(paths(sm["round"]), sm["levels"].is_null() ? 3 : sm["levels"].as_int(), paths(sm["soft"]), sm["patches"].b);
    for (const models::Material &m : s.body.mats) s.mats.push_back(&m);
    if (s.has_head)
        for (const models::Material &m : s.head.mats) s.mats.push_back(&m);
    s.ok = true;
    return &s;
}

const models::Anim *anim(ModelSet &s, const std::string &name) {
    if (name.empty()) return nullptr;
    auto it = s.anims.find(name);
    if (it != s.anims.end()) return it->second.get();
    std::vector<std::string> paths;
    for (const std::string &d : s.anim_dirs) paths.push_back(d + name + ".bca");
    std::vector<uint8_t> b;
    std::unique_ptr<models::Anim> a(new models::Anim);
    if (!models::rom_file_any(paths, b) || !models::load_anim(b, *a)) {
        std::fprintf(stderr, "sm64ds: minigame models: no animation %s\n", name.c_str());
        a.reset();
    }
    return (s.anims[name] = std::move(a)).get();
}

// SM64DS_MG_DUMP=DIR[,EVERY]: every EVERY frames (default 10) of a minigame, DIR/fNNNNN.bin -- the sprites as the DS
// has them (textures/work/minigame_3d/mg_oam.py reads it): "MGD2", the frame, both engines' DISPCNT, the minigame's
// scene (the table's "scene"), OAM (2 KiB),
// palettes (2 KiB), engine A's sprite VRAM (256 KiB) and B's (128 KiB)
void dump_frame(const uint8_t *mem, uint32_t frame, uint32_t scene, const char *spec) {
    std::string dir = spec;
    int every = 10;
    const size_t comma = dir.find(',');
    if (comma != std::string::npos) every = std::max(1, std::atoi(dir.c_str() + comma + 1)), dir.resize(comma);
    if (frame % (uint32_t)every) return;
    char path[1024];
    std::snprintf(path, sizeof path, "%s/f%05u.bin", dir.c_str(), frame);
    FILE *f = std::fopen(path, "wb");
    if (!f) return;
    auto r32 = [&](uint32_t a) { return (uint32_t)(mem[a] | mem[a + 1] << 8 | mem[a + 2] << 16 | (uint32_t)mem[a + 3] << 24); };
    const uint32_t head[5] = {0x3244474Du, frame, r32(0x04000000u), r32(0x04001000u), scene};
    std::fwrite(head, 4, 5, f);
    std::fwrite(mem + 0x07000000u, 1, 0x800, f);
    std::fwrite(mem + 0x05000000u, 1, 0x800, f);
    std::fwrite(mem + 0x06400000u, 1, 0x40000, f);
    std::fwrite(mem + 0x06600000u, 1, 0x20000, f);
    std::fclose(f);
}

}  // namespace

int FigureFrame::oam_at(uint32_t data, int X, int Y, int tx, int ty) const {
    const uint32_t ov = engine ? 0x06600000u : 0x06400000u;
    for (const Obj &o : objs) {
        if (o.aff) continue;   // (tiles2d names an affine sprite's entry itself)
        const int ix = X - o.x, iy = Y - o.y;
        if (ix < 0 || iy < 0 || ix >= o.w || iy >= o.h) continue;
        const int ux = o.hf ? o.w - 1 - ix : ix, uy = o.vf ? o.h - 1 - iy : iy;
        if ((ux & 7) != tx || (uy & 7) != ty) continue;
        const int tcol = ux >> 3, trow = uy >> 3, sz = o.bpp8 ? 64 : 32;
        const uint32_t a = map1d ? ov + o.tile * bound + (trow * (o.w >> 3) + tcol) * sz
                                 : ov + (o.tile + trow * 32 + tcol * (o.bpp8 ? 2 : 1)) * 32;
        if (a == data) return o.n;
    }
    return -1;
}

// a material drawn with its colours times gain (the pack's art for it still found by its texels: mg3d applies the gain)
const models::Material *MgFigures::gained_mat(const models::Material *m, const float gain[3]) {
    if (!m) return m;
    const uint32_t g = (uint32_t)std::lround(gain[0] * 64) << 20 | (uint32_t)std::lround(gain[1] * 64) << 10 | (uint32_t)std::lround(gain[2] * 64);
    std::unique_ptr<models::Material> &l = lit_mats[std::make_pair(m, 0x80000000u | g)];
    if (!l) {
        l = std::make_unique<models::Material>(*m);
        for (int c = 0; c < 3; ++c) l->gain[c] = m->gain[c] * gain[c];
    }
    return l.get();
}

// a material lit up by a glow (0xRRGGBB): dark texels take the glow's colour, light ones go toward white -- the DS's
// yellow palette of a Bob-omb about to go off, on the model's own painting
const models::Material *MgFigures::lit_mat(const models::Material *m, uint32_t emi) {
    if (!m || m->rgba.empty()) return m;
    std::unique_ptr<models::Material> &l = lit_mats[std::make_pair(m, emi)];
    if (!l) {
        l = std::make_unique<models::Material>(*m);
        l->name += "_lit";
        const float e[3] = {((emi >> 16) & 0xFF) / 255.0f, ((emi >> 8) & 0xFF) / 255.0f, (emi & 0xFF) / 255.0f};
        for (size_t p = 0; p + 3 < l->rgba.size(); p += 4)
            for (int c = 0; c < 3; ++c) {
                const float v = l->rgba[p + c] / 255.0f;
                l->rgba[p + c] = (uint8_t)std::lround(std::min(1.0f, v + e[c] * 0.9f * (1.0f - 0.6f * v)) * 255.0f);
            }
    }
    return l.get();
}

void MgFigures::frame(const uint8_t *mem, const HiresPresent &hp, uint32_t mg_scene, int engine, FigureFrame &out) {
    out.on = false;
    out.screen = -1;
    out.tile_keys.clear();
    out.data8.clear();
    out.insts.clear();
    std::lock_guard<std::mutex> lock(g_table.m);
    static const char *dump = std::getenv("SM64DS_MG_DUMP");
    if (dump && *dump && engine == 0) dump_frame(mem, hp.frame, mg_scene, dump);
    load_table();
    std::vector<int> figs;
    for (size_t i = 0; i < g_table.figures.size(); ++i)
        if (g_table.figures[i].scene == mg_scene && (g_table.figures[i].engine & 1) == engine) figs.push_back((int)i);
    if (figs.empty()) { tracks.clear(); return; }
    // the engine's normal sprites shown
    auto r16 = [&](uint32_t a) { return (uint32_t)(mem[a] | mem[a + 1] << 8); };
    const int e = engine & 1;
    const uint32_t reg = 0x04000000u + e * 0x1000u, dispcnt = r16(reg) | r16(reg + 2) << 16;
    out.engine = e;
    out.map1d = dispcnt & 0x10;
    out.bound = 32u << ((dispcnt >> 20) & 3);
    const uint32_t oam = 0x07000000u + e * 0x400u;
    static const int sizes[3][4][2] = {{{8, 8}, {16, 16}, {32, 32}, {64, 64}}, {{16, 8}, {32, 8}, {32, 16}, {64, 32}}, {{8, 16}, {8, 32}, {16, 32}, {32, 64}}};
    out.objs.clear();
    std::vector<int> pal_of;
    std::fill(std::begin(out.piece), std::end(out.piece), false);
    for (int n = 0; n < 128; ++n) {
        const uint32_t a0 = r16(oam + n * 8), a1 = r16(oam + n * 8 + 2), a2 = r16(oam + n * 8 + 4);
        const unsigned shape = (a0 >> 14) & 3, sz = (a1 >> 14) & 3, mode = (a0 >> 10) & 3;
        const bool aff = a0 & 0x100;
        if ((!aff && (a0 & 0x200)) || shape == 3 || mode >= 2) continue;   // (hidden, a window or bitmap)
        FigureFrame::Obj o;
        o.n = n;
        o.aff = aff;
        o.prio = (int)((a2 >> 10) & 3);
        o.w = sizes[shape][sz][0];
        o.h = sizes[shape][sz][1];
        o.y = (int)(a0 & 0xFF);
        if (o.y >= 192) o.y -= 256;
        o.x = (int)(a1 & 0x1FF);
        if (o.x >= 256) o.x -= 512;
        o.tile = (int)(a2 & 0x3FF);
        o.hf = !aff && (a1 & 0x1000);
        o.vf = !aff && (a1 & 0x2000);
        o.bpp8 = a0 & 0x2000;
        o.bw = aff && (a0 & 0x200) ? o.w * 2 : o.w;
        o.bh = aff && (a0 & 0x200) ? o.h * 2 : o.h;
        o.turn = 0;
        o.scale = 1;
        if (aff) {   // (the matrix takes the screen to the picture: pa = cos / s, pb = sin / s)
            const uint32_t g = oam + ((a1 >> 9) & 0x1F) * 32;
            const double pa = (int16_t)r16(g + 6) / 256.0, pb = (int16_t)r16(g + 14) / 256.0;
            o.turn = (float)(std::atan2(pb, pa) * 180.0 / 3.14159265358979);
            o.scale = (float)(1.0 / std::max(1e-3, std::sqrt(pa * pa + pb * pb)));
        }
        o.pal = (int)(a2 >> 12);
        out.objs.push_back(o);
        pal_of.push_back((int)(a2 >> 12));
    }
    auto has = [](const std::vector<int> &v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); };
    // a sprite's picture (its tiles' bytes, rows then columns: FNV-1a 64) -- a figure's "data"
    auto picture_hash = [&](const FigureFrame::Obj &o) {
        const uint32_t ov = e ? 0x06600000u : 0x06400000u, sz = o.bpp8 ? 64 : 32;
        uint64_t h = 1469598103934665603ull;
        for (int trow = 0; trow < o.h / 8; ++trow)
            for (int tcol = 0; tcol < o.w / 8; ++tcol) {
                const uint32_t a = out.map1d ? ov + o.tile * out.bound + (trow * (o.w >> 3) + tcol) * sz
                                             : ov + (o.tile + trow * 32 + tcol * (o.bpp8 ? 2 : 1)) * 32;
                for (uint32_t b = 0; b < sz; ++b) h = (h ^ mem[a + b]) * 1099511628211ull;
            }
        return h;
    };
    // the figures: each key entry, by figure and pose in the table's order -- unless a figure already found has it among
    // its own sprites (near it, another tile than its key: Wario's swing shows the fist's key too), front first
    struct Cand { int fig, pose; size_t obj; int gx = 0, gy = 0; };   // (gx, gy: a "hop" pose's ground from its key entry)
    std::vector<Cand> cands;
    std::vector<bool> taken(out.objs.size(), false);
    for (int fi : figs) {
        const Figure &F = g_table.figures[fi];
        if ((F.engine & 1) != e) continue;
        for (size_t p = 0; p < F.poses.size(); ++p)
            for (size_t i = 0; i < out.objs.size(); ++i) {
                const FigureFrame::Obj &o = out.objs[i];
                if (taken[i] || o.bpp8 != F.bpp8 || !has(F.pals, pal_of[i]) || !has(F.poses[p].keys, o.tile)) continue;
                if (F.data && picture_hash(o) != F.data) continue;   // (another picture on these tiles: Mario's face)
                int gx = 0, gy = 0;
                if (const Pose::Hop &H = F.poses[p].hop; !H.at.empty()) {   // (in the air: one of its tiles beside the key)
                    bool air = false;
                    for (size_t q = 0; q < out.objs.size() && !air; ++q) {
                        const FigureFrame::Obj &b = out.objs[q];
                        if (pal_of[q] != pal_of[i] || std::abs(b.x - o.x) > F.poses[p].reach || std::abs(b.y - o.y) > F.poses[p].reach) continue;
                        for (const std::array<int, 3> &a : H.at)
                            if (a[0] == b.tile) { air = true; gx = a[1]; gy = a[2]; break; }
                    }
                    if (!air) continue;
                }
                bool part = false;
                for (const Cand &c : cands) {
                    const Pose &Q = g_table.figures[c.fig].poses[c.pose];
                    const FigureFrame::Obj &k = out.objs[c.obj];
                    if (c.fig == fi && k.tile != o.tile && (Q.any_pal ? has(F.pals, pal_of[i]) : pal_of[c.obj] == pal_of[i]) && (Q.any_tile || has(Q.tiles, o.tile)) &&
                        std::abs(o.x - k.x) <= Q.reach && std::abs(o.y - k.y) <= Q.reach)
                        part = true;
                }
                if (part) continue;
                cands.push_back({fi, (int)p, i, gx, gy});
                taken[i] = true;
            }
    }
    if (cands.empty()) { tracks.clear(); figures_gone(mem, hp, out); return; }
    std::stable_sort(cands.begin(), cands.end(), [&](const Cand &a, const Cand &b) {   // (a pose "behind": after every other)
        const bool ba = g_table.figures[a.fig].poses[a.pose].behind, bb = g_table.figures[b.fig].poses[b.pose].behind;
        if (ba != bb) return bb;
        const FigureFrame::Obj &x = out.objs[a.obj], &y = out.objs[b.obj];
        return x.prio != y.prio ? x.prio < y.prio : x.n < y.n;
    });
    // a linked body's segments, head first: the DS's next sprite after the last when it is one of a link's tiles (its
    // palettes) within a step of it -- the game lists a body's sprites one after another -- else the nearest such. (The
    // nearest alone took another Wiggler's balls where two crossed, a head under "its" body)
    std::vector<std::vector<int>> chain_of(cands.size());
    std::vector<bool> linked(out.objs.size(), false);
    auto mid = [&](const FigureFrame::Obj &o, float &x, float &y) { x = o.x + o.bw / 2.0f; y = o.y + o.bh / 2.0f; };
    for (size_t c = 0; c < cands.size(); ++c) {
        const Figure &F = g_table.figures[cands[c].fig];
        const Pose &P = F.poses[cands[c].pose];
        if (P.chain.empty()) continue;
        float ex, ey;
        mid(out.objs[cands[c].obj], ex, ey);
        int last_n = out.objs[cands[c].obj].n;
        for (int n = 0; n < P.chain_max; ++n) {
            int best = -1, next = -1;
            float bd = (float)P.chain_step * (n ? 1.0f : 1.5f);   // (the head is longer than a segment)
            const float reach = bd;
            for (size_t i = 0; i < out.objs.size(); ++i) {
                const FigureFrame::Obj &o = out.objs[i];
                if (linked[i] || taken[i] || o.bpp8 || !has(F.pals, pal_of[i])) continue;
                bool ok = false;
                for (const Pose::Link &l : P.chain) ok = ok || l.tile == o.tile;
                if (!ok) continue;
                float ox, oy;
                mid(o, ox, oy);
                const float d = std::hypot(ox - ex, oy - ey);
                if (o.n == last_n + 1 && d < reach) next = (int)i;
                if (d < bd) { bd = d; best = (int)i; }
            }
            if (next >= 0) best = next;
            if (best < 0) break;
            linked[best] = true;
            chain_of[c].push_back(best);
            mid(out.objs[best], ex, ey);
            last_n = out.objs[best].n;
        }
    }
    // each figure's sprites: its pose's tiles (that palette), each to the nearest figure naming it
    std::vector<std::vector<int>> pieces(cands.size());
    for (size_t c = 0; c < cands.size(); ++c) pieces[c] = chain_of[c];
    for (size_t i = 0; i < out.objs.size(); ++i) {
        const FigureFrame::Obj &o = out.objs[i];
        if (linked[i]) continue;
        int best = -1, bd = 1 << 30;
        for (size_t c = 0; c < cands.size(); ++c) {
            const Figure &F = g_table.figures[cands[c].fig];
            if (o.bpp8 != F.bpp8) continue;
            const Pose &P = F.poses[cands[c].pose];
            const FigureFrame::Obj &k = out.objs[cands[c].obj];
            if ((P.any_pal ? !has(g_table.figures[cands[c].fig].pals, pal_of[i]) : pal_of[i] != pal_of[cands[c].obj]) || !(P.any_tile || has(P.tiles, o.tile)) || std::abs(o.x - k.x) > P.reach || std::abs(o.y - k.y) > P.reach) continue;
            const int d = std::abs(o.x - k.x) + std::abs(o.y - k.y);
            if (d < bd) { bd = d; best = (int)c; }
        }
        if (best >= 0) pieces[best].push_back((int)i);
    }
    out.data8.clear();
    for (size_t c = 0; c < cands.size(); ++c) {
        const uint32_t ov = e ? 0x06600000u : 0x06400000u;
        const Pose &P = g_table.figures[cands[c].fig].poses[cands[c].pose];
        for (int i : pieces[c]) {
            const FigureFrame::Obj &o = out.objs[i];
            if (o.bpp8) {   // (256-colour: its palette an extended one the host keeps -- tiles2d finds its tiles by their data)
                for (int trow = 0; trow < o.h / 8; ++trow) {
                    if ((o.vf ? o.h / 8 - 1 - trow : trow) * 8 < P.keep_top) continue;
                    for (int tcol = 0; tcol < o.w / 8; ++tcol) {
                        const uint32_t a = out.map1d ? ov + o.tile * out.bound + (trow * (o.w >> 3) + tcol) * 64 : ov + (o.tile + trow * 32 + tcol * 2) * 32;
                        out.data8.push_back((a - 0x06000000u) >> 5);
                    }
                }
                continue;
            }
            const uint32_t paladdr = 0x05000200u + (uint32_t)e * 0x400u + (uint32_t)pal_of[i] * 32u;   // (each piece's own)
            for (int trow = 0; trow < o.h / 8; ++trow) {
                if ((o.vf ? o.h / 8 - 1 - trow : trow) * 8 < P.keep_top) continue;   // (kept 2D)
                for (int tcol = 0; tcol < o.w / 8; ++tcol) {
                    const uint32_t a = out.map1d ? ov + o.tile * out.bound + (trow * (o.w >> 3) + tcol) * 32 : ov + (o.tile + trow * 32 + tcol) * 32;
                    const uint64_t tref = ((uint64_t)((a - 0x06000000u) >> 5) << 10) | ((uint64_t)((paladdr - 0x05000000u) >> 1) << 34) | 0x200u;
                    out.tile_keys.push_back(tref & 0x03FFFFFC3FFFFF00ull);
                }
            }
        }
    }
    std::sort(out.data8.begin(), out.data8.end());
    if (out.tile_keys.empty() && out.data8.empty()) { tracks.clear(); figures_gone(mem, hp, out); return; }
    // each figure's clock: kept from the figure that was near last frame (same figure, same animation)
    const uint32_t dt = last_hp && hp.frame > last_hp && hp.frame - last_hp < 8 ? hp.frame - last_hp : 1;
    last_hp = hp.frame;
    std::vector<Track> now;
    std::vector<bool> used(tracks.size(), false);
    std::map<int, int> seen_of_fig;
    uint64_t state = 1469598103934665603ull;
    auto mix = [&](uint64_t v) { state = (state ^ v) * 1099511628211ull; };
    std::vector<double> frames(cands.size());
    std::vector<bool> fresh(cands.size(), false);
    std::vector<uint32_t> track_of(cands.size(), 0);
    for (size_t c = 0; c < cands.size(); ++c) {
        const Figure &F = g_table.figures[cands[c].fig];
        const Pose &P = F.poses[cands[c].pose];
        const FigureFrame::Obj &k = out.objs[cands[c].obj];
        const int nth = seen_of_fig[cands[c].fig]++;
        int best = -1, bd = 33;
        for (size_t t = 0; t < tracks.size(); ++t) {
            if (used[t] || tracks[t].fig != cands[c].fig) continue;
            const int d = std::max(std::abs(tracks[t].x - k.x), std::abs(tracks[t].y - k.y));
            if (d < bd) { bd = d; best = (int)t; }
        }
        double clock = P.frame + (P.play > 0 ? 7.0 * nth : 0);   // (figures of one kind out of step)
        uint32_t id = ++next_track;
        fresh[c] = best < 0;
        if (best >= 0) {
            used[best] = true;
            id = tracks[best].id;
            const Pose &Q = F.poses[tracks[best].pose];
            if (Q.anim == P.anim && P.play > 0) clock = tracks[best].clock + P.play * dt;
        }
        Track T;
        T.fig = cands[c].fig; T.pose = cands[c].pose; T.x = k.x; T.y = k.y; T.hf = k.hf; T.clock = clock; T.id = id;
        const int kx = k.x + cands[c].gx, ky = k.y + cands[c].gy;   // (where it stands: a hop's height is its own)
        T.air = best >= 0 && tracks[best].pose == cands[c].pose ? tracks[best].air + dt : 0;
        // what is drawn: the DS's pose, unless one is still leaving or entering; eased from what was drawn before
        const int p = cands[c].pose;
        T.shown = p;
        T.shown_clock = clock;
        if (best >= 0 && tracks[best].shown >= 0 && tracks[best].shown < (int)F.poses.size()) {
            const Track &O = tracks[best];
            T.shown = O.shown; T.phase = O.phase; T.shown_clock = O.shown_clock;
            T.ease_len = O.ease_len; T.from = O.from; T.last = O.last; T.from_view = O.from_view; T.last_view = O.last_view;
            std::copy(O.from_floor, O.from_floor + 3, T.from_floor); std::copy(O.last_floor, O.last_floor + 3, T.last_floor);
            T.hold_ax = O.hold_ax; T.hold_ay = O.hold_ay;
            T.ease = T.ease_len > 0 ? std::min(1.0, O.ease + dt / T.ease_len) : 1.0;
            auto switch_to = [&](int to, bool enter) {   // (eased from what was drawn last, its place kept from the key entry now)
                const Pose &N = F.poses[to];
                if (!T.last.empty() && N.ease > 0) {
                    T.from = T.last;
                    T.from_view = T.last_view;
                    std::copy(T.last_floor, T.last_floor + 3, T.from_floor);
                    T.from_view.ax -= kx;
                    T.from_view.ay -= ky;
                    T.ease = 0;
                    T.ease_len = N.ease;
                }
                T.shown = to;
                T.phase = enter ? 1 : 0;
                T.shown_clock = enter ? N.enter_from : clock;
            };
            if (T.shown == p) {
                if (T.phase == 2) switch_to(p, false);   // (back before its leave was done)
                else if (T.phase == 1) {
                    T.shown_clock += P.enter_rate * dt;
                    if (T.shown_clock >= P.frame) T.phase = 0, T.shown_clock = clock;
                } else T.shown_clock = clock;
            } else {
                const Pose &Q = F.poses[T.shown];
                bool go = true;
                if (Q.leave_to >= 0 && Q.anim != P.anim && !T.last.empty()) {
                    if (T.phase != 2) {   // (its leave starts where it is drawn, kept there)
                        T.phase = 2;
                        T.hold_ax = T.last_view.ax - kx;
                        T.hold_ay = T.last_view.ay - ky;
                        if (Q.play > 0 && O.phase == 0) T.shown_clock = O.shown_clock;
                        else if (O.phase == 0) T.shown_clock = Q.frame;
                        if (!Q.hop.land.empty()) {   // (a hop's leave: its landing, from the ground up, eased into)
                            T.from = T.last;
                            T.from_view = T.last_view;
                            std::copy(T.last_floor, T.last_floor + 3, T.from_floor);
                            T.from_view.ax -= kx;
                            T.from_view.ay -= ky;
                            T.ease = 0;
                            T.ease_len = Q.ease;
                            T.shown_clock = 0;
                        }
                    }
                    T.shown_clock += Q.leave_rate * dt;
                    go = T.shown_clock >= Q.leave_to;
                }
                if (go) switch_to(p, P.enter_from >= 0 && Q.anim != P.anim);
            }
        }
        const Pose &D = F.poses[T.shown];
        track_of[c] = id;
        frames[c] = T.phase ? T.shown_clock : D.play > 0 ? T.shown_clock : D.frame;
        if (!D.hop.at.empty())   // (a jump or a landing plays once: held at its last frame, not round again)
            if (ModelSet *ms = F.model.empty() ? nullptr : model_set(F.model))
                if (const models::Anim *a = anim(*ms, T.phase == 2 && !D.hop.land.empty() ? D.hop.land : D.anim); a && a->frames > 0)
                    frames[c] = std::min(frames[c], (double)(a->frames - 1));
        for (uint64_t v : {(uint64_t)cands[c].fig, (uint64_t)cands[c].pose, (uint64_t)(int64_t)k.x, (uint64_t)(int64_t)k.y, (uint64_t)k.hf,
                           (uint64_t)(int64_t)std::llround(frames[c] * 64), (uint64_t)T.shown, (uint64_t)T.phase,
                           (uint64_t)(int64_t)std::llround(T.ease * 4096), (uint64_t)pal_of[cands[c].obj],
                           (uint64_t)(D.hop.at.empty() ? 0 : T.air)})
            mix(v);
        now.push_back(std::move(T));
        for (int i : chain_of[c])   // (a palette too: a part's colour may follow its sprite's -- Pose::tint, a Wiggler still as it turns)
            for (uint64_t v : {(uint64_t)(int64_t)out.objs[i].x, (uint64_t)(int64_t)out.objs[i].y, (uint64_t)out.objs[i].tile, (uint64_t)pal_of[i],
                               (uint64_t)(int64_t)std::llround(out.objs[i].turn * 16), (uint64_t)(int64_t)std::llround(out.objs[i].scale * 256)})
                mix(v);
    }
    tracks = std::move(now);
    // the figures as triangles (posed again only when something changed)
    const bool same = state == last_state && !out.verts.empty();
    if (!same) std::copy(kFigureLight, kFigureLight + 3, out.light), out.unshadowed = false, out.verts.clear(), out.zraw.clear(), out.vemi.clear(), out.vtint.clear(), out.vwater.clear(), out.mats.clear(), out.shadows.clear(), emit_pts.clear();
    std::map<std::tuple<const ModelSet *, uint32_t, const Pose *>, int> mat_base;   // (by model, glow and the pose's textures)
    const int nfig = (int)cands.size();
    // (a "depth" figure shares its depth with the nearest figure of another kind in its group, its key entry within 56
    //  DS pixels -- Yoshi and the box over him; the boxes among themselves stay one in front of the next)
    std::vector<int> partner(cands.size(), -1);
    std::vector<float> pair_rank(cands.size(), -1.0f);
    struct Span { size_t z0, z1, e0, e1; float rank; };   // (each figure's depths this frame, placed after: see below)
    std::vector<Span> spans;
    for (size_t c = 0; c < cands.size(); ++c) {
        const Figure &F = g_table.figures[cands[c].fig];
        if (F.depth.empty()) continue;
        const FigureFrame::Obj &a = out.objs[cands[c].obj];
        int bd = 57;
        for (size_t d = 0; d < cands.size(); ++d) {
            if (cands[d].fig == cands[c].fig || g_table.figures[cands[d].fig].depth != F.depth) continue;
            const FigureFrame::Obj &b = out.objs[cands[d].obj];
            const int dist = std::abs(a.x - b.x) + std::abs(a.y - b.y);
            if (dist < bd) { bd = dist; partner[c] = (int)d; }
        }
    }
    std::vector<models::MeshVert> vs;
    for (size_t c = 0; c < cands.size(); ++c) {
        const Figure &F = g_table.figures[cands[c].fig];
        Track &T = tracks[c];
        const Pose &P = F.poses[T.shown];   // (the pose drawn: the DS's, or one still leaving / entering)
        const FigureFrame::Obj &k = out.objs[cands[c].obj];
        ModelSet *ms = F.model.empty() ? nullptr : model_set(F.model);
        if ((!ms && !F.model.empty()) || pieces[c].empty()) continue;
        FigureFrame::Inst in;
        in.prio = k.prio;
        in.oam = k.n;
        in.front_pals = F.front_pals;
        in.owner = track_of[c];
        for (int i : pieces[c]) in.pieces.push_back(out.objs[i].n), out.piece[out.objs[i].n] = true;
        if (!ms) {   // an effect: its sprites' box (its particles' added below); none of its own triangles
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            for (int i : pieces[c]) {
                const FigureFrame::Obj &o = out.objs[i];
                x0 = std::min(x0, (float)o.x); y0 = std::min(y0, (float)o.y);
                x1 = std::max(x1, (float)(o.x + o.bw)); y1 = std::max(y1, (float)(o.y + o.bh));
            }
            in.box[0] = x0; in.box[1] = y0; in.box[2] = x1 - x0; in.box[3] = y1 - y0;
            if (fresh[c])
                for (const auto &[fx, size] : P.burst)
                    parts.burst(in.owner, fx, k.x + k.bw / 2.0f, k.y + k.bh / 2.0f, 0.0f, (float)((P.unit > 0 ? P.unit : 1.9) * size));
            out.insts.push_back(in);
            continue;
        }
        if (same) {   // (the boxes as they were)
            const size_t idx = out.insts.size();
            if (idx < prev_boxes.size()) std::copy(prev_boxes[idx].begin(), prev_boxes[idx].end(), in.box);
            if (idx < prev_vr.size()) in.v0 = prev_vr[idx][0], in.v1 = prev_vr[idx][1];
            out.insts.push_back(in);
            continue;
        }
        // (a model's materials, the textures the pose swaps in -- as the game's .btp does -- and its glow)
        auto add_mats = [&](ModelSet *set, const Pose &Q) {
            for (const models::Material *m : set->mats) {
                for (const auto &[mn, tn] : Q.tex) {
                    if (!m || m->name != mn) continue;
                    std::unique_ptr<models::Material> &sw = swapped[std::make_pair(m, tn)];
                    if (!sw) {
                        sw = std::make_unique<models::Material>();
                        // "name@rrggbb>rrggbb,...": the texture with those colours swapped, texel for texel -- the game's
                        // own picture under another palette (Tox Box's light-blue Yoshi: green's sheet in VS mode's
                        // light-blue colours, so the pack's light-blue art is found by its key)
                        const size_t at = tn.find('@');
                        const std::string nm = tn.substr(0, at);
                        // (from its own model first: Yoshi's head and body each have a "yoshi_all_16p" of their own)
                        const bool in_head = set->has_head && !set->head.mats.empty() && m >= set->head.mats.data() &&
                                             m < set->head.mats.data() + set->head.mats.size();
                        const models::Model &own = in_head ? set->head : set->body, &other = in_head ? set->body : set->head;
                        if (!own.texture(nm, *m, *sw) && !((in_head || set->has_head) && other.texture(nm, *m, *sw))) {
                            std::fprintf(stderr, "sm64ds: minigame models: no texture %s for %s\n", nm.c_str(), mn.c_str());
                            *sw = *m;
                        }
                        if (at != std::string::npos) {
                            std::vector<std::pair<uint32_t, uint32_t>> sub;
                            for (size_t q = at + 1; q + 13 <= tn.size(); q += 14)
                                sub.push_back({(uint32_t)std::strtoul(tn.substr(q, 6).c_str(), nullptr, 16),
                                               (uint32_t)std::strtoul(tn.substr(q + 7, 6).c_str(), nullptr, 16)});
                            for (size_t q = 0; q + 3 < sw->rgba.size(); q += 4) {
                                const uint32_t c = (uint32_t)sw->rgba[q] << 16 | (uint32_t)sw->rgba[q + 1] << 8 | sw->rgba[q + 2];
                                for (const auto &[f, t] : sub)
                                    if (c == f) { sw->rgba[q] = (uint8_t)(t >> 16); sw->rgba[q + 1] = (uint8_t)(t >> 8); sw->rgba[q + 2] = (uint8_t)t; break; }
                            }
                        }
                    }
                    m = sw.get();
                    break;
                }
                const models::Material *lm = P.emi ? lit_mat(m, P.emi) : m;
                const bool gm = (P.gain[0] != 1 || P.gain[1] != 1 || P.gain[2] != 1) &&
                                (P.gain_mats.empty() || (m && std::find(P.gain_mats.begin(), P.gain_mats.end(), m->name) != P.gain_mats.end()));
                out.mats.push_back(gm ? gained_mat(lm, P.gain) : lm);
            }
        };
        std::vector<std::pair<ModelSet *, int>> held;   // (its props: their models, the bone each is on)
        for (const Pose::Prop &pr : P.props) {
            ModelSet *hs = model_set(pr.model);
            const int hb = hs ? ms->body.bone(pr.bone) : -1;
            if (hs && hb >= 0) held.push_back({hs, hb});
        }
        const auto mkey = std::make_tuple((const ModelSet *)ms, P.emi, P.tex.empty() && P.props.empty() ? nullptr : &P);
        if (!mat_base.count(mkey)) {
            mat_base[mkey] = (int)out.mats.size();
            add_mats(ms, P);
            for (auto &h : held) add_mats(h.first, P);
        }
        const int mb = mat_base[mkey];
        {   // (its bones: the pose's, eased from the ones drawn before)
            std::vector<models::Local> tgt, cur;
            ms->body.locals(anim(*ms, T.phase == 2 && !P.hop.land.empty() ? P.hop.land : P.anim), frames[c], P.extras, tgt);
            if (!P.hold.empty()) {   // (its "hold" bones as at its own frame: the rest plays round them)
                std::vector<models::Local> at;
                ms->body.locals(anim(*ms, P.anim), P.frame, P.extras, at);
                for (const std::string &h : P.hold) {
                    const int bi = ms->body.bone(h);
                    if (bi >= 0 && (size_t)bi < tgt.size() && (size_t)bi < at.size()) tgt[bi] = at[bi];
                }
            }
            for (const Pose::Part &pt : P.parts) {   // (its "parts": those bones from another frame, or at rest)
                std::vector<models::Local> at;
                ms->body.locals(pt.anim.empty() ? nullptr : anim(*ms, pt.anim), pt.frame, {}, at);
                for (size_t bi = 0; bi < ms->body.bones.size() && bi < tgt.size() && bi < at.size(); ++bi)
                    for (const std::string &pre : pt.bones)
                        if (ms->body.bones[bi].name.rfind(pre, 0) == 0) { tgt[bi] = at[bi]; break; }
            }
            if (P.anim_mirror) ms->body.mirror_locals(tgt);
            const double w = P.linear ? T.ease : T.ease * T.ease * (3 - 2 * T.ease);   // (a "linear" pose: an even turn)
            if (w < 1 && T.from.size() == tgt.size()) {
                models::blend_locals(T.from, tgt, w, cur);
                T.last = std::move(cur);
            } else T.last = std::move(tgt);
            ms->body.pose_locals(T.last);
        }
        std::vector<const models::Model *> list{&ms->body};
        if (ms->has_head && ms->head_bone >= 0) {
            ms->head.pose(nullptr, 0, {});
            for (models::M4 &w : ms->head.world) w = models::m4_mul(w, ms->body.world[ms->head_bone]);
            if (!ms->tuck.empty()) {   // (folded to a point at the first's root: nothing drawn)
                const models::M4 at = ms->head.world[ms->tuck[0]];
                for (int t : ms->tuck) {
                    models::M4 &w = ms->head.world[t];
                    for (int a = 0; a < 3; ++a)
                        for (int c = 0; c < 3; ++c) w[a * 4 + c] = 0;
                    for (int c = 0; c < 3; ++c) w[12 + c] = at[12 + c];
                }
            }
            list.push_back(&ms->head);
        }
        {
            size_t hi = 0;
            for (const Pose::Prop &pr : P.props) {
                ModelSet *hs = model_set(pr.model);
                if (!hs || ms->body.bone(pr.bone) < 0 || hi >= held.size()) continue;
                models::Model &hm = held[hi].first->body;
                hm.pose(nullptr, 0, {});
                // (its place on the bone: turned x, y, z as a bone's, scaled, moved)
                models::Bone &b0 = hm.bones[0];
                for (int a = 0; a < 3; ++a) { b0.rot[a] = pr.rot[a] * 3.14159265358979 / 180.0; b0.tr[a] = pr.tr[a]; b0.sc[a] = pr.scale; }
                hm.pose(nullptr, 0, {});
                for (models::M4 &w : hm.world) w = models::m4_mul(w, ms->body.world[held[hi].second]);
                list.push_back(&hm);
                ++hi;
            }
        }
        const bool hf = P.flip && k.hf;
        models::View v;
        v.yaw = P.yaw; v.pitch = P.pitch; v.roll = P.roll; v.mirror = P.mirror != hf;
        v.k = P.k;
        v.persp = P.persp[0];
        std::copy(P.persp + 1, P.persp + 4, v.piv);
        const int kx = k.x + cands[c].gx, ky = k.y + cands[c].gy;
        v.ax = hf ? kx + k.w - P.ax : kx + P.ax;
        v.ay = ky + P.ay;
        if (!P.hop.at.empty() && T.phase != 2) {   // (up and down as thrown: one even arc over the DS's steps)
            const double u = std::min(1.0, (T.air + 1) / (P.hop.frames + 1));
            v.ay -= P.hop.rise * 4 * u * (1 - u);
        }
        if (k.aff) {   // (turned and scaled round the sprite's middle, as the DS turns its picture)
            const double t = k.turn * 3.14159265358979 / 180.0, lx = (P.ax - k.w / 2.0) * k.scale, ly = (P.ay - k.h / 2.0) * k.scale;
            v.ax = k.x + k.bw / 2.0 + lx * std::cos(t) - ly * std::sin(t);
            v.ay = k.y + k.bh / 2.0 + lx * std::sin(t) + ly * std::cos(t);
            v.roll = P.roll - k.turn;   // (the view's roll turns the other way round)
            v.k = P.k * k.scale;
        }
        if (T.phase == 2 && P.hop.land.empty()) {   // (a leave plays where the pose was)
            v.ax = kx + T.hold_ax;
            v.ay = ky + T.hold_ay;
        } else if (T.ease < 1 && !T.from.empty()) {   // (its view, size and place eased; a mirror image through edge on)
            const double w = P.linear ? T.ease : T.ease * T.ease * (3 - 2 * T.ease);   // (a "linear" pose: an even turn)
            const models::View &f = T.from_view;
            auto turn = [w](double a, double b) { return a + std::remainder(b - a, 360.0) * w; };
            v.yaw = turn(f.yaw, v.yaw);
            v.pitch = turn(f.pitch, v.pitch);
            v.roll = turn(f.roll, v.roll);
            v.k = f.k + (v.k - f.k) * w;
            v.ax = kx + f.ax + (v.ax - kx - f.ax) * w;
            v.ay = ky + f.ay + (v.ay - ky - f.ay) * w;
            const double s0 = (f.mirror ? -1 : 1) * f.xs, s1 = (v.mirror ? -1 : 1) * v.xs, sx = s0 + (s1 - s0) * w;
            v.mirror = sx < 0;
            v.xs = std::fabs(sx);
        }
        double floor[3] = {P.floor[0], P.floor[1], P.floor[2]};   // (its depth's 0: eased as its view -- Yoshi stepping out of the box)
        if ((T.phase != 2 || !P.hop.land.empty()) && T.ease < 1 && !T.from.empty()) {
            const double w = P.linear ? T.ease : T.ease * T.ease * (3 - 2 * T.ease);
            for (int q = 0; q < 3; ++q) floor[q] = T.from_floor[q] + (floor[q] - T.from_floor[q]) * w;
        }
        std::copy(floor, floor + 3, T.last_floor);
        T.last_view = v;
        models::project(list, v, vs);
        for (models::MeshVert &m : vs) m.mat += mb;
        // a linked body's segments: each its model, its sprite's turn and size, its round body's middle on its sprite's
        const size_t head_n = vs.size();
        struct Part { size_t v0, v1; int prio, n; };   // (the head and each segment: its verts, its sprite's place in the DS's order)
        std::vector<Part> parts{{0, head_n, k.prio, k.n}};
        std::vector<int> part_obj{(int)cands[c].obj};   // (each part's sprite)
        for (size_t li = 0; li < chain_of[c].size(); ++li) {
            const FigureFrame::Obj &o = out.objs[chain_of[c][li]];
            const Pose::Link *L = nullptr;
            for (const Pose::Link &l : P.chain) if (l.tile == o.tile) L = &l;
            ModelSet *bs = L ? model_set(L->model) : nullptr;
            if (!bs) continue;
            const Pose *TP = &P;   // (its textures: the pose's, or the one its palette names -- tint.pals)
            for (const auto &[pn, nm] : P.tint.pals)
                if (pn == pal_of[chain_of[c][li]])
                    for (const Pose &Q : F.poses) if (Q.name == nm) TP = &Q;
            const auto bkey = std::make_tuple((const ModelSet *)bs, P.emi, TP->tex.empty() ? nullptr : TP);
            if (!mat_base.count(bkey)) {
                mat_base[bkey] = (int)out.mats.size();
                add_mats(bs, *TP);
            }
            const int bb = mat_base[bkey];
            bs->body.pose(anim(*bs, L->anim), frames[c] + 5.0 * (double)(li + 1), {});   // (each segment a step behind the one before)
            models::View sv = v;
            if (!std::isnan(P.chain_view[0])) { sv.yaw = P.chain_view[0]; sv.pitch = P.chain_view[1]; }
            sv.roll = (std::isnan(P.chain_view[2]) ? P.roll : P.chain_view[2]) - o.turn;
            sv.k = P.k * o.scale;
            sv.ax = sv.ay = 0;
            std::vector<models::MeshVert> ps;
            models::project({&bs->body}, sv, ps);
            // (its round body: the billboard card's middle, size and depth)
            auto is_bill = [&](const models::MeshVert &m) { return m.mat >= 0 && (size_t)m.mat < bs->mats.size() && bs->mats[m.mat]->name.find("bill") != std::string::npos; };
            double cx = 0, cy = 0, cz = 0;
            int cn = 0;
            for (const models::MeshVert &m : ps) if (is_bill(m)) cx += m.x, cy += m.y, cz += m.z, ++cn;
            if (!cn) for (const models::MeshVert &m : ps) cx += m.x, cy += m.y, cz += m.z, ++cn;
            cx /= cn; cy /= cn; cz /= cn;
            double rr = 0;
            for (const models::MeshVert &m : ps) if (is_bill(m)) rr = std::max(rr, (double)std::max(std::fabs(m.x - cx), std::fabs(m.y - cy)));
            if (!L->spots.empty()) {   // (the game's spot disc turned round the ball to each of the DS marking's spots)
                const double kk = sv.k > 1e-9 ? sv.k : 1.0;
                auto is_spot = [&](int mat) { return mat >= 0 && (size_t)mat < bs->mats.size() && bs->mats[mat]->name.find("moyou") != std::string::npos; };
                auto rel = [&](const models::MeshVert &m, double d[3]) { d[0] = (m.x - cx) / kk; d[1] = (m.y - cy) / kk; d[2] = m.z - cz; };   // (model units, x right, y down, z the viewer)
                // (the discs: the spot triangles joined by shared corners -- each a few big ones round the ball; the template the largest)
                std::vector<size_t> st;
                for (size_t t = 0; t + 2 < ps.size(); t += 3) if (is_spot(ps[t].mat)) st.push_back(t);
                std::vector<size_t> grp(st.size());
                for (size_t i = 0; i < st.size(); ++i) grp[i] = i;
                auto root = [&](size_t i) { while (grp[i] != i) i = grp[i] = grp[grp[i]]; return i; };
                for (size_t i = 0; i < st.size(); ++i)
                    for (size_t j = i + 1; j < st.size(); ++j) {
                        bool share = false;
                        for (int a = 0; a < 3 && !share; ++a)
                            for (int b = 0; b < 3 && !share; ++b) {
                                const models::MeshVert &p = ps[st[i] + a], &q = ps[st[j] + b];
                                share = std::fabs(p.x - q.x) < 0.01 && std::fabs(p.y - q.y) < 0.01 && std::fabs(p.z - q.z) < 0.01;
                            }
                        if (share) grp[root(i)] = root(j);
                    }
                std::map<size_t, std::vector<size_t>> discs;
                for (size_t i = 0; i < st.size(); ++i) discs[root(i)].push_back(st[i]);
                const std::vector<size_t> *tm = nullptr;
                for (const auto &kv : discs) if (!tm || kv.second.size() > tm->size()) tm = &kv.second;
                if (tm) {
                    double a[3] = {0, 0, 0};   // (the template's direction: its corners' together)
                    for (size_t t : *tm)
                        for (int q = 0; q < 3; ++q) {
                            double d[3];
                            rel(ps[t + q], d);
                            const double n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) + 1e-9;
                            for (int c = 0; c < 3; ++c) a[c] += d[c] / n;
                        }
                    const double an = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]) + 1e-9;
                    for (double &q : a) q /= an;
                    // (each big triangle cut fine, so the disc follows the dome rather than cutting under it)
                    constexpr int N = 8;
                    std::vector<models::MeshVert> tmpl;
                    for (size_t t : *tm) {
                        const models::MeshVert &A = ps[t], &B = ps[t + 1], &C = ps[t + 2];
                        auto at = [&](int i, int j) {
                            const float wb = (float)i / N, wc = (float)j / N, wa = 1 - wb - wc;
                            models::MeshVert m = A;
                            m.x = wa * A.x + wb * B.x + wc * C.x; m.y = wa * A.y + wb * B.y + wc * C.y; m.z = wa * A.z + wb * B.z + wc * C.z;
                            m.u = wa * A.u + wb * B.u + wc * C.u; m.v = wa * A.v + wb * B.v + wc * C.v;
                            m.r = wa * A.r + wb * B.r + wc * C.r; m.g = wa * A.g + wb * B.g + wc * C.g; m.b = wa * A.b + wb * B.b + wc * C.b;
                            return m;
                        };
                        for (int i = 0; i < N; ++i)
                            for (int j = 0; i + j < N; ++j) {
                                tmpl.push_back(at(i, j)); tmpl.push_back(at(i + 1, j)); tmpl.push_back(at(i, j + 1));
                                if (i + j + 1 < N) { tmpl.push_back(at(i + 1, j)); tmpl.push_back(at(i + 1, j + 1)); tmpl.push_back(at(i, j + 1)); }
                            }
                    }
                    std::vector<models::MeshVert> keep;
                    for (size_t t = 0; t + 2 < ps.size(); t += 3)
                        if (!is_spot(ps[t].mat)) for (int q = 0; q < 3; ++q) keep.push_back(ps[t + q]);
                    // (the dome the 3D pass makes of the round card -- build.cpp's: its picture's disc, 0.9 of its radius
                    // high in the middle, 1 - rho^2 toward the rim -- the spots laid on it, as the game's sit on its ball)
                    double Rd = rr / kk;
                    for (const models::MeshVert &m : ps)
                        if (is_bill(m)) {
                            const models::Material &bm = *bs->mats[m.mat];
                            if (bm.rgba.empty() || bm.w <= 0 || bm.h <= 0) break;
                            auto opaque = [&](double fu, double fv) {   // (-1..1 across the picture)
                                const int x = std::clamp((int)((fu + 1) * 0.5 * bm.w), 0, bm.w - 1), y = std::clamp((int)((fv + 1) * 0.5 * bm.h), 0, bm.h - 1);
                                return bm.rgba[((size_t)y * bm.w + x) * 4 + 3] >= 0x80;
                            };
                            double rs = 0;
                            for (int k = 0; k < 32; ++k) {
                                double r = 0.5;
                                while (r < 1.1 && opaque(std::cos(k * 0.19635) * r, std::sin(k * 0.19635) * r)) r += 0.005;
                                rs += r;
                            }
                            Rd *= std::clamp(rs / 32 - 0.015, 0.5, 1.0);
                            break;
                        }
                    // (the spots take a share of the ball's painted light where they sit -- the flat
                    // spots should take a bit of the shading from the body below. The ball card's light runs down its
                    // picture; read as each row's mean brightness, smoothed (a quadratic: no DS colour steps), from
                    // the card's own triangles at the spot's corner. Each corner's light baked: the shader's own for the
                    // material (emission + ambient + diffuse x the figures' light on the ball card), times
                    // 1 - kSpotShade (1 - L / L middle), L / L middle at most 1 -- a spot as now down to the ball's
                    // middle, shaded below it; drawn unlit with it -- the lit path lights a triangle with one
                    // diffuse, which stepped across the spot)
                    constexpr double kSpotShade = 0.6;
                    double spot_dif[3] = {1, 1, 1}, spot_amb[3] = {0.5, 0.5, 0.5}, spot_emi[3] = {0, 0, 0}, Lf[3];
                    if (!tm->empty()) {
                        const models::Material &sm = *bs->mats[ps[(*tm)[0]].mat];
                        auto c5 = [](uint32_t c, double *o) { for (int q = 0; q < 3; ++q) o[q] = ((c >> (5 * q)) & 31) / 31.0; };
                        c5(sm.difamb & 0x7FFF, spot_dif); c5((sm.difamb >> 16) & 0x7FFF, spot_amb); c5((sm.specemi >> 16) & 0x7FFF, spot_emi);
                    }
                    {
                        const double ln = std::sqrt((double)kFigureLight[0] * kFigureLight[0] + (double)kFigureLight[1] * kFigureLight[1] +
                                                    (double)kFigureLight[2] * kFigureLight[2]);
                        for (int q = 0; q < 3; ++q) Lf[q] = kFigureLight[q] / ln;
                    }
                    std::vector<size_t> bt;
                    for (size_t t = 0; t + 2 < ps.size(); t += 3) if (is_bill(ps[t])) bt.push_back(t);
                    double lq[3] = {0, 0, 0}, ltop = 0;   // (brightness by the picture's v, 0..1: lq0 + lq1 v + lq2 v^2)
                    if (!bt.empty()) {
                        const models::Material &bm = *bs->mats[ps[bt[0]].mat];
                        double S[5] = {0, 0, 0, 0, 0}, T[3] = {0, 0, 0};
                        for (int y = 0; bm.w > 0 && y < bm.h; ++y) {
                            double sum = 0;
                            int n = 0;
                            for (int x = 0; x < bm.w; ++x) {
                                const uint8_t *px = &bm.rgba[((size_t)y * bm.w + x) * 4];
                                if (px[3] >= 0x80) sum += 0.3 * px[0] + 0.59 * px[1] + 0.11 * px[2], ++n;
                            }
                            if (n < 2) continue;
                            const double vv = (y + 0.5) / bm.h, l = sum / n;
                            double p = 1;
                            for (int e = 0; e < 5; ++e) { S[e] += p; if (e < 3) T[e] += l * p; p *= vv; }
                        }
                        // (least squares: the normal equations, 3 x 3)
                        double M[3][4] = {{S[0], S[1], S[2], T[0]}, {S[1], S[2], S[3], T[1]}, {S[2], S[3], S[4], T[2]}};
                        bool ok = S[0] > 3;
                        for (int i = 0; ok && i < 3; ++i) {
                            int pr = i;
                            for (int r = i + 1; r < 3; ++r) if (std::fabs(M[r][i]) > std::fabs(M[pr][i])) pr = r;
                            std::swap(M[i], M[pr]);
                            if (std::fabs(M[i][i]) < 1e-12) { ok = false; break; }
                            for (int r = 0; r < 3; ++r)
                                if (r != i) { const double f = M[r][i] / M[i][i]; for (int c = i; c < 4; ++c) M[r][c] -= f * M[i][c]; }
                        }
                        if (ok) {
                            for (int i = 0; i < 3; ++i) lq[i] = M[i][3] / M[i][i];
                            ltop = lq[0] + lq[1] * 0.5 + lq[2] * 0.25;   // (the card's middle: where the DS's flat spots sit)
                        }
                    }
                    auto spot_light = [&](double x, double y) {   // (1: the ball's middle or brighter; at the card's v under x, y)
                        if (ltop <= 1) return 1.0;
                        double best = -1e9, bv = 0.5;
                        for (size_t t : bt) {
                            const models::MeshVert &A = ps[t], &B = ps[t + 1], &C = ps[t + 2];
                            const double d = (B.y - C.y) * (A.x - C.x) + (C.x - B.x) * (A.y - C.y);
                            if (std::fabs(d) < 1e-9) continue;
                            const double wa = ((B.y - C.y) * (x - C.x) + (C.x - B.x) * (y - C.y)) / d;
                            const double wb = ((C.y - A.y) * (x - C.x) + (A.x - C.x) * (y - C.y)) / d, wc = 1 - wa - wb;
                            const double in = std::min({wa, wb, wc});   // (the triangle it is most inside)
                            if (in > best) best = in, bv = wa * A.v + wb * B.v + wc * C.v;
                        }
                        bv = std::clamp(bv, 0.0, 1.0);
                        return std::clamp((lq[0] + lq[1] * bv + lq[2] * bv * bv) / ltop, 0.0, 1.0);
                    };
                    double card_d = 1.0;   // (the figures' light on the ball card: its corners' normals together, eye space x, -y, z)
                    {
                        double bn[3] = {0, 0, 0};
                        for (size_t t : bt) for (int q = 0; q < 3; ++q) bn[0] += ps[t + q].nx, bn[1] -= ps[t + q].ny, bn[2] += ps[t + q].nz;
                        const double bl = std::sqrt(bn[0] * bn[0] + bn[1] * bn[1] + bn[2] * bn[2]);
                        if (bl > 1e-6) card_d = std::max(0.0, (Lf[0] * bn[0] + Lf[1] * bn[1] + Lf[2] * bn[2]) / bl);
                    }
                    const double zk = kk / (v.k > 1e-9 ? v.k : kk);   // (depth: the figure's scale, the segment's x and y)
                    const double tr = o.turn * 3.14159265358979 / 180.0, ct = std::cos(tr), sn = std::sin(tr);
                    for (const std::array<double, 3> &sd : L->spots) {
                        // (the sprite's frame to the screen's: y down, turned as the sprite)
                        const double lx = sd[0], ly = -sd[1];
                        const double b[3] = {lx * ct - ly * sn, lx * sn + ly * ct, sd[2]};
                        // (Rodrigues: a onto b)
                        double ax[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
                        const double s = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]), c = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
                        double R[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
                        if (s > 1e-9) {
                            for (double &q : ax) q /= s;
                            const double K[9] = {0, -ax[2], ax[1], ax[2], 0, -ax[0], -ax[1], ax[0], 0};
                            double K2[9];
                            for (int i = 0; i < 3; ++i)
                                for (int j = 0; j < 3; ++j) K2[i * 3 + j] = K[i * 3] * K[j] + K[i * 3 + 1] * K[3 + j] + K[i * 3 + 2] * K[6 + j];
                            for (int i = 0; i < 9; ++i) R[i] += s * K[i] + (1 - c) * K2[i];
                        } else if (c < 0) {   // (straight the other way: half a turn round any axis across a)
                            double u[3] = {-a[1], a[0], 0};
                            if (std::fabs(a[2]) > 0.9) { u[0] = 0; u[1] = -a[2]; u[2] = a[1]; }
                            const double un = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
                            for (int i = 0; i < 3; ++i)
                                for (int j = 0; j < 3; ++j) R[i * 3 + j] = 2 * u[i] * u[j] / (un * un) - (i == j ? 1 : 0);
                        }
                        for (models::MeshVert m : tmpl) {
                            double p[3], q[3];
                            rel(m, p);
                            const double pn = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) + 1e-9;
                            for (int i = 0; i < 3; ++i) q[i] = (R[i * 3] * p[0] + R[i * 3 + 1] * p[1] + R[i * 3 + 2] * p[2]) / pn;   // (its direction)
                            m.nx = (float)q[0]; m.ny = (float)q[1]; m.nz = (float)q[2];   // (the ball's own: the dome's normals are a sphere's)
                            for (double &w : q) w *= Rd;
                            const double rho = std::min(1.0, std::hypot(q[0], q[1]) / std::max(Rd, 1e-6));
                            if (q[2] > 0) q[2] = Rd * (0.9 * (1 - rho * rho) + 0.03);   // (on the dome, a hair above)
                            m.x = (float)(cx + q[0] * kk); m.y = (float)(cy + q[1] * kk); m.z = (float)(cz + q[2] * zk);
                            {   // (the corner's light: the ball card's where it sits -- its shading is painted, top to bottom;
                                // the spot's own dome normals would light it from the upper left, darker to the lower right)
                                const double d = card_d;
                                const double pl = 1.0 - kSpotShade * (1.0 - spot_light(m.x, m.y));
                                double lc[3];
                                for (int q = 0; q < 3; ++q) lc[q] = std::min(1.0, spot_emi[q] + spot_amb[q] + spot_dif[q] * d) * pl;
                                m.r *= (float)lc[0]; m.g *= (float)lc[1]; m.b *= (float)lc[2];
                                m.baked = (float)pl;
                            }
                            keep.push_back(m);
                        }
                    }
                    ps.swap(keep);
                }
            }
            // (sized to the DS's ball, round its middle: x, y and depth alike)
            const double sc = P.chain_radius > 0 && rr > 0.5 ? P.chain_radius * o.scale / rr : 1.0;
            const float X = (float)(o.x + o.bw / 2.0), Y = (float)(o.y + o.bh / 2.0);
            for (models::MeshVert &m : ps) {
                m.x = X + (float)((m.x - cx) * sc);
                m.y = Y + (float)((m.y - cy) * sc);
                m.z = (float)(cz + (m.z - cz) * sc);
                m.mat += bb;
            }
            parts.push_back({vs.size(), vs.size() + ps.size(), o.prio, o.n});
            vs.insert(vs.end(), ps.begin(), ps.end());
            part_obj.push_back(chain_of[c][li]);
        }
        // each part's colour from its own sprite's palette (Pose::tint): head and segments as the DS shows them
        std::vector<uint32_t> vtint(vs.size(), 0);
        if (P.tint.entry >= 0)
            for (size_t pi = 0; pi < parts.size() && pi < part_obj.size(); ++pi) {
                const int ob = part_obj[pi];
                bool own = false;   // (drawn with its own pose's textures: no tint)
                for (const auto &pp : P.tint.pals) own = own || pp.first == pal_of[ob];
                if (own) continue;
                const uint32_t a = 0x05000200u + (uint32_t)e * 0x400u + (uint32_t)pal_of[ob] * 32u + 2u * (uint32_t)P.tint.entry;
                const uint32_t c5 = mem[a] | mem[a + 1] << 8;
                const double col[3] = {(c5 & 31) / 31.0, ((c5 >> 5) & 31) / 31.0, ((c5 >> 10) & 31) / 31.0};
                double r[3], lo = 1.0;
                for (int q = 0; q < 3; ++q) {
                    r[q] = P.tint.from[q] > 8 ? std::clamp(col[q] * 255.0 / P.tint.from[q], 0.0, 1.0) : -1;
                    if (r[q] >= 0) lo = std::min(lo, r[q]);
                }
                uint32_t t = 0;
                for (int q = 0; q < 3; ++q) t |= (uint32_t)std::lround((r[q] < 0 ? lo : r[q]) * 255.0) << (16 - 8 * q);   // (a colour it has none of: as its least)
                if (t == 0xFFFFFFu) continue;
                for (size_t q = parts[pi].v0; q < parts[pi].v1; ++q) {
                    const int mi = vs[q].mat;
                    if (mi < 0 || (size_t)mi >= out.mats.size() || !out.mats[mi]) continue;
                    const std::string &mn = out.mats[mi]->name;
                    for (const std::string &want : P.tint.mats)
                        if (mn.compare(0, want.size(), want) == 0) { vtint[q] = t; break; }
                }
            }
        if (P.tint.blend.entry >= 0 && head_n >= 3) {   // the head's blend (Pose::Tint::Blend): Wiggler's nose
            const Pose::Tint::Blend &B = P.tint.blend;
            const Pose *BQ = nullptr;
            for (const Pose &Q : F.poses) if (Q.name == B.pose) BQ = &Q;
            const uint32_t a = 0x05000200u + (uint32_t)e * 0x400u + (uint32_t)pal_of[part_obj[0]] * 32u + 2u * (uint32_t)B.entry;
            const uint32_t c5 = mem[a] | mem[a + 1] << 8;
            const double col[3] = {(c5 & 31) * 255 / 31.0, ((c5 >> 5) & 31) * 255 / 31.0, ((c5 >> 10) & 31) * 255 / 31.0};
            double num = 0, den = 0;
            for (int q = 0; q < 3; ++q) num += (col[q] - B.from[q]) * (B.to[q] - B.from[q]), den += (B.to[q] - B.from[q]) * (B.to[q] - B.from[q]);
            const double w = den > 0 ? std::clamp(num / den, 0.0, 1.0) : 0.0;   // (how far along: 0 this pose's, 1 that one's)
            if (BQ && w > 0.01) {
                const auto qkey = std::make_tuple((const ModelSet *)ms, P.emi, BQ->tex.empty() ? nullptr : BQ);
                if (!mat_base.count(qkey)) {
                    mat_base[qkey] = (int)out.mats.size();
                    add_mats(ms, *BQ);
                    for (auto &h : held) add_mats(h.first, *BQ);
                }
                const int qb = mat_base[qkey];
                auto texel = [](const models::Material *m, float u, float v, double c[3]) {   // (repeated / mirrored as the material's)
                    if (!m || m->rgba.empty() || m->w <= 0 || m->h <= 0) return false;
                    auto wrap = [](float t, int n, bool rep, bool flip) {
                        int i = (int)std::floor(t * n);
                        if (!rep) return std::clamp(i, 0, n - 1);
                        const int per = flip ? 2 * n : n;
                        i = ((i % per) + per) % per;
                        return i >= n ? per - 1 - i : i;
                    };
                    const int x = wrap(u, m->w, m->rs, m->fs), y = wrap(v, m->h, m->rt, m->ft);
                    const uint8_t *p = &m->rgba[((size_t)y * m->w + x) * 4];
                    for (int q = 0; q < 3; ++q) c[q] = p[q] / 255.0;
                    return true;
                };
                for (size_t q = 0; q + 2 < head_n; q += 3) {
                    const int mi = vs[q].mat, qi = qb + (mi - mb);
                    if (mi < mb || mi < 0 || (size_t)mi >= out.mats.size() || qi < 0 || (size_t)qi >= out.mats.size() || !out.mats[mi]) continue;
                    bool want = false;
                    for (const std::string &nm : B.mats) want = want || out.mats[mi]->name.compare(0, nm.size(), nm) == 0;
                    if (!want) continue;
                    double c0[3] = {0, 0, 0}, c1[3] = {0, 0, 0};
                    bool dark = true;
                    for (int k2 = 0; k2 < 3 && dark; ++k2) {
                        double t0[3], t1[3];
                        if (!texel(out.mats[mi], vs[q + k2].u, vs[q + k2].v, t0) || !texel(out.mats[qi], vs[q + k2].u, vs[q + k2].v, t1)) { dark = false; break; }
                        dark = 0.3 * t0[0] + 0.59 * t0[1] + 0.11 * t0[2] < B.dark;
                        for (int ch = 0; ch < 3; ++ch) c0[ch] += t0[ch] / 3, c1[ch] += t1[ch] / 3;
                    }
                    if (!dark) continue;
                    uint32_t t = 0;
                    for (int ch = 0; ch < 3; ++ch) {
                        const double want_c = c0[ch] + (c1[ch] - c0[ch]) * w;
                        t |= (uint32_t)std::lround((c1[ch] > 0.02 ? std::clamp(want_c / c1[ch], 0.0, 1.0) : 1.0) * 255.0) << (16 - 8 * ch);
                    }
                    for (int k2 = 0; k2 < 3; ++k2) vs[q + k2].mat = qi, vtint[q + k2] = t;
                }
            }
        }
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (const models::MeshVert &m : vs) {
            x0 = std::min(x0, m.x); x1 = std::max(x1, m.x);
            y0 = std::min(y0, m.y); y1 = std::max(y1, m.y);
            z0 = std::min(z0, m.z); z1 = std::max(z1, m.z);
        }
        if (F.light[0] != 0 || F.light[1] != 0 || F.light[2] != 0)
            for (int q = 0; q < 3; ++q) out.light[q] = (float)F.light[q];
        if (!F.self_shadow) out.unshadowed = true;
        if (F.shadow.ref >= 0 && !vs.empty()) {   // its own shadow (mg_figures.h "shadow")
            FigureFrame::Shadow sh;
            sh.rgb = F.shadow.rgb;
            sh.alpha = (float)F.shadow.alpha;
            cast_shadow(F.poses[F.shadow.ref], k.aff ? k.turn : 0.0, v, F.shadow.light, vs, sh.xy);
            for (size_t q = 0; q + 1 < sh.xy.size(); q += 2) {
                x0 = std::min(x0, sh.xy[q]); x1 = std::max(x1, sh.xy[q]);
                y0 = std::min(y0, sh.xy[q + 1]); y1 = std::max(y1, sh.xy[q + 1]);
            }
            if (sh.xy.size() >= 6) out.shadows.push_back(std::move(sh));
        }
        // a linked body's head and segments one over another in the DS's sprite order, each wholly in front of the next
        // (side by side at one depth, neighbouring balls cut into each other halfway, a spot near
        // the cut showing through the next ball, and a ball's top over the head; the DS draws each a flat sprite over or
        // under the next). After the shadow: cast from where the parts really are
        if (parts.size() > 1) {
            std::stable_sort(parts.begin(), parts.end(), [](const Part &a, const Part &b) { return a.prio != b.prio ? a.prio < b.prio : a.n < b.n; });
            float below = 1e9f;   // (the deepest of the parts placed: larger z nearer)
            for (const Part &pt : parts) {
                float hi = -1e9f, lo = 1e9f;
                for (size_t q = pt.v0; q < pt.v1; ++q) hi = std::max(hi, vs[q].z), lo = std::min(lo, vs[q].z);
                const float d = below < 1e8f && hi > below - 0.5f ? hi - below + 0.5f : 0.0f;
                for (size_t q = pt.v0; q < pt.v1; ++q) vs[q].z -= d;
                below = std::min(below, lo - d);
            }
            z0 = 1e9f; z1 = -1e9f;
            for (const models::MeshVert &m : vs) z0 = std::min(z0, m.z), z1 = std::max(z1, m.z);
        }
        // (nearer: smaller; the front figure in front of the next -- a figure and its "depth" partner in one place, each's depth
        //  from its floor point, so they hide each other where they meet: Yoshi inside the Tox Box as it tips off him)
        float rank = (float)out.insts.size(), zero = z1, band = 0;
        if (partner[c] >= 0) {
            if (pair_rank[partner[c]] >= 0) rank = pair_rank[partner[c]];
            pair_rank[c] = rank;
            const double y = v.yaw * 3.14159265358979 / 180, p = v.pitch * 3.14159265358979 / 180;
            zero = (float)(-std::cos(p) * std::sin(y) * T.last_floor[0] + std::sin(p) * T.last_floor[1] + std::cos(p) * std::cos(y) * T.last_floor[2]);
            band = 32.0f;
        }
        const size_t zs = out.zraw.size(), es = emit_pts.size();
        for (models::MeshVert &m : vs) {
            const float zr = (m.z - zero) * (float)v.k - band;   // (the model's own depth, DS pixels toward the viewer)
            out.zraw.push_back(zr);   // (each figure behind the one before: placed below)
            m.z = band > 0 ? (rank + 0.05f + 0.9f * std::clamp(-zr / 128.0f, 0.0f, 1.0f)) / (float)nfig
                           : (rank + 0.05f + 0.9f * (z1 - m.z) / std::max(1e-6f, z1 - z0)) / (float)nfig;
        }
        in.v0 = out.verts.size();
        out.verts.insert(out.verts.end(), vs.begin(), vs.end());
        in.v1 = out.verts.size();
        out.vemi.insert(out.vemi.end(), vs.size(), P.emi);
        out.vtint.resize(in.v0, 0);
        out.vtint.insert(out.vtint.end(), vtint.begin(), vtint.end());
        out.vwater.insert(out.vwater.end(), vs.size(),
                          FigureFrame::Water{std::isnan(P.water_y) ? NAN : (float)(k.y + P.water_y), (float)P.water_alpha, (float)P.water_soft});
        for (const Pose::Emit &em : P.emit) {   // (the effects' places: as the model is posed, in its depth)
            double q[3];
            if (models::bone_point(ms->body, ms->body.bone(em.bone), v, em.off, q))
                emit_pts.push_back({in.owner, em.fx, (float)q[0], (float)q[1], (float)((q[2] - zero) * v.k - band), (float)(v.k * em.size)});
        }
        spans.push_back({zs, out.zraw.size(), es, emit_pts.size(), rank});
        x0 = std::floor(x0) - 1; y0 = std::floor(y0) - 1; x1 = std::ceil(x1) + 1; y1 = std::ceil(y1) + 1;
        in.box[0] = x0; in.box[1] = y0; in.box[2] = x1 - x0; in.box[3] = y1 - y0;
        out.insts.push_back(in);
    }
    // each figure's depths behind the one before's, none shared (a figure and its "depth" partner one): its nearest a
    // DS pixel behind the deepest of the one before -- so two figures never cut into each other where they overlap,
    // however deep each is (a Tox Box seen corner on: ~100 DS pixels); all of it squeezed into 850 DS pixels (the
    // shadows' depth, behind them all) if more
    if (!spans.empty()) {
        std::map<float, std::pair<float, float>> slot;   // rank -> its depths' range
        for (const Span &sp : spans)
            for (size_t i = sp.z0; i < sp.z1; ++i) {
                auto it = slot.emplace(sp.rank, std::make_pair(1e9f, -1e9f)).first;
                it->second.first = std::min(it->second.first, out.zraw[i]);
                it->second.second = std::max(it->second.second, out.zraw[i]);
            }
        std::map<float, float> off;
        float deep = 0;   // (the deepest so far, placed)
        bool first = true;
        for (const auto &[r, mm] : slot) {
            const float o = first ? mm.second : mm.second - deep + 1.0f;   // (its nearest: a DS pixel behind)
            off[r] = o;
            deep = mm.first - o;
            first = false;
        }
        const float squeeze = deep < -850.0f ? -850.0f / deep : 1.0f;
        for (const Span &sp : spans) {
            const float o = off.count(sp.rank) ? off[sp.rank] : 0.0f;
            for (size_t i = sp.z0; i < sp.z1; ++i) out.zraw[i] = (out.zraw[i] - o) * squeeze;
            for (size_t i = sp.e0; i < sp.e1; ++i) emit_pts[i].z = (emit_pts[i].z - o) * squeeze;
        }
        if (const char *dl = std::getenv("SM64DS_MG_DEPTH_LOG"))   // (each figure: frame, engine, its slot, screen box, depths)
            if (FILE *fp = std::fopen(dl, "a")) {
                for (size_t q = 0; q < spans.size(); ++q) {
                    const Span &sp = spans[q];
                    float zn = 1e9f, zx = -1e9f, bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
                    for (size_t i = sp.z0; i < sp.z1; ++i) {
                        zn = std::min(zn, out.zraw[i]); zx = std::max(zx, out.zraw[i]);
                        bx0 = std::min(bx0, out.verts[i].x); bx1 = std::max(bx1, out.verts[i].x);
                        by0 = std::min(by0, out.verts[i].y); by1 = std::max(by1, out.verts[i].y);
                    }
                    if (sp.z1 > sp.z0)
                        std::fprintf(fp, "%u %d %g %.2f %.2f %.2f %.2f %.3f %.3f\n", hp.frame, engine, sp.rank, bx0, by0, bx1, by1, zn, zx);
                }
                std::fclose(fp);
            }
    }
    if (!effects(mem, hp, out, same, state)) return;
    static const bool trace = std::getenv("SM64DS_MG_MODEL_TRACE") != nullptr;
    if (trace)
        for (size_t c = 0; c < cands.size() && c < out.insts.size(); ++c) {
            const FigureFrame::Inst &in = out.insts[c];
            const FigureFrame::Obj &k = out.objs[cands[c].obj];
            std::fprintf(stderr, "mgfig %u: %c %s pose %s f %.2f key %d,%d%s box %.0f,%.0f %.0fx%.0f\n", hp.frame, "AB"[e],
                         g_table.figures[cands[c].fig].model.c_str(), g_table.figures[cands[c].fig].poses[cands[c].pose].name.c_str(), frames[c],
                         k.x, k.y, k.hf ? " flipped" : "", in.box[0], in.box[1], in.box[2], in.box[3]);
        }
}

// the effects: the held emitters (each figure's, as last posed), on to this frame, their cards; each figure's box
// widened to its particles' reach. False: nothing new to draw
bool MgFigures::effects(const uint8_t *mem, const HiresPresent &hp, FigureFrame &out, bool same, uint64_t state) {
    for (const EmitPt &q : emit_pts) parts.hold(q.owner, q.fx, q.x, q.y, q.z, q.unit);
    parts.step(mem, hp.frame);
    out.ptris.clear();
    out.pmats.clear();
    std::map<uint64_t, std::array<float, 4>> pbox;
    parts.cards(out.ptris, out.pmats, pbox);
    // effects whose figure is gone (a blast's smoke once its last sprite has gone, a fuse's once its Bob-omb went off):
    // a box of their own, at the figure's last place among the sprites -- not cut to the other figures' boxes where
    // they pass over them, nor gone with the last of them
    for (const FigureFrame::Inst &in : out.insts)
        if (!in.pieces.empty()) owner_place[in.owner] = {in.prio, in.oam};
    for (const auto &[ow, b] : pbox) {
        bool shown = false;
        for (const FigureFrame::Inst &in : out.insts) shown = shown || in.owner == ow;
        const auto pl = owner_place.find((uint32_t)ow);
        if (shown || pl == owner_place.end()) continue;
        FigureFrame::Inst in;
        in.prio = pl->second[0];
        in.oam = pl->second[1];
        in.owner = (uint32_t)ow;
        in.box[0] = std::floor(b[0]); in.box[1] = std::floor(b[1]);
        in.box[2] = std::ceil(b[2]) - in.box[0]; in.box[3] = std::ceil(b[3]) - in.box[1];
        out.insts.push_back(in);
    }
    for (auto it = owner_place.begin(); it != owner_place.end();) {   // (forgotten once it shows nothing)
        bool live = pbox.count(it->first) > 0;
        for (const FigureFrame::Inst &in : out.insts) live = live || in.owner == it->first;
        it = live ? std::next(it) : owner_place.erase(it);
    }
    if (out.insts.empty() || (out.verts.empty() && out.ptris.empty())) { last_state = 0; return false; }
    float ux0 = 1e9f, uy0 = 1e9f, ux1 = -1e9f, uy1 = -1e9f;
    prev_boxes.clear();
    prev_vr.clear();
    for (FigureFrame::Inst &in : out.insts) {
        prev_boxes.push_back({in.box[0], in.box[1], in.box[2], in.box[3]});
        prev_vr.push_back({in.v0, in.v1});
        auto pb = pbox.find(in.owner);   // (its particles' reach)
        if (pb != pbox.end()) {
            const float x0 = std::min(in.box[0], std::floor(pb->second[0])), y0 = std::min(in.box[1], std::floor(pb->second[1]));
            const float x1 = std::max(in.box[0] + in.box[2], std::ceil(pb->second[2])), y1 = std::max(in.box[1] + in.box[3], std::ceil(pb->second[3]));
            in.box[0] = x0; in.box[1] = y0; in.box[2] = x1 - x0; in.box[3] = y1 - y0;
        }
        ux0 = std::min(ux0, in.box[0]); uy0 = std::min(uy0, in.box[1]);
        ux1 = std::max(ux1, in.box[0] + in.box[2]); uy1 = std::max(uy1, in.box[1] + in.box[3]);
    }
    out.on = true;
    out.box[0] = ux0; out.box[1] = uy0; out.box[2] = ux1 - ux0; out.box[3] = uy1 - uy0;
    if (same && out.ptris.empty()) return false;
    out.gen = ++g_table.gen;   // (one count for every engine's and renderer's: a screen's picture is redrawn when it changes)
    last_state = state;
    return true;
}

// no figure on the screen now: their effects still play out (the last blast's smoke)
void MgFigures::figures_gone(const uint8_t *mem, const HiresPresent &hp, FigureFrame &out) {
    emit_pts.clear();
    if (!parts.any()) { owner_place.clear(); return; }
    out.verts.clear(), out.zraw.clear(), out.vemi.clear(), out.vtint.clear(), out.vwater.clear(), out.mats.clear(), out.shadows.clear();
    effects(mem, hp, out, false, 0);
}

void figure_proj(float P[16]) {
    std::fill(P, P + 16, 0.0f);
    const float n = 1.0f, f = 1200.0f;
    P[0] = 1.0f / (DS_W / 2.0f * kEyeUnit);
    P[5] = 1.0f / (DS_H / 2.0f * kEyeUnit);
    P[10] = -2.0f / (f - n);
    P[14] = -(f + n) / (f - n);
    P[15] = 1.0f;
}

namespace {

// A figure triangle half in water (a pose's "water"): cut along the screen's rows into what lies above the soft edge
// (as it was), slices across the edge and what lies below, each slice see-through by its middle's depth into the water
// (the DS's polygon alpha, 31 steps; front faces only, so a solid model shows the background through it, not its own
// inside). The figures' view is orthographic (w 1), so every value runs straight across the screen and a cut
// vertex is the plain mix of the two it lies between.
void water_cut(const HiresTri &t, const FigureFrame::Water &w, std::vector<HiresTri> &out) {
    struct P { float a[13]; float c[4]; };   // x y z w u v ex ey ez nx ny nz (a[12] spare), colour channels
    P tv[3];
    for (int k = 0; k < 3; ++k) {
        const float a[13] = {t.x[k], t.y[k], t.z[k], t.w[k], t.u[k], t.v[k], t.ex[k], t.ey[k], t.ez[k], t.nx[k], t.ny[k], t.nz[k], 0};
        std::copy(a, a + 13, tv[k].a);
        for (int ch = 0; ch < 4; ++ch) tv[k].c[ch] = (float)((t.color[k] >> (24 - 8 * ch)) & 0xFF);
    }
    const float half = w.soft * 0.5f, top = w.y - half, bot = w.y + half;
    float ylo = std::min({t.y[0], t.y[1], t.y[2]}), yhi = std::max({t.y[0], t.y[1], t.y[2]});
    if (yhi <= top) { out.push_back(t); return; }
    // the bands: above the edge (alpha 1), slices of the edge (at most 8 a DS pixel, so a slice is under a pixel of a 8x
    // picture), below it (the water's)
    std::vector<std::pair<float, float>> cuts;   // (each band's top and its alpha; the last runs on down)
    cuts.push_back({-1e9f, 1.0f});
    if (w.soft > 0) {
        const int n = std::clamp((int)std::ceil(w.soft * 8), 1, 64);
        for (int s = 0; s < n; ++s) {
            const float f = (s + 0.5f) / n, e = f * f * (3 - 2 * f);
            cuts.push_back({top + w.soft * s / n, 1.0f + (w.alpha - 1.0f) * e});
        }
    }
    cuts.push_back({bot, w.alpha});
    auto mix = [](const P &p, const P &q, float s) {
        P r;
        for (int i = 0; i < 13; ++i) r.a[i] = p.a[i] + (q.a[i] - p.a[i]) * s;
        for (int i = 0; i < 4; ++i) r.c[i] = p.c[i] + (q.c[i] - p.c[i]) * s;
        return r;
    };
    // (Sutherland-Hodgman against one row: keep the side y >= Y (below) or y < Y (above))
    auto clip = [&](const std::vector<P> &in, float Y, bool below) {
        std::vector<P> o;
        for (size_t i = 0; i < in.size(); ++i) {
            const P &a = in[i], &b = in[(i + 1) % in.size()];
            const bool ia = below ? a.a[1] >= Y : a.a[1] < Y, ib = below ? b.a[1] >= Y : b.a[1] < Y;
            if (ia) o.push_back(a);
            if (ia != ib) o.push_back(mix(a, b, (Y - a.a[1]) / (b.a[1] - a.a[1])));
        }
        return o;
    };
    for (size_t b = 0; b < cuts.size(); ++b) {
        const float y0 = cuts[b].first, y1 = b + 1 < cuts.size() ? cuts[b + 1].first : 1e9f;
        if (y1 <= ylo || y0 >= yhi) continue;
        std::vector<P> poly(tv, tv + 3);
        if (y0 > ylo) poly = clip(poly, y0, true);
        if (poly.size() >= 3 && y1 < yhi) poly = clip(poly, y1, false);
        if (poly.size() < 3) continue;
        const uint32_t al = (uint32_t)std::clamp((int)std::lround(cuts[b].second * 31), 1, 31);
        HiresTri o = t;
        o.polyattr = (t.polyattr & ~(31u << 16)) | al << 16;
        if (al < 31) o.polyattr = (o.polyattr & ~0xC0u) | 0x80u;   // (front faces only)
        o.part = 0;
        for (size_t k = 1; k + 1 < poly.size(); ++k) {   // (a fan)
            const P *v3[3] = {&poly[0], &poly[k], &poly[k + 1]};
            for (int j = 0; j < 3; ++j) {
                const float *a = v3[j]->a;
                o.x[j] = a[0]; o.y[j] = a[1]; o.z[j] = a[2]; o.w[j] = a[3]; o.u[j] = a[4]; o.v[j] = a[5];
                o.ex[j] = a[6]; o.ey[j] = a[7]; o.ez[j] = a[8]; o.nx[j] = a[9]; o.ny[j] = a[10]; o.nz[j] = a[11];
                uint32_t c = 0;
                for (int ch = 0; ch < 4; ++ch) c |= (uint32_t)std::clamp((int)std::lround(v3[j]->c[ch]), 0, 255) << (24 - 8 * ch);
                o.color[j] = c;
            }
            out.push_back(o);
        }
    }
}

}  // namespace

bool figure_shape(const FigureFrame &f, int x, int y, int w, int h, const uint8_t *shape, int &ox, int &oy, int &ow, int &oh,
                  uint8_t *out, int M, int kMaxW, int kMaxH, int sub) {
    sub = std::clamp(sub, 1, 4);
    const int GW = DS_W * sub, GH = DS_H * sub;
    if (!f.on || w <= 0 || h <= 0) return false;
    auto bit = [&](int i) { return (shape[i >> 3] >> (i & 7)) & 1; };
    int total = 0;
    for (int i = 0; i < w * h; ++i) total += bit(i);
    if (!total) return false;
    // the figure whose box holds most of the traced pixels (at least half of them)
    int best = -1, best_n = 0;
    for (size_t n = 0; n < f.insts.size(); ++n) {
        const FigureFrame::Inst &in = f.insts[n];
        if (in.v1 <= in.v0 || in.v1 > f.verts.size()) continue;
        int c = 0;
        for (int yy = 0; yy < h; ++yy)
            for (int xx = 0; xx < w; ++xx) {
                const float px = x + xx + 0.5f, py = y + yy + 0.5f;
                if (bit(yy * w + xx) && px >= in.box[0] && py >= in.box[1] && px < in.box[0] + in.box[2] && py < in.box[1] + in.box[3]) ++c;
            }
        if (c > best_n) best_n = c, best = (int)n;
    }
    if (best < 0 || best_n * 2 < total) return false;
    const FigureFrame::Inst &in = f.insts[best];
    if (static const bool tr = std::getenv("SM64DS_MG_TRACE") != nullptr; tr)
        std::fprintf(stderr, "figure_shape: inst %d of %zu, %d of %d traced dots, verts %zu-%zu, box %.0f,%.0f %.0fx%.0f\n", best,
                     f.insts.size(), best_n, total, in.v0, in.v1, in.box[0], in.box[1], in.box[2], in.box[3]);
    // its triangles filled at the DS's dots (a dot's middle inside)
    static thread_local std::vector<uint8_t> grid;
    grid.assign((size_t)GW * GH, 0);
    int x0 = GW, y0 = GH, x1 = -1, y1 = -1;
    for (size_t i = in.v0; i + 2 < in.v1; i += 3) {
        const models::MeshVert &a = f.verts[i], &b = f.verts[i + 1], &c = f.verts[i + 2];
        const models::Material *tm = a.mat >= 0 && (size_t)a.mat < f.mats.size() ? f.mats[a.mat] : nullptr;
        const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (std::fabs(area) < 1e-6f) continue;
        const int tx0 = std::max(0, (int)std::floor(std::min({a.x, b.x, c.x}) * sub)), tx1 = std::min(GW - 1, (int)std::ceil(std::max({a.x, b.x, c.x}) * sub));
        const int ty0 = std::max(0, (int)std::floor(std::min({a.y, b.y, c.y}) * sub)), ty1 = std::min(GH - 1, (int)std::ceil(std::max({a.y, b.y, c.y}) * sub));
        for (int py = ty0; py <= ty1; ++py)
            for (int px = tx0; px <= tx1; ++px) {
                const float qx = (px + 0.5f) / sub, qy = (py + 0.5f) / sub;
                const float w0 = ((b.x - qx) * (c.y - qy) - (c.x - qx) * (b.y - qy)) / area;
                const float w1 = ((c.x - qx) * (a.y - qy) - (a.x - qx) * (c.y - qy)) / area;
                if (w0 < 0 || w1 < 0 || w0 + w1 > 1) continue;
                if (tm && !tm->rgba.empty() && tm->w > 0 && tm->h > 0) {   // (a picture on a card -- Wiggler's balls: its own outline)
                    const float w2 = 1 - w0 - w1;
                    auto wrap = [](float t, int n, bool rep, bool mir) {
                        float q = t * n;
                        if (rep) {
                            const float p2 = mir ? 2.0f * n : (float)n;
                            q = std::fmod(q, p2); if (q < 0) q += p2;
                            if (mir && q >= n) q = p2 - 1 - q;
                        }
                        return std::clamp((int)std::floor(q), 0, n - 1);
                    };
                    const int tx = wrap(w0 * a.u + w1 * b.u + w2 * c.u, tm->w, tm->rs, tm->fs);
                    const int ty = wrap(w0 * a.v + w1 * b.v + w2 * c.v, tm->h, tm->rt, tm->ft);
                    if (tm->rgba[((size_t)ty * tm->w + tx) * 4 + 3] < 0x40) continue;
                }
                grid[(size_t)py * GW + px] = 1;
                x0 = std::min(x0, px); y0 = std::min(y0, py); x1 = std::max(x1, px); y1 = std::max(y1, py);
            }
    }
    if (x1 < 0) return false;
    // (not grown: the line's dark rim laid over the 3D pass's soft edge -- grown, the edge's blend with what lies behind
    //  showed as a fringe against the white, lime round a Wiggler on the clover)
    const int G = 0;
    static thread_local std::vector<uint8_t> grown;
    grown.assign(grid.size(), 0);
    for (int py = std::max(0, y0 - G); py <= std::min(GH - 1, y1 + G); ++py)
        for (int px = std::max(0, x0 - G); px <= std::min(GW - 1, x1 + G); ++px) {
            bool on = false;
            for (int dy = -G; dy <= G && !on; ++dy)
                for (int dx = -G; dx <= G && !on; ++dx) {
                    const int qx = px + dx, qy = py + dy;
                    on = dx * dx + dy * dy <= G * G && qx >= 0 && qy >= 0 && qx < GW && qy < GH && grid[(size_t)qy * GW + qx];
                }
            grown[(size_t)py * GW + px] = on;
        }
    // its corner on a whole dot, M dots round
    const int dx0 = (int)std::floor((double)(x0 - G) / sub) - M, dy0 = (int)std::floor((double)(y0 - G) / sub) - M;
    const int dx1 = (int)std::ceil((double)(x1 + G + 1) / sub) + M, dy1 = (int)std::ceil((double)(y1 + G + 1) / sub) + M;
    if (dx1 - dx0 > kMaxW || dy1 - dy0 > kMaxH) return false;
    ox = dx0; oy = dy0; ow = (dx1 - dx0) * sub; oh = (dy1 - dy0) * sub;
    std::memset(out, 0, (size_t)(kMaxW * kMaxH * sub * sub + 7) / 8);
    for (int py = std::max(0, dy0 * sub); py < std::min(GH, dy1 * sub); ++py)
        for (int px = std::max(0, dx0 * sub); px < std::min(GW, dx1 * sub); ++px)
            if (grown[(size_t)py * GW + px]) {
                const int i = (py - dy0 * sub) * ow + (px - dx0 * sub);
                out[i >> 3] |= (uint8_t)(1u << (i & 7));
            }
    return true;
}

void figure_tris(const FigureFrame &f, std::vector<HiresTri> &out) {
    out.clear();
    if (!f.on || f.verts.size() != f.zraw.size()) return;
    const float n = 1.0f, fr = 1200.0f;
    auto c8 = [](float v) { return (uint32_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
    auto rgb = [&](float r, float g, float b) { return c8(r) << 16 | c8(g) << 8 | c8(b); };
    out.reserve(f.verts.size() / 3);
    for (size_t i = 0; i + 2 < f.verts.size(); i += 3) {
        HiresTri t{};
        const models::Material *m = f.verts[i].mat >= 0 && (size_t)f.verts[i].mat < f.mats.size() ? f.mats[f.verts[i].mat] : nullptr;
        const bool textured = m && !m->rgba.empty() && m->w > 0 && m->h > 0;
        t.tex = textured ? (uint32_t)f.verts[i].mat : ~0u;
        // (repeat and flip s/t as the material's; the format the DS's direct colour, a cut-out's edges its colour 0)
        t.teximage = textured ? (m->rs ? 0x10000u : 0) | (m->rt ? 0x20000u : 0) | (m->fs ? 0x40000u : 0) | (m->ft ? 0x80000u : 0) | 7u << 26 : 0;
        // the material's lights (light 0 here) and sides, modulated, solid, its own polygon ID; a billboard's (a Bob-omb's
        // body) unlit as the game draws it -- the 3D pass makes such a round card a dome
        const uint32_t mpa = m ? m->polyattr : 0x1C0u;
        const bool lit = (mpa & 0xF) != 0 && f.verts[i].baked < 0;   // (baked: its light already in its colour)
        t.polyattr = (lit ? 0x1u : 0u) | ((mpa & 0xC0u) ? (mpa & 0xC0u) : 0xC0u) | 31u << 16 | (uint32_t)(40 + (i / 3) % 8) << 24;
        t.vp = 0xBFFF0000u;   // (x 0, y 0, 256 x 192)
        for (int k = 0; k < 3; ++k) {
            const models::MeshVert &v = f.verts[i + k];
            const float ez = (f.zraw[i + k] - 60.0f) * kEyeUnit;
            t.x[k] = v.x; t.y[k] = v.y;
            t.z[k] = std::clamp((-ez - n) / (fr - n), 0.0f, 1.0f);
            t.w[k] = 1.0f;
            t.ex[k] = (v.x - DS_W / 2.0f) * kEyeUnit;
            t.ey[k] = (DS_H / 2.0f - v.y) * kEyeUnit;
            t.ez[k] = ez;
            t.nx[k] = v.nx; t.ny[k] = -v.ny; t.nz[k] = v.nz;
            t.u[k] = textured ? v.u * m->w : 0;
            t.v[k] = textured ? v.v * m->h : 0;
            t.color[k] = 0xFF000000u | (lit ? rgb(v.r * 0.85f, v.g * 0.85f, v.b * 0.85f) : rgb(v.r, v.g, v.b));
        }
        // the material's diffuse, ambient and emission (RGB555 each; untextured or none: the vertex colour's)
        auto c555 = [&](uint32_t c) { return rgb((c & 31) / 31.0f, ((c >> 5) & 31) / 31.0f, ((c >> 10) & 31) / 31.0f); };
        const models::MeshVert &v = f.verts[i];
        if (m) {
            t.dif = c555(m->difamb & 0x7FFF);
            t.amb = c555((m->difamb >> 16) & 0x7FFF);
            t.emi = c555((m->specemi >> 16) & 0x7FFF);
        } else {
            t.dif = rgb(v.r, v.g, v.b);
            t.emi = 0;
            t.amb = rgb(v.r * 0.45f, v.g * 0.45f, v.b * 0.45f);
            t.emi = 0;
        }
        if (i < f.vtint.size() && f.vtint[i]) {   // (its sprite's colour: Pose::tint -- the light's colours and the vertex's times it)
            const uint32_t tc = f.vtint[i];
            auto mulc = [tc](uint32_t c) {
                uint32_t o = c & 0xFF000000u;
                for (int sh = 0; sh < 24; sh += 8) o |= (((c >> sh) & 0xFF) * ((tc >> sh) & 0xFF) + 127) / 255 << sh;
                return o;
            };
            for (uint32_t &cc : t.color) cc = mulc(cc);
            t.dif = mulc(t.dif); t.amb = mulc(t.amb);
        }
        if (i < f.vemi.size() && f.vemi[i]) {   // (the pose's glow: the brighter of it and the material's own)
            uint32_t e = 0;
            for (int sh = 0; sh < 24; sh += 8) e |= std::max((t.emi >> sh) & 0xFF, (f.vemi[i] >> sh) & 0xFF) << sh;
            t.emi = e;
        }
        if (i < f.vwater.size() && !std::isnan(f.vwater[i].y)) water_cut(t, f.vwater[i], out);
        else out.push_back(t);
    }
    for (size_t s = 0; s < f.shadows.size(); ++s) {   // the figures' own shadows: one fan each, flat, unlit, behind them all
        const FigureFrame::Shadow &sh = f.shadows[s];
        const size_t nv = sh.xy.size() / 2;
        if (nv < 3) continue;
        HiresTri t{};
        t.tex = ~0u;
        t.teximage = 0;
        const uint32_t al = (uint32_t)std::clamp((int)std::lround(sh.alpha * 31), 1, 31);
        t.polyattr = 0xC0u | al << 16 | (uint32_t)(48 + s % 8) << 24;   // (no lights, both sides, its own polygon ID)
        t.vp = 0xBFFF0000u;
        t.dif = t.amb = t.emi = 0;
        const float ez = (-900.0f - 60.0f) * kEyeUnit;   // (behind every figure)
        for (size_t q = 1; q + 1 < nv; ++q) {
            const size_t c3[3] = {0, q, q + 1};
            for (int k = 0; k < 3; ++k) {
                const float x = sh.xy[c3[k] * 2], y = sh.xy[c3[k] * 2 + 1];
                t.x[k] = x; t.y[k] = y;
                t.z[k] = std::clamp((-ez - n) / (fr - n), 0.0f, 1.0f);
                t.w[k] = 1.0f;
                t.ex[k] = (x - DS_W / 2.0f) * kEyeUnit;
                t.ey[k] = (DS_H / 2.0f - y) * kEyeUnit;
                t.ez[k] = ez;
                t.nx[k] = 0; t.ny[k] = 0; t.nz[k] = 1;
                t.u[k] = t.v[k] = 0;
                t.color[k] = 0xFF000000u | sh.rgb;
            }
            out.push_back(t);
        }
    }
    for (HiresTri t : f.ptris) {   // the effects' cards (their textures after the models')
        if (t.tex != ~0u) t.tex += (uint32_t)f.mats.size();
        out.push_back(t);
    }
}

}  // namespace scene

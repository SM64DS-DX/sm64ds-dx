// The scene build's triangles (scene_build.h): each one of the frame made into vertices and batches, in two passes, the
// solid ones and then the see-through ones; round sprites, railings and the snow about a player's feet with them.
#include "core/scene/scene_build.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include "core/ds.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/pack/pack.h"
#include "core/scene/level_look.h"
#include "core/settings/settings.h"

using namespace pack;

namespace scene {

namespace {
// the title menu's buttons (the pack's key: the size folded in)
constexpr uint64_t kTitleButtonsKey = 0x3cd201cde4f982f8ull ^ (128ull << 48) ^ (128ull << 56);

void unpack_rgb(uint32_t c, float *o) {
    o[0] = ((c >> 16) & 0xFF) / 255.0f; o[1] = ((c >> 8) & 0xFF) / 255.0f; o[2] = (c & 0xFF) / 255.0f;
}

// A wipe's mask at the lens -- a course's closing shape, a door's circle: black, polygon ID 0, whole alpha, the
// window its texture's clear part, at the near plane. On the DS a whole-alpha pixel of it is drawn solid,
// depth and all, so nothing drawn after shows through; here it was see-through to depth, and the sea, drawn
// after it, lay over the black -- the islands black shapes on a bright sea as the course closed
bool is_lens_mask(const HiresTri &tr, uint32_t alpha, bool textured, int shadow) {
    if (alpha != 31 || ((tr.polyattr >> 24) & 63) != 0 || !textured || shadow) return false;
    bool black = true, at_lens = true;
    for (int k = 0; k < 3; ++k) {
        black &= (tr.color[k] & 0xFFFFFFu) == 0;
        at_lens &= -tr.ez[k] > 0.0f && -tr.ez[k] < 1.5f;   // (flat at the near plane, however far it reaches sideways)
    }
    static const bool no_lens = std::getenv("SM64DS_NO_LENS_MASK") != nullptr;
    return black && at_lens && !no_lens;
}

// a puff of dust or smoke near the camera: faded by the game (its alpha under 31), a polygon ID of its own,
// textured (the smoke's picture), small (under 80 view units across), not a shadow, within 30 of the camera
// (tri_shade fades it at the lens). (Not a door's closing circle: black, whole alpha, ID 0, its edge the
// texture's -- a mask at the lens; faded, the circle was gone)
// (unlit only -- the game's particles, its dust and smoke, carry no light; a lit model the game fades -- Peach
// at 28 of 31 in the intro, by the camera -- went to a faint ghost)
bool is_near_puff(const HiresTri &tr, uint32_t alpha, bool textured, int shadow) {
    static const bool no_puff_fade = std::getenv("SM64DS_NO_PUFF_FADE") != nullptr;   // debugging: as before
    if (!(alpha < 31 && ((tr.polyattr >> 24) & 63) != 0 && (tr.polyattr & 0xF) == 0 && textured && !shadow && !no_puff_fade)) return false;
    float span = 0, nearest = 1e9f;
    for (int k = 0; k < 3; ++k) {
        const int k1 = (k + 1) % 3;
        span = std::max(span, std::sqrt((tr.ex[k1] - tr.ex[k]) * (tr.ex[k1] - tr.ex[k]) + (tr.ey[k1] - tr.ey[k]) * (tr.ey[k1] - tr.ey[k]) + (tr.ez[k1] - tr.ez[k]) * (tr.ez[k1] - tr.ez[k])));
        nearest = std::min(nearest, std::sqrt(tr.ex[k] * tr.ex[k] + tr.ey[k] * tr.ey[k] + tr.ez[k] * tr.ez[k]));
    }
    return span < 80.0f && nearest < 30.0f + span;
}

}  // namespace

// What each of the picture's textures is known for (TexIs), and its mean colour
void SceneBuild::read_textures() {
    tex_is.assign(keys.size(), 0);
    tex_mean.assign(keys.size(), 0x808080u);
    const auto &players = g_player_tex.empty() ? _fs.matid_keys : _fs.player_keys;
    for (size_t i = 0; i < keys.size(); ++i) {
        const uint64_t k = keys[i];
        const auto fe = _fs.fence_by_key.find(k);
        const auto sv = _fs.tex_sieve.find(k);
        uint32_t is = 0;
        if (fe != _fs.fence_by_key.end() && fe->second.ok) is |= kFenceTex;
        if (sv != _fs.tex_sieve.end() && sv->second) is |= kSieve;
        if (players.count(k)) is |= kPlayer;
        if (_fs.tree_keys.count(k)) is |= kTree;
        if (_fs.leaf_keys.count(k)) is |= kLeaf;
        if (_fs.grass.grass_tex.count(k)) is |= kGrassTex;
        if (_fs.grass.grass_masks.count(k)) is |= kGrassPart;
        if (_fs.hedge_tex.count(k)) is |= kHedge;
        if (_fs.soft_keys.count(k)) is |= kSoft;
        if (_fs.thick_keys.count(k)) is |= kThick;
        if (_fs.fade_edges.count(k)) is |= kFadeEdge;
        if (_fs.seabed_keys.count(k)) is |= kSeabed;
        tex_is[i] = is;
        if (const auto ta = _fs.tex_avg.find(k); ta != _fs.tex_avg.end()) tex_mean[i] = ta->second;
    }
}

// A triangle's area on the DS's screen, its sign its winding.
// A triangle at the camera (a corner on the near plane, w tiny): its screen corners run to tens of thousands and
// the winding from them is not to be trusted -- a wall right by the camera dropped as facing away for a frame,
// the level's fake outside and its black showing (the lobby's corner by the front doors). Its facing
// from its eye-space corners instead, in the screen's sense (eye_wind_sign: learned from ordinary triangles)
float SceneBuild::drawn_area(const HiresTri &tr) const {
    float area = (tr.x[1] - tr.x[0]) * (tr.y[2] - tr.y[0]) - (tr.y[1] - tr.y[0]) * (tr.x[2] - tr.x[0]);
    if (std::min({tr.w[0], tr.w[1], tr.w[2]}) < 0.25f && eye_wind_sign != 0) {
        const float a0 = tr.ex[1] - tr.ex[0], a1 = tr.ey[1] - tr.ey[0], a2 = tr.ez[1] - tr.ez[0];
        const float b0 = tr.ex[2] - tr.ex[0], b1 = tr.ey[2] - tr.ey[0], b2 = tr.ez[2] - tr.ez[0];
        const float n0 = a1 * b2 - a2 * b1, n1 = a2 * b0 - a0 * b2, n2 = a0 * b1 - a1 * b0;
        const float f = -(n0 * tr.ex[0] + n1 * tr.ey[0] + n2 * tr.ez[0]);
        if (std::fabs(f) > 1e-9f && std::fabs(area) >= 1e-6f) area = std::fabs(area) * (f * eye_wind_sign > 0 ? 1.0f : -1.0f);
    }
    return area;
}

void SceneBuild::take_triangles() {
    for (int pass = 0; pass < 2; ++pass) {
        for (uint32_t i = 0; i < tri_count; ++i) take_triangle(t[i], i, pass);
        if (pass == 0) heap_about_soles();
        build_fences(pass);
    }
}

// One triangle in the pass it belongs to: noted for what it means to the scene, then, if the camera sees it, drawn.
void SceneBuild::take_triangle(const HiresTri &tr, uint32_t i, int pass) {
    const uint32_t pa = tr.polyattr, alpha = (pa >> 16) & 31, mode = (pa >> 4) & 3;
    if (alpha == 0) return;                         // wireframe
    if (mode == 3 && skip_blobs) return;
    if (tracing && skip_for_debug(pa)) return;
    const uint32_t fmt = (tr.teximage >> 26) & 7;
    const bool textured = tr.tex != ~0u;
    const int shadow = mode == 3 ? (((pa >> 24) & 0x3F) == 0 ? 1 : 2) : 0;
    const bool body_dots = hide_ids && !shadow && (hide_ids >> ((pa >> 24) & 63) & 1) && body_d(tr) < 12.0f;   // (a player the camera stands in: find_players_to_hide)
    if (body_dots && body_keep < 0.1f) return;   // (none below a tenth: a scatter of dots over the view is no help)
    const bool translucent = shadow || alpha < 31 || (textured && (fmt == 1 || fmt == 6));
    if (translucent != (pass == 1)) return;
    const uint64_t key = textured ? keys[tr.tex] : 0;
    const int mat = textured && !shadow ? material[tr.tex] : 0;
    const uint32_t is = textured ? is_of(tr) : 0;
    TriNow now{tr, i, pa, alpha, key, mat, shadow, textured, translucent, body_dots};
    now.is = is;
    now.lens_mask = translucent && is_lens_mask(tr, alpha, textured, shadow);
    now.near_puff = is_near_puff(tr, alpha, textured, shadow);

    // the solid world and what lies in it: whichever way the triangle faces the camera
    if (textured && note_sky(tr)) return;
    if (tracing) trace_where(tr);
    static const bool cover_pieces = std::getenv("SM64DS_COVER_PIECES") != nullptr;   // comparisons: the pieces as covers, as before
    if (pass == 0 && !translucent && !shadow && grass_here && (!tr.part || cover_pieces)) add_cover(tr, textured);   // (a piece the near plane cut: its whole, from the cut list)
    // the ray tracer's solid triangles: every one, whichever way it faces the camera, edge
    // on to it or behind it -- the light sees the scene from elsewhere. (Taken after the
    // camera's culling, a character's shadow lost the faces turned from the camera: the
    // top and underside of a head seen side-on, rays from the ground passing through.)
    // The sky's own pieces stay out too, the dome (class 6) and what hangs on it -- a moon, a
    // sun, cloud cards: they move with the camera, so as solid objects ~90000 units across they
    // shifted every shadow as the view turned and tilted, and one such triangle wrecked the ray
    // tracer's tree (Big Boo's Haunt's moon: 47 ms a frame looking its way). Nothing in a level
    // has an edge anywhere near 3000 view units (24000 game units).
    if (textured && !translucent && material[tr.tex] == 6) {   // the sky's colour, for reflections of it off the screen
        const uint32_t sc = tri_col(tr, true);
        for (int j = 0; j < 3; ++j) _fs.sky_sum[j] += ((sc >> (16 - 8 * j)) & 0xFF) / 255.0f;
        _fs.sky_sum[3] += 1;
    }
    take_rt(tr, textured, translucent, shadow);
    if (tracing && !translucent && !shadow) trace_rt_held(tr);
    const float area = drawn_area(tr);
    if (_fs.acoustic_on && pass == 0 && !shadow && mat != 6 && _fs.acoustic_acc.size() < 9 * 60000) note_acoustic(tr);
    if (mat == 3 || mat == 5 || mat == 8) note_sound(tr, mat);
    // a fence: its strip, drawn solid instead (build_fences) -- taken before the camera's culling (as the
    // ray tracer's triangles are): a panel facing away or beside the camera still casts its
    // shadow. (After it, tilting the camera turned whole panels of Big Boo's Haunt's cage --
    // and their shadows -- on and off.) The strips are solid 3D, seen from either side.
    if ((is & kFenceTex) && !shadow && !flat_fences && std::fabs(area) >= 1e-9f && take_fence(tr, key, translucent)) return;
    if (mat == 3 && g_set.ambience && std::fabs(area) >= 1e-9f) note_water(tr);

    // the camera's culling
    if (std::fabs(area) < 1e-6f) return;
    // a rounded model's triangle turned away still goes on: by its edge, part of its rounded
    // surface turns toward the camera (a rim rolling over, a cuff over the glove), and only
    // the pieces facing the camera are drawn -- of every rounded triangle alike. (Dropped
    // whole, holes opened along the outlines; a flat copy behind plugged them, and showed
    // through as folds where the surface curved in, Peach's sleeve.)
    const bool culled = area > 0 ? !(pa & 0x40) : !(pa & 0x80);
    const bool back_curve = culled && pn_on && rounded[i];
    // Grass on ground turned from the camera (the far side of a crest): none -- grass_vs shrinks blades to nothing as
    // their ground turns edge-on, so nothing pops when it turns away. Grown there, it stood along the crest as an obvious
    // line. SM64DS_GRASS_BACK=1 (comparisons): grown there too
    static const bool grass_back = std::getenv("SM64DS_GRASS_BACK") && std::atoi(std::getenv("SM64DS_GRASS_BACK")) != 0;
    if (culled && !back_curve && grass_back && grass_on && pass == 0 && textured && !translucent && (is & kGrassTex) &&
        tr.w[0] > 0 && tr.w[1] > 0 && tr.w[2] > 0)
        grass_tris.push_back(i);
    if (culled && !back_curve) return;
    if (tr.w[0] <= 0 || tr.w[1] <= 0 || tr.w[2] <= 0) return;
    static const bool no_sky = std::getenv("SM64DS_NO_SKY") != nullptr;   // debugging: the scene without its sky dome
    if (no_sky && mat == 6) return;
    // the title menu on one screen: its wrench (the DS's Options -- the port's Audio menu has its Sound) not drawn;
    // it is the top-right corner of the buttons' texture (128x128), the triangles sampling there left out
    if (static const bool wt = std::getenv("SM64DS_WRENCH_TRACE") != nullptr; wt && tr.tex < keys.size() && keys[tr.tex] == kTitleButtonsKey)   // (debugging)
        std::fprintf(stderr, "wrench %u: hide %d uv %.1f,%.1f %.1f,%.1f %.1f,%.1f\n", hp->frame, (int)hide_wrench, tr.u[0], tr.v[0], tr.u[1], tr.v[1], tr.u[2], tr.v[2]);
    if (hide_wrench && tr.tex < keys.size() && keys[tr.tex] == kTitleButtonsKey &&
        (tr.u[0] + tr.u[1] + tr.u[2]) / 3 >= 98.0f && (tr.v[0] + tr.v[1] + tr.v[2]) / 3 <= 34.0f) return;   // (8x8-texel quads: u 96..128, v 0..32)
    // the first-person look: his own model not drawn (the camera is in his head) -- a lit
    // model's triangle wholly within ~200 units of his middle. Still in the ray tracer: his
    // shadow stays on the ground.
    if (look_hide && (pa & 0xF)) {
        bool near_him = true;
        for (int k = 0; k < 3 && near_him; ++k)
            near_him = fhyp(tr.ex[k] - look_mid[0], fhyp(tr.ey[k] - look_mid[1], tr.ez[k] - look_mid[2])) < 26.0f;
        if (near_him) return;
    }
    const bool solid_ground = pass == 0 && textured && !translucent;
    const bool seabed = kelp_on && solid_ground && (is & kSeabed) && mat != 3 && mat != 6 && on_seabed(tr, key);
    if (grass_on && solid_ground && ((is & kGrassTex) || (tufts_on && (is & kSoft)) || seabed))
        grass_tris.push_back(i);
    if (grass_on && solid_ground && (is & kHedge)) hedge_tris.push_back(i);
    if (drift_on && solid_ground && (is & kSoft) && drift.size() < 600) note_drift(tr);
    if (!back_curve && g_set.ambience && pass == 0 && !shadow) {
        if (mat == 7) note_motes(tr);
        else if (cave_on && mat != 6 && mat != 3 && !translucent) note_cave(tr);   // (not the sky's dome; not water: not a floor to grow on)
    }
    if ((sink_weather == 1 || sink_weather == 2) && textured && !shadow && !translucent && (is & kSoft)) note_soft_ground(tr, key, mat);
    if (g_set.ambience && !shadow && !back_curve && (mat == lava_class || (_fs.lava_glow_stage && !translucent))) note_glow(tr, mat == lava_class);
    if (g_set.ambience && mat == lava_class) note_lava(tr);
    if (g_set.ambience && (mat == 8 || mat == lava_class)) note_light(tr, mat);   // (flames are see-through: drawn in the second pass)

    draw_triangle(now, area, back_curve);
}

// The triangle into the picture: its batch, its corners as they are drawn, and the shape it is drawn as.
void SceneBuild::draw_triangle(const TriNow &now, float area, bool back_curve) {
    const HiresTri &tr = now.tr;
    const uint32_t pa = now.pa;
    const uint64_t key = now.key;
    const int mat = now.mat, shadow = now.shadow;
    const bool textured = now.textured, translucent = now.translucent;
    // A widescreen title menu: a background the full width of the DS's screen (the menu's
    // tiled logos, a fill; flat to the screen) carries on to the wide screen's edges; a backdrop
    // picture reaching past both of the DS's edges (the file boards' castle in its clouds) is
    // stretched across it -- widen_title. (What stands in front, the boards, stays as it is.)
    const auto reach = textured && !wide_reach.empty() ? wide_reach.find(key) : wide_reach.end();
    const bool backdrop = reach != wide_reach.end() && reach->second[0] < -2.0 && reach->second[1] > DS_W + 2.0;
    const bool full_flat = _wide && hp->three_d < 2 && _wide2d[hp->three_d] && std::fabs(tr.w[1] - tr.w[0]) < 1e-3f * tr.w[0] &&
                           std::fabs(tr.w[2] - tr.w[0]) < 1e-3f * tr.w[0] && std::min({tr.x[0], tr.x[1], tr.x[2]}) <= 0.5f &&
                           std::max({tr.x[0], tr.x[1], tr.x[2]}) >= DS_W - 0.5f;
    open_batch(now);
    // (a rounded model's, cut ahead: into its place)
    if (pn_on && now.i < rounds.cuts.size() && rounds.cuts[now.i].n >= 0 && !full_flat && !backdrop && !(now.is & kThick)) {
        const RoundStore::Cut &cut = rounds.cuts[now.i];
        curved_verts += 3 + 3 * 3 * 3;
        put_curved(tr, rounds.pieces[cut.band].data() + cut.at, cut.n);
        return;
    }
    // foliage sways: a smooth wind field over the world (so the triangles of a
    // tree move together, no cracks), a gentle push and a quicker flutter
    auto tree_it = sway_on && !shadow && (now.is & kTree) ? _fs.tree_keys.find(key) : _fs.tree_keys.end();
    const TreeLook *tree = tree_it != _fs.tree_keys.end() ? &tree_it->second : nullptr;   // a tree: bends from its base
    const bool sway = sway_on && textured && !shadow && ((now.is & kLeaf) || tree);
    V3 corner3[3];
    for (int k = 0; k < 3; ++k) corner3[k] = make_corner(now, k, sway, tree);
    if (backdrop || full_flat) widen_title(tr, backdrop, corner3);
    // a round sprite: a dome in place of its card (draw_dome)
    static const bool no_spheres = std::getenv("SM64DS_FLAT_SPRITES") != nullptr;   // debugging: the DS's flat cards
    if (!no_spheres && textured && !shadow && !translucent && now.alpha == 31 && !(pa & 0xF) &&
        std::fabs(tr.ez[0] - tr.ez[1]) < 1e-3f * std::fabs(tr.ez[0]) + 1e-4f &&
        std::fabs(tr.ez[0] - tr.ez[2]) < 1e-3f * std::fabs(tr.ez[0]) + 1e-4f && tr.ez[0] < -1.0f && draw_dome(tr, corner3)) return;
    static const bool flat_rails = std::getenv("SM64DS_FLAT_RAILS") != nullptr;   // debugging: the DS's flat railings
    if (!shadow && (now.is & kThick) && !flat_rails)
        if (auto tk = _fs.thick_keys.find(key); tk != _fs.thick_keys.end()) thicken_railing(tr, tk->second, corner3);
    if (back_curve) {
        if (!sway && mat != 7) emit_curved(corner3, tr, now.i, area);
    } else if (!(pn_on && !sway && mat != 7 && !full_flat && !backdrop && rounded[now.i] && emit_curved(corner3, tr, now.i, area)))   // (a widened title background: flat)
        emit_flat(tr, corner3, !sway);
    if (mat == lava_class && g_set.ambience && !shadow && !translucent) emit_lava(corner3, tr);   // and its swell over it
}

// The batch the triangle goes into: the last one, if it is drawn alike in every way, or a new one.
void SceneBuild::open_batch(const TriNow &now) {
    const HiresTri &tr = now.tr;
    const uint32_t i = now.i, pa = now.pa, mode = (pa >> 4) & 3;
    const uint64_t key = now.key;
    const int mat = now.mat, shadow = now.shadow;
    const bool textured = now.textured, translucent = now.translucent, lens_mask = now.lens_mask;
    uint32_t wrap = (tr.teximage >> 16) & 0xF;
    // a glow that fades from clear to solid across its picture: drawn smooth, a repeating picture's clear edge takes in
    // half of its solid one -- a bright line round the glow of Big Boo's Haunt's windows. A face within one repeat holds
    // the edge instead (the DS, unsmoothed, never read past it)
    if (now.is & kFadeEdge)
        if (auto fe = _fs.fade_edges.find(key); fe != _fs.fade_edges.end())
            for (int a = 0; a < 2; ++a) {
                const float *c = a ? tr.v : tr.u, size = tsize[tr.tex * 2 + a];
                if ((fe->second >> a & 1) && !(wrap >> (a + 2) & 1) && std::min({c[0], c[1], c[2]}) >= -0.01f &&
                    std::max({c[0], c[1], c[2]}) <= size + 0.01f) wrap &= ~(1u << a);
            }
    const bool dw = !shadow && (!translucent || (pa & 0x800) || lens_mask);
    const int shade = shadow ? 0 : (int)mode;          // a shadow is its colour, modulated
    const int shadow_id = shadow == 1 ? next_shadow_id[i] : shadow == 2 ? (int)((pa >> 24) & 63) : 0;
    float fade = 1.0f;   // (an object faded whole between the camera and the player: _fs.obj_fade)
    if (!_fs.obj_fade.empty() && !translucent && !shadow)
        if (i < _fs.tri_fade_key.size() && _fs.tri_fade_key[i])
            if (auto fi = _fs.obj_fade.find(_fs.tri_fade_key[i]); fi != _fs.obj_fade.end() && fi->second < 0.999f) fade = fi->second;
    const int poly_id = (int)((pa >> 24) & 63);
    const bool equal = !shadow && (pa & 0x4000);
    const Batch *last = _fs.batches.empty() ? nullptr : &_fs.batches.back();
    if (!last || last->fade != fade || last->tex != key || last->wrap != wrap || last->mode != shade || last->translucent != translucent ||
        last->depth_write != dw || last->material != mat || last->shadow != shadow || last->poly_id != poly_id || last->equal != equal ||
        last->shadow_id != shadow_id || last->lens != lens_mask || last->ifirst >= 0) {
        Batch b{key, wrap, shade, translucent, dw, (uint32_t)_fs.verts.size(), 0,
                textured ? tsize[tr.tex * 2] : 1.0f, textured ? tsize[tr.tex * 2 + 1] : 1.0f, mat, shadow,
                poly_id, equal, shadow_id};
        b.lens = lens_mask;
        b.fade = fade;
        _fs.batches.push_back(b);
    }
}

// A corner in the wind: moved in the world, by where it stands (so a tree's triangles move together).
void SceneBuild::sway_corner(const HiresTri &tr, int k, const TreeLook *tree, V3 &v) {
    const float *V = _fx_view;
    const float d[3] = {tr.ex[k] - V[9], tr.ey[k] - V[10], tr.ez[k] - V[11]};
    float wp[3];
    for (int r = 0; r < 3; ++r) wp[r] = d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2];
    const float ph = wp[0] * 0.035f + wp[2] * 0.027f;
    const float gust = 0.45f * std::sin(sway_t * 1.3f + ph) + 0.15f * std::sin(sway_t * 3.7f + ph * 3.1f + wp[1] * 0.2f);
    float wd[3] = {gust, 0.08f * std::sin(sway_t * 2.9f + ph * 2.0f), gust * 0.35f};   // world: toward +x, a little +z
    if (tree) {   // the canopy's top swings furthest, the trunk's foot stays put
        const float th = tsize[tr.tex * 2 + 1], up = std::clamp(1.0f - tr.v[k] / std::max(th, 1.0f), 0.0f, 1.0f);
        for (float &q : wd) q *= 2.4f * up * up;
        v.pad[0] = wp[0] * 0.004f + wp[2] * 0.0031f;   // the rustle's phase: each tree its own, slowly across the world
        if (tree->leaf[0] >= 0 && _fs.tree_pts.size() < 4096)
            _fs.tree_pts.push_back({wp[0], wp[1], wp[2], up, {tree->leaf[0], tree->leaf[1], tree->leaf[2]}});
        if (up > 0.7f) {   // a canopy's top: for birdsong, the nearest four (camera space)
            const float d = std::sqrt(tr.ex[k] * tr.ex[k] + tr.ey[k] * tr.ey[k] + tr.ez[k] * tr.ez[k]);
            int worst = 0;
            for (int q = 1; q < 4; ++q) if (_fs.amb_acc.tree_d[q] > _fs.amb_acc.tree_d[worst]) worst = q;
            bool near_one = false;   // (not the same tree again)
            for (int q = 0; q < 4; ++q)
                if (_fs.amb_acc.tree_d[q] < 1e8f && std::fabs(_fs.amb_acc.trees[q][0] - tr.ex[k]) + std::fabs(_fs.amb_acc.trees[q][2] - tr.ez[k]) < 20) near_one = true;
            if (!near_one && d < _fs.amb_acc.tree_d[worst]) {
                _fs.amb_acc.tree_d[worst] = d;
                _fs.amb_acc.trees[worst][0] = tr.ex[k]; _fs.amb_acc.trees[worst][1] = tr.ey[k]; _fs.amb_acc.trees[worst][2] = tr.ez[k];
                _fs.amb_acc.ntrees = std::min(4, _fs.amb_acc.ntrees + 1);
            }
        }
    }
    float de[3];
    for (int c = 0; c < 3; ++c) de[c] = wd[0] * V[c] + wd[1] * V[3 + c] + wd[2] * V[6 + c];   // world -> eye
    for (int c = 0; c < 3; ++c) v.eye[c] += de[c];
    for (int c = 0; c < 4; ++c)   // and the clip position, by the projection (as the particles use it)
        v.clip[c] += (c == 0 ? xscale : c == 1 ? yscale : 1.0f) * (hp->proj[c] * de[0] + hp->proj[4 + c] * de[1] + hp->proj[8 + c] * de[2]);
    if (yshift != 0) v.clip[1] += yshift * (hp->proj[3] * de[0] + hp->proj[7] * de[1] + hp->proj[11] * de[2]);   // (clip_y: w's move too)
}

// The triangle's corner k as it is drawn.
V3 SceneBuild::make_corner(const TriNow &now, int k, bool sway, const TreeLook *tree) {
    const HiresTri &tr = now.tr;
    const uint32_t pa = now.pa, alpha = now.alpha;
    const int mat = now.mat;
    V3 v{};
    const float w = tr.w[k];
    v.clip[0] = (tr.x[k] / (DS_W / 2.0f) - 1.0f) * w * xscale;
    v.clip[1] = clip_y((1.0f - tr.y[k] / (DS_H / 2.0f)) * w, w, yscale, yshift);
    v.clip[2] = tr.z[k] * w;
    v.clip[3] = w;
    v.uv[0] = tr.u[k];
    v.uv[1] = tr.v[k];
    const uint32_t c = tr.color[k];
    v.color[0] = ((c >> 16) & 0xFF) / 255.0f;
    v.color[1] = ((c >> 8) & 0xFF) / 255.0f;
    v.color[2] = (c & 0xFF) / 255.0f;
    v.color[3] = alpha / 31.0f;
    v.eye[0] = tr.ex[k]; v.eye[1] = tr.ey[k]; v.eye[2] = tr.ez[k]; v.eye[3] = 1;
    if (sway) sway_corner(tr, k, tree, v);
    if (!((pa & 0xF) && normals_in_plane(tr))) { v.normal[0] = tr.nx[k]; v.normal[1] = tr.ny[k]; v.normal[2] = tr.nz[k]; }   // (lit by normals not its own: drawn as the DS lit it)
    unpack_rgb(tr.dif, v.dif);
    unpack_rgb(tr.amb, v.amb);
    unpack_rgb(tr.emi, v.emi);
    v.dif[3] = (float)(pa & 0xF);                  // the lights this polygon uses
    v.amb[3] = (pa >> 15) & 1 ? 1.0f : 0.0f;       // fog applies
    if (mat == 7 && !shaft_edges.empty()) {
        v.pad[0] = k == 0 ? 1.0f : 0.0f;
        v.pad[1] = k == 1 ? 1.0f : 0.0f;
        int outer = 0;   // bit e: the edge opposite corner e is the sheet's
        for (int e = 0; e < 3; ++e)
            if (shaft_edges[edge_key(corner(tr, (e + 1) % 3), corner(tr, (e + 2) % 3))] == 1) outer |= 1 << e;
        v.emi[3] = (float)outer;
    }
    if (now.body_dots) v.emi[3] = -(1.0f + body_keep);   // (tri_shade: that much of it drawn, in dots)
    else if (now.near_puff && mat != 7) v.emi[3] = -10.0f;   // (tri_shade: faded out at the lens; not a light shaft, its edges there)
    return v;
}

// (the widescreen title menus' backgrounds, picked out by draw_triangle: their corners on or past the DS's
// edges moved out, texture and colours carried on along the triangle's own mapping -- a
// repeating picture tiles on, a backdrop goes on into its wide picture)
void SceneBuild::widen_title(const HiresTri &tr, bool backdrop, V3 (&corner3)[3]) {
    if (backdrop) {
        // the backdrop picture stretched across the wide screen about its middle, as wide again
        // as the screen is (its saw-tooth ends land past the wide edges)
        for (int k = 0; k < 3; ++k)
            corner3[k].clip[0] = ((DS_W / 2.0f + (tr.x[k] - DS_W / 2.0f) * (4.0f / 3.0f)) / (DS_W / 2.0f) - 1.0f) * tr.w[k] * xscale;
        return;
    }
    const float dx1 = tr.x[1] - tr.x[0], dy1 = tr.y[1] - tr.y[0], dx2 = tr.x[2] - tr.x[0], dy2 = tr.y[2] - tr.y[0];
    const float det = dx1 * dy2 - dx2 * dy1;
    if (std::fabs(det) > 1e-3f) {
        const V3 c0 = corner3[0], c1 = corner3[1], c2 = corner3[2];
        for (int k = 0; k < 3; ++k) {
            if (tr.x[k] > 0.5f && tr.x[k] < DS_W - 0.5f) continue;
            const float nx = tr.x[k] <= 0.5f ? -(float)WIDE_M : DS_W + (float)WIDE_M;
            const float px = nx - tr.x[0], py = tr.y[k] - tr.y[0];
            const float l1 = (px * dy2 - dx2 * py) / det, l2 = (dx1 * py - px * dy1) / det;
            auto lerp = [&](const float *a0, const float *a1, const float *a2, float *o, int n) {
                for (int j = 0; j < n; ++j) o[j] = a0[j] + l1 * (a1[j] - a0[j]) + l2 * (a2[j] - a0[j]);
            };
            lerp(c0.uv, c1.uv, c2.uv, corner3[k].uv, 2);
            lerp(c0.color, c1.color, c2.color, corner3[k].color, 4);
            lerp(c0.eye, c1.eye, c2.eye, corner3[k].eye, 3);
            corner3[k].clip[0] = (nx / (DS_W / 2.0f) - 1.0f) * tr.w[k] * xscale;
        }
    }
}

// A round sprite (a Bob-omb's body, an eyeball, a ball): a flat card that always faces
// the camera, unlit, its picture a filled disc. It becomes a real dome bulging toward
// the camera -- depth that meets other things properly, a smooth round outline, lit
// from the scene's light. Both triangles of the card give the same disc: drawn once.
// False: its picture is not a disc, so it is drawn as it is.
bool SceneBuild::draw_dome(const HiresTri &tr, const V3 (&corner3)[3]) {
    const float umin = std::min({tr.u[0], tr.u[1], tr.u[2]}), umax = std::max({tr.u[0], tr.u[1], tr.u[2]});
    const float vmin = std::min({tr.v[0], tr.v[1], tr.v[2]}), vmax = std::max({tr.v[0], tr.v[1], tr.v[2]});
    const float disc_r = disc_of(tr);
    if (!(disc_r > 0)) return false;
    // the card's plane: eye = E0 + (u - u0) Au + (v - v0) Av
    const float du1 = tr.u[1] - tr.u[0], dv1 = tr.v[1] - tr.v[0], du2 = tr.u[2] - tr.u[0], dv2 = tr.v[2] - tr.v[0];
    const float det = du1 * dv2 - du2 * dv1;
    if (!(std::fabs(det) > 1e-6f)) return false;
    float Au[3], Av[3], E0[3] = {tr.ex[0], tr.ey[0], tr.ez[0]};
    const float e1[3] = {tr.ex[1] - tr.ex[0], tr.ey[1] - tr.ey[0], tr.ez[1] - tr.ez[0]};
    const float e2[3] = {tr.ex[2] - tr.ex[0], tr.ey[2] - tr.ey[0], tr.ez[2] - tr.ez[0]};
    for (int c = 0; c < 3; ++c) { Au[c] = (e1[c] * dv2 - e2[c] * dv1) / det; Av[c] = (e2[c] * du1 - e1[c] * du2) / det; }
    const float cu = (umin + umax) * 0.5f, cv = (vmin + vmax) * 0.5f, ru = (umax - umin) * 0.5f * disc_r, rv = (vmax - vmin) * 0.5f * disc_r;
    auto at = [&](float u, float v, float *o) { for (int c = 0; c < 3; ++c) o[c] = E0[c] + (u - tr.u[0]) * Au[c] + (v - tr.v[0]) * Av[c]; };
    float C[3];
    at(cu, cv, C);
    const uint64_t ck = (uint64_t)(int64_t)std::lround(C[0] * 64) * 0x9E3779B97F4A7C15ull ^
                        (uint64_t)(int64_t)std::lround(C[1] * 64) * 0xC2B2AE3D27D4EB4Full ^
                        (uint64_t)(int64_t)std::lround(C[2] * 64) * 0x165667B19E3779F9ull;
    if (!sphere_done.insert(ck).second) return true;   // the card's other triangle: the dome is drawn
    const float lu = std::sqrt(Au[0] * Au[0] + Au[1] * Au[1] + Au[2] * Au[2]), lv = std::sqrt(Av[0] * Av[0] + Av[1] * Av[1] + Av[2] * Av[2]);
    const float R = 0.5f * (lu * ru + lv * rv);   // its radius, in eye units
    float nq[3] = {Au[1] * Av[2] - Au[2] * Av[1], Au[2] * Av[0] - Au[0] * Av[2], Au[0] * Av[1] - Au[1] * Av[0]};
    const float nl = std::sqrt(nq[0] * nq[0] + nq[1] * nq[1] + nq[2] * nq[2]);
    for (float &q : nq) q /= nl;
    if (nq[0] * -C[0] + nq[1] * -C[1] + nq[2] * -C[2] < 0) for (float &q : nq) q = -q;   // toward the camera
    float Ld[3] = {_hp.lights[0][0], _hp.lights[0][1], _hp.lights[0][2]};   // the scene's light (the way it travels)
    const float ll = std::sqrt(Ld[0] * Ld[0] + Ld[1] * Ld[1] + Ld[2] * Ld[2]);
    if (ll > 0.1f) for (float &q : Ld) q /= ll;
    else { Ld[0] = 0.45f; Ld[1] = -0.8f; Ld[2] = -0.4f; }
    constexpr int K = 9, M = 48;   // rings, and points around
    struct Round { float rho[K + 1], cs[M + 1], sn[M + 1]; };
    static const Round round = [] {
        Round r;
        for (int ring = 0; ring <= K; ++ring) r.rho[ring] = ring == 0 ? 0.0f : std::sin(ring / (float)K * 1.5707963f);   // finer toward the outline
        for (int seg = 0; seg <= M; ++seg) { const float th = seg / (float)M * 6.2831853f; r.cs[seg] = std::cos(th); r.sn[seg] = std::sin(th); }
        return r;
    }();
    auto vert = [&](int ring, int seg) {
        const float rho = round.rho[ring], cs = round.cs[seg], sn = round.sn[seg];
        const float u = cu + ru * rho * cs, v = cv + rv * rho * sn, hgt = std::sqrt(std::max(0.0f, 1 - rho * rho));
        float P[3];
        at(u, v, P);
        V3 o = corner3[0];
        float n[3];
        // (its depth a sphere's in the middle, shallower toward the rim -- 1 - rho^2, not a sphere's
        // steep sqrt: the parts the DS sets near the flat card's edge, an eye or a button, are not
        // swallowed; the normals stay a true sphere's)
        for (int c = 0; c < 3; ++c) { n[c] = (P[c] - C[c]) / R + nq[c] * hgt; o.eye[c] = P[c] + nq[c] * R * 0.9f * (1 - rho * rho); }
        const float nn = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (float &q : n) q /= std::max(nn, 1e-6f);
        float cl[4];
        for (int c = 0; c < 4; ++c) cl[c] = hp->proj[c] * o.eye[0] + hp->proj[4 + c] * o.eye[1] + hp->proj[8 + c] * o.eye[2] + hp->proj[12 + c];
        o.clip[0] = cl[0] * xscale; o.clip[1] = clip_y(cl[1], cl[3], yscale, yshift); o.clip[2] = (cl[2] + cl[3]) * 0.5f; o.clip[3] = cl[3];
        o.uv[0] = u; o.uv[1] = v;
        o.normal[0] = n[0]; o.normal[1] = n[1]; o.normal[2] = n[2];
        o.pad[0] = 0; o.pad[1] = 2;   // the shader: a round sprite's dome
        // lit: the side toward the light as painted, the far side darker (the picture
        // already carries a painted highlight, so only the shadow side is added)
        const float d = std::max(0.0f, -(Ld[0] * n[0] + Ld[1] * n[1] + Ld[2] * n[2]));
        const float sh = std::min(1.0f, 0.58f + 0.62f * d);
        for (int c = 0; c < 3; ++c) o.color[c] *= sh;
        return o;
    };
    V3 rows[2][M + 1];   // (a ring's points and the next one's: each made once, used by the four pieces about it)
    V3 *in_ring = rows[0], *out_ring = rows[1];
    for (int seg = 0; seg <= M; ++seg) in_ring[seg] = vert(0, seg);
    constexpr size_t kVerts = (size_t)(K - 1) * M * 6 + M * 3;
    const size_t first = _fs.verts.size();
    _fs.verts.resize(first + kVerts);
    _fs.batches.back().count += kVerts;
    V3 *o = &_fs.verts[first];
    for (int ring = 0; ring < K; ++ring) {
        for (int seg = 0; seg <= M; ++seg) out_ring[seg] = vert(ring + 1, seg);
        for (int seg = 0; seg < M; ++seg) {
            if (ring > 0) { *o++ = in_ring[seg]; *o++ = out_ring[seg]; *o++ = in_ring[seg + 1]; }
            *o++ = in_ring[seg + 1]; *o++ = out_ring[seg]; *o++ = out_ring[seg + 1];
        }
        std::swap(in_ring, out_ring);
    }
    return true;
}

// A wrought railing: its card again at layers through its thickness, either side.
void SceneBuild::thicken_railing(const HiresTri &tr, float thickness, const V3 (&corner3)[3]) {
    float e1[3] = {tr.ex[1] - tr.ex[0], tr.ey[1] - tr.ey[0], tr.ez[1] - tr.ez[0]};
    float e2[3] = {tr.ex[2] - tr.ex[0], tr.ey[2] - tr.ey[0], tr.ez[2] - tr.ez[0]};
    float nn[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    const float nl = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
    if (!(nl > 1e-9f)) return;
    for (float &q : nn) q /= nl;
    const int K = 4;   // layers each side
    for (int side = -1; side <= 1; side += 2)
        for (int kk = 1; kk <= K; ++kk) {
            const float off = side * thickness * 0.5f * kk / K;
            const float shade = kk == K ? 0.92f : 0.62f;   // the faces, and the edges between
            for (int k = 0; k < 3; ++k) {
                V3 o = corner3[k];
                float e[3] = {o.eye[0] + nn[0] * off, o.eye[1] + nn[1] * off, o.eye[2] + nn[2] * off};
                float cl[4];
                for (int c = 0; c < 4; ++c) cl[c] = hp->proj[c] * e[0] + hp->proj[4 + c] * e[1] + hp->proj[8 + c] * e[2] + hp->proj[12 + c];
                if (cl[3] <= 1e-4f) { o.clip[3] = -1; }
                o.clip[0] = cl[0] * xscale; o.clip[1] = clip_y(cl[1], cl[3], yscale, yshift); o.clip[2] = (cl[2] + cl[3]) * 0.5f; o.clip[3] = cl[3];
                o.eye[0] = e[0]; o.eye[1] = e[1]; o.eye[2] = e[2];
                for (int c = 0; c < 3; ++c) o.color[c] *= shade;
                _fs.verts.push_back(o);
            }
            _fs.batches.back().count += 3;
        }
}

// The triangle as it is; scenery (smooth: not swaying) with its places' smooth normals.
void SceneBuild::emit_flat(const HiresTri &tr, const V3 (&corner3)[3], bool smooth) {
    float fn[3];
    if (!sc_corner.empty() && smooth && sc_candidate(tr) && sc_face(tr, fn))
        for (int k = 0; k < 3; ++k) {   // the place's smooth normal, marked (w 2) for tri_vs
            V3 o = corner3[k];
            const PnCorner *it = sc_corner.find(pn_key(tr.ex[k], tr.ey[k], tr.ez[k]));
            if (it) {
                const PnCorner &c = *it;
                int best = -1;
                float bd = sc_cos;
                for (int g = 0; g < c.groups; ++g) {
                    const float d = fn[0] * c.first[g][0] + fn[1] * c.first[g][1] + fn[2] * c.first[g][2];
                    if (d >= bd) { bd = d; best = g; }
                }
                if (best >= 0) { for (int j = 0; j < 3; ++j) o.normal[j] = c.n[best][j]; o.normal[3] = 2; }
            }
            _fs.verts.push_back(o);
        }
    else
        for (int k = 0; k < 3; ++k) _fs.verts.push_back(corner3[k]);
    _fs.batches.back().count += 3;
}

// the snow or sand a settled player's feet have pushed up: a ring of the floor's own surface
// about each sole -- rising against the shoe, lumpy, sloping back down to the floor round it --
// real relief (it hides the shoe's foot, catches the light, casts its own shadow)
void SceneBuild::heap_about_soles() {
    static const bool no_heap = std::getenv("SM64DS_NO_HEAP") != nullptr;   // debugging: without it
    for (int i = 0; i < NS && g_set.ambience && !no_heap; ++i) {
        int cj = -1;   // the subject whose soles these are, among this frame's (its floor's template)
        for (int q = 0; q < NS && cj < 0; ++q) if (_fs.feet_id[i] && (uint32_t)_fs.subj_now[q][4] == _fs.feet_id[i]) cj = q;
        if (cj < 0) continue;
        const FrameScene::SinkTpl &tp = _fs.sink_tpl[cj];
        if (!tp.have || _fs.sink_depth[i] < 0.05f) continue;
        const HiresTri &ft = tp.tr;
        const float *V = _fx_view;
        const float (*Wf)[3] = tp.W;
        const float det = (Wf[1][2] - Wf[2][2]) * (Wf[0][0] - Wf[2][0]) + (Wf[2][0] - Wf[1][0]) * (Wf[0][2] - Wf[2][2]);
        if (std::fabs(det) < 1e-6f) continue;
        const uint32_t pa = ft.polyattr;
        Batch hb{tp.key, (ft.teximage >> 16) & 0xF, (int)((pa >> 4) & 3), false, true, (uint32_t)_fs.verts.size(), 0, tp.tw, tp.th, tp.mat, 0,
                 (int)((pa >> 24) & 63), false, 0};
        _fs.batches.push_back(hb);
        float Ld[3] = {_hp.lights[0][0], _hp.lights[0][1], _hp.lights[0][2]};   // eye space, the way light travels
        float Lw[3] = {0, -1, 0};
        {   // to the world
            const float ll = std::sqrt(Ld[0] * Ld[0] + Ld[1] * Ld[1] + Ld[2] * Ld[2]);
            if (ll > 0.1f) for (int r = 0; r < 3; ++r) Lw[r] = (Ld[0] * V[r * 3] + Ld[1] * V[r * 3 + 1] + Ld[2] * V[r * 3 + 2]) / ll;
        }
        // a point on the floor's plane (affine in x, z): its height, uv, vertex colour
        auto at = [&](float x, float z, float *y, float *uv, float *col) {
            const float l0 = ((Wf[1][2] - Wf[2][2]) * (x - Wf[2][0]) + (Wf[2][0] - Wf[1][0]) * (z - Wf[2][2])) / det;
            const float l1 = ((Wf[2][2] - Wf[0][2]) * (x - Wf[2][0]) + (Wf[0][0] - Wf[2][0]) * (z - Wf[2][2])) / det;
            const float l[3] = {l0, l1, 1 - l0 - l1};
            *y = 0; uv[0] = uv[1] = 0; col[0] = col[1] = col[2] = 0;
            for (int k = 0; k < 3; ++k) {
                *y += l[k] * Wf[k][1]; uv[0] += l[k] * ft.u[k]; uv[1] += l[k] * ft.v[k];
                for (int j = 0; j < 3; ++j) col[j] += l[k] * ((ft.color[k] >> (16 - 8 * j)) & 0xFF) / 255.0f;
            }
        };
        const float depth = _fs.sink_depth[i];
        for (int f = 0; f < 2; ++f) {
            const float *fo = _fs.feet[i * 2 + f];
            if (fo[3] <= 0) continue;
            const float ca = std::cos(fo[2]), sa = std::sin(fo[2]);
            constexpr int M = 28;
            static const float qs[6] = {0.9f, 1.0f, 1.12f, 1.32f, 1.6f, 2.0f};       // out from the sole's outline
            static const float hs[6] = {0.3f, 0.95f, 1.05f, 0.62f, 0.22f, 0.0f};      // the heap's profile (x depth)
            V3 grid[6][M + 1];
            float Pw[6][M + 1][3];
            for (int r = 0; r < 6; ++r)
                for (int m = 0; m <= M; ++m) {
                    const float th = m * 6.2831853f / M;
                    const uint32_t hsd = (uint32_t)((m % M) * 2654435761u) ^ (uint32_t)(r * 40503u) ^ (uint32_t)(i * 97 + f * 13);
                    const float lump = r == 5 ? 1.0f : 0.75f + 0.5f * ((hsd >> 8) & 1023) / 1023.0f;
                    const float qq = qs[r] * (r == 0 || r == 5 ? 1.0f : 0.94f + 0.12f * ((hsd >> 18) & 255) / 255.0f);
                    const float lx = std::cos(th) * fo[3] * qq, lz = std::sin(th) * fo[4] * qq;
                    const float x = fo[0] + lx * ca - lz * sa, z = fo[1] + lx * sa + lz * ca;
                    float y, uv[2], col[3];
                    at(x, z, &y, uv, col);
                    y += depth * hs[r] * lump + (r == 5 ? 0.015f : 0.0f);
                    Pw[r][m][0] = x; Pw[r][m][1] = y; Pw[r][m][2] = z;
                    V3 o{};
                    for (int c = 0; c < 3; ++c) o.eye[c] = V[9 + c] + x * V[c] + y * V[3 + c] + z * V[6 + c];
                    o.eye[3] = 1;
                    float cl[4];
                    for (int c = 0; c < 4; ++c) cl[c] = hp->proj[c] * o.eye[0] + hp->proj[4 + c] * o.eye[1] + hp->proj[8 + c] * o.eye[2] + hp->proj[12 + c];
                    o.clip[0] = cl[0] * xscale; o.clip[1] = clip_y(cl[1], cl[3], yscale, yshift); o.clip[2] = (cl[2] + cl[3]) * 0.5f; o.clip[3] = cl[3];
                    o.uv[0] = uv[0]; o.uv[1] = uv[1];
                    for (int c = 0; c < 3; ++c) o.color[c] = col[c];
                    o.color[3] = 1;
                    unpack_rgb(ft.dif, o.dif); unpack_rgb(ft.amb, o.amb); unpack_rgb(ft.emi, o.emi);
                    o.dif[3] = (float)(pa & 0xF); o.amb[3] = (pa >> 15) & 1 ? 1.0f : 0.0f;
                    grid[r][m] = o;
                }
            // shade each vertex by its slope against the light (the floor is the flat reference)
            for (int r = 0; r < 6; ++r)
                for (int m = 0; m <= M; ++m) {
                    const int r0 = std::max(r - 1, 0), r1 = std::min(r + 1, 5), m0 = (m + M - 1) % M, m1 = (m + 1) % M;
                    const float a[3] = {Pw[r1][m][0] - Pw[r0][m][0], Pw[r1][m][1] - Pw[r0][m][1], Pw[r1][m][2] - Pw[r0][m][2]};
                    const float b[3] = {Pw[r][m1][0] - Pw[r][m0][0], Pw[r][m1][1] - Pw[r][m0][1], Pw[r][m1][2] - Pw[r][m0][2]};
                    float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
                    float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                    if (nl < 1e-6f) continue;
                    if (n[1] < 0) nl = -nl;
                    for (float &q : n) q /= nl;
                    const float flat = std::max(0.25f, -Lw[1]), lit = std::max(0.0f, -(Lw[0] * n[0] + Lw[1] * n[1] + Lw[2] * n[2]));
                    const float sh = std::clamp(0.55f + 0.45f * lit / flat, 0.62f, 1.18f);
                    for (int c = 0; c < 3; ++c) grid[r][m].color[c] *= sh;
                    for (int c = 0; c < 3; ++c) grid[r][m].normal[c] = n[0] * V[c] + n[1] * V[3 + c] + n[2] * V[6 + c];
                }
            for (int r = 0; r < 5; ++r)
                for (int m = 0; m < M; ++m) {
                    const V3 &a = grid[r][m], &b = grid[r][m + 1], &c = grid[r + 1][m], &d = grid[r + 1][m + 1];
                    for (const V3 *v : {&a, &c, &b, &b, &c, &d}) _fs.verts.push_back(*v);
                    _fs.batches.back().count += 6;
                    for (const V3 *v : {&a, &c, &b, &b, &c, &d}) _fs.rt_verts.insert(_fs.rt_verts.end(), v->eye, v->eye + 3);
                    while (_fs.rt_cols.size() < _fs.rt_verts.size() / 9) _fs.rt_cols.push_back(tri_col(ft, true));   // (the floor's own)
                }
        }
    }
}

// The pass's fences: the solid ones (pass 0) built on another core while the see-through triangles are, the lists'
// places for them noted here; put in there after pass 1. (In place, as before, if the ray tracer's lists are
// not whole triangles here; SM64DS_FENCE_INLINE: always)
void SceneBuild::build_fences(int pass) {
    static const bool fence_inline = std::getenv("SM64DS_FENCE_INLINE") != nullptr;
    const scene::FenceCtx fctx{_hp, _fx_view, _yscale, _fs.fence_by_key, in.yshift};
    if (pass == 0 && !fence_inline && _fs.rt_verts.size() % 9 == 0 && _fs.rt_cols.size() == _fs.rt_verts.size() / 9) {
        _fs.fence_job_strips.clear();
        for (const FenceStrip &st : _fs.fence_strips) if (!st.translucent) _fs.fence_job_strips.push_back(st);
        fence_at[0] = _fs.batches.size(); fence_at[1] = _fs.verts.size(); fence_at[2] = _fs.rt_verts.size(); fence_at[3] = _fs.rt_cols.size();
        FenceOut *const fo = &_fs.fence_out[0];
        const std::vector<FenceStrip> *const fs = &_fs.fence_job_strips;
        const HiresTri *const ft = t;
        const float *const tsz = tsize.data(), *const pj = hp->proj;
        const int *const mt = material.data();
        const float xs = xscale;
        scene::Fences *const fb = &_fs.fences;
        const scene::FenceCtx fc = fctx;
        double *const fms = &fence_ms[0];
        fence_group = plat::tasks().start([=] {
            const double f0 = plat::now();
            fo->clear();
            fb->emit_spread(fc, ft, 0, tsz, mt, xs, pj, fs, fo);
            *fms = plat::now() - f0;
        }, plat::Priority::interactive);
    } else {
        FenceOut &fo = _fs.fence_out[pass];
        const double f0 = plat::now();
        fo.clear();
        if (fence_inline) _fs.fences.emit(fctx, t, pass, tsize.data(), material.data(), xscale, hp->proj, &_fs.fence_strips, &fo);
        else _fs.fences.emit_spread(fctx, t, pass, tsize.data(), material.data(), xscale, hp->proj, &_fs.fence_strips, &fo);
        fence_ms[1] += plat::now() - f0;
        put_fences(fo, _fs.batches.size(), _fs.verts.size(), _fs.rt_verts.size(), _fs.rt_cols.size());
    }
}

// The silhouette's flat triangles that were drawn rounded, left out.
void SceneBuild::finish_silhouette() {
    if (!_fs.sil_round.empty() && _fs.sil_src.size() * 12 == _fs.sil_tris.size()) {   // the rounded ones' flat copies out
        size_t o = 0;
        for (size_t j = 0; j < _fs.sil_src.size(); ++j)
            if (!_fs.sil_round[_fs.sil_src[j]]) {
                if (o != j * 12) std::copy_n(_fs.sil_tris.begin() + j * 12, 12, _fs.sil_tris.begin() + o);
                o += 12;
            }
        _fs.sil_tris.resize(o);
    }
    _fs.sil_tris.insert(_fs.sil_tris.end(), _fs.sil_pieces.begin(), _fs.sil_pieces.end());
}

}  // namespace scene

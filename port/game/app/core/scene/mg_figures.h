// A minigame's 2D character drawn in real-time 3D from the game's own model (Display -> Minigame characters in 3D):
// the DS drew it from pre-rendered sprites; here the pose the game shows is recognised from its sprites (OAM), the
// model is posed for it (core/scene/models) and handed to the renderer as triangles, which it draws on the GPU into a
// picture of its own each frame (renderer/metal/figure.mm) -- and the 2D compose draws that picture as the sprite's
// layer (tiles2d gives its tiles that source, and the figure layer entries of its own past the sprite's edges, in the
// DS's order among the other sprites: the model is never cut to the sprite's box, and what the DS drew in front of
// the sprite stays in front). No change to the game.
//
// textures/minigame_models.json (fitted offline: textures/work/minigame_3d/fit_figures.py
// for Wario, fit_more.py for the rest):
//   {"models": {NAME: {"body": [ROM paths], "head": [ROM paths], "head_bone": "face_1", "anims": [path prefixes]}},
//    "figures": [{"scene": "17a", "model": NAME, "engine": 0, "pal": 4, "poses": [
//        {"name": ..., "key": tile number, "tiles": [the OAM entries' tile numbers the model replaces],
//         "anim": BCA name or "", "frame": f, "play": frames a game frame (0 held), "yaw"/"pitch"/"roll": degrees,
//         "extras": {bone: [rx, ry, rz]}, "mirror": bool, "k": DS pixels a model unit, "ax"/"ay": the model's origin,
//         DS pixels from the key entry's corner}]}]}
// A model may also have "only": bone  just that bone's triangles: star select's Luigi, the card dealer's head; and "art": {material: name}  pack art of its own for a
// material, at the picture's key with the name's FNV-1a 64 mixed in (its usual art where the pack has none): that
// Luigi's open smile, the dealer's own mouth staying shut. "look": {material: [u, v]}  its picture's place moved so many
// texels, and "split": {material: axis}  its triangles on the bone's negative side of that axis (0 x, 1 y, 2 z) a material
// of their own, the name with "_2" added: star select's faces, turned aside, look at the player as the DS's do -- each
// eye its own turn (one mirrored picture otherwise makes both). "ambient": n  its materials' ambient, a grey of 0-31 (the
// title screen's faces have none: their shaded side near black away from the title's own lights).
// "curve": n  rounded as the levels' own models are drawn (PN triangles), each triangle cut n x n (models::Model::curve).
// A figure shows where a pose's key entry is in OAM (that engine, that palette; "key" a tile number or a list), one
// for each such entry (many Boos, many Bob-ombs); its "tiles" entries near it are the model's. Also per pose:
//   "flip": true   a key entry flipped horizontally mirrors the model, its origin then from the entry's right edge
//   "persp": [d, x, y, z]  drawn with perspective, the camera d model units from the model's point x, y, z (none: flat
//                  on, as the DS's minigames): star select's Yoshi, his nose near the camera as in the DS's portrait
//   "reach": n     how far (DS pixels, default 95) its sprites lie from the key entry
//   "keep_top": n  its sprites' top n DS pixel rows (whole tiles) kept 2D, in front of the model (a Bob-omb's sparks)
//   "water": {"y": n, "alpha": a, "soft": s}  the model half in water (Sound's beach chest): below the line n DS pixels
//                  down from the key entry's top it is drawn see-through (alpha a, default 0.6; its front faces only, so
//                  the background shows, not its own inside), eased across s DS pixels (default 1) round the line
//   "anim_mirror": true  its animation played mirrored, left for right (models::Model::mirror_locals): the coin game's
//                  Wario pumps his left fist as the DS shows, his view the same as his other poses' -- no flip between
//   "hold": [bones]  those bones kept as at the pose's "frame" while the rest of its animation plays: Hide and Boo
//                  Seek's Luigi breathes, torch held, his head kept to the front as the DS draws him (the game's idle
//                  turns his head round the room)
//   "gain": [r, g, b]  its pictures' colours times these (the pack's art as found): star select's Yoshi face as light a
//                  green as the DS's portrait, the title face's own textures being darker; "gain_mats": [names] only
//                  those materials (the green ones: not the eyes or mouth)
//   "parts": [{"anim": a, "frame": f, "bones": [prefixes]}]  the bones whose names start so taken from animation a's
//                  frame f ("" the rest pose): star select's Yoshi face -- the title's idle face, its open smile from the
//                  title animation's frame 588, its root at rest so the head faces as the DS's portrait
//   "tint": {"entry": e, "from": [r, g, b], "mats": [names], "pals": {"n": pose}}  a linked body's parts each coloured as
//                  its own sprite: its palette's colour e over `from` (the pose's own colour), times the named materials'
//                  colours; a part whose sprite is in a palette of `pals` drawn with that pose's textures (Wiggler, hit,
//                  turning yellow, orange, red from the tail as the DS steps each sprite through its palettes);
//                  "blend": {"entry": e, "from": [r, g, b], "to": [r, g, b], "mats": [names], "dark": d, "pose": name}
//                  the head's triangles dark (below d) in those materials' pictures (Wiggler's nose) drawn with that
//                  pose's picture, coloured from this pose's to that one's as palette colour e goes from `from` to `to`
//   "behind": true  drawn behind every other figure, whatever the DS's sprite order (where the DS pictures never met
//                  but the models do: Sound's beach chest, wider than its sprite, reached over the swimming Yoshi's head)
// Per figure:
//   "scene": the game's scene (hex, its actor id): a minigame's, or another's (star select 4 -- HiresPresent::scene)
//   "bpp8": true   its sprites 256-colour (star select's face, four 64 x 64 sprites stacked on one place); else 16-colour
//   "data": hex    its key sprite's picture (FNV-1a 64 of its tiles' bytes, rows then columns): only that picture is the
//                  figure -- Mario's, Luigi's and Wario's faces load onto the same tiles as Yoshi's
//   "front": [p, ...]  the engine's sprites in these palettes drawn in front of the figure, whatever the DS's sprite
//                  order (where the DS pictures never met but the bigger models do: Tox Box's boxes, 1.3 times the DS's
// so Yoshi fits inside, reached up over the WHERE'S YOSHI? letters, palette 4)
//   "shadow": {"pose": name, "light": [x, y, z], "color": [r, g, b], "alpha": a}  a shadow of its own, cast by the model
//                  as posed, in place of the DS's shadow sprite (list that sprite's tile in the poses' "tiles", its
//                  palette in "pal", "any_pal": the figure draws it, so it is gone): the floor square to the model's up as
//                  pose `name` views it, under the model's lowest corner; light the way it travels (the screen's x right,
//                  y down, z toward the viewer); the outline round every corner so cast, one colour, see-through alpha
//                  (default 0.5), behind every figure. Tox Box Shuffle's boxes: the shadow follows a box as it tips over
//   "depth": name  the figure shares its depth with the nearest figure of another kind of that name (key entries within
//                  56 DS pixels), the two hiding each other as solids where they meet (Yoshi inside the Tox Box as it
//                  lifts off him); each's depth from its pose's "floor": [x, y, z], a model point under the view alone
//                  (default the origin -- a standing figure's feet), eased between poses (Yoshi stepping out of the box).
//                  Every other figure has a depth range of its own, behind the one before's: never cut by another
// A pose that plays ("play" > 0) runs its own clock for each figure, kept while the figure stays near where it was.
// Between poses a figure is never cut: when the DS changes picture, its bones turn from the pose drawn into the new
// one, its view, size and place with them, over the new pose's "ease" frames (default 8; a mirror image turns through
// edge on). "linear": true  the ease into this pose at an even speed, not easing in and out: a motion the DS shows
// as a run of pictures (Tox Box's tip, a picture each 3 frames) turns on through them without stopping at each.
// Where the game has the motion, a pose plays it:
//   "enter": [from, rate]  coming from another animation, its own plays from frame `from` up to its frame (a fall)
//   "leave": [to, rate]    going to another animation, its own plays on to frame `to` first (getting up), then eases
//   "hop": {"at": [[tile, x, y], ...], "rise": h, "frames": n, "land": anim}  a jump on the spot: the pose shows only while
//                  one of those tiles is beside its key entry (the DS's feet in the air), x, y from the key entry then to
//                  where it is on the ground; the model goes up h DS pixels and down again as thrown, over n frames, its
//                  animation played once; "land" the animation of its landing, played as its "leave" (Tox Box's Yoshi: the
//                  game's own jump and landing, where the DS slides one picture up and down)
// Per figure, "light": [x, y, z]  where its light comes from (x right, y up, z to the viewer; default the upper left), for
// every figure on the screen with it: star select's faces, lit more from the front as the DS's; and "self_shadow": false
// no shadows cast on them (a cap's brim across the nose, which the DS's portraits do not have).
// Portable C++.
#pragma once

#include <array>
#include <map>
#include <memory>
#include <cstdint>
#include <string>
#include <vector>
#include "core/scene/hires.h"
#include "core/scene/mg_particles.h"
#include "core/scene/models.h"

namespace scene {

// this frame's figures (every one on the screen, of the scene's figure table), for tiles2d and the renderer
// the figures' one light: where it comes from (eye space: x right, y up, z toward the viewer -- the upper left, toward the
// screen); the 3D pass lights by it, and the spots' baked light (mg_figures) uses it too
constexpr float kFigureLight[3] = {-0.45f, 0.55f, 0.70f};
struct FigureFrame {
    bool on = false;
    float light[3] = {kFigureLight[0], kFigureLight[1], kFigureLight[2]};   // (where light 0 comes from: a figure's "light")
    bool unshadowed = false;   // (a figure's "self_shadow": false)
    int engine = 0;
    std::vector<uint64_t> tile_keys;   // the sprites' tiles (tiles2d's cell_by_ref keys): drawn from the figures' picture
    std::vector<uint32_t> data8;       // ... a 256-colour figure's ("bpp8"): its tiles' data ((address - 0x06000000) / 32), sorted
    // an affine sprite (turned and scaled by the DS): bw x bh its box on the screen (double-size: twice w x h), turn its
    // picture's turn (degrees, clockwise on the screen), scale its size
    struct Obj { int n, prio, x, y, w, h, tile; bool hf, vf, bpp8, aff; int bw, bh; float turn, scale; int pal = 0; };
    std::vector<Obj> objs;             // the engine's sprites shown (to place the figures among them)
    bool map1d = false;
    uint32_t bound = 32;
    // each figure: its place among the other sprites (its key sprite's priority and OAM entry), its sprites, the box of
    // its model; front first (the DS's order)
    struct Inst { int prio, oam; std::vector<int> pieces; float box[4]; uint32_t owner = 0; size_t v0 = 0, v1 = 0; uint32_t front_pals = 0; };   // (front_pals: its figure's "front")   // (owner: its track, its effects'; v0-v1 its model's verts)
    bool piece[128] = {};              // the OAM entries drawn from the figures (tiles2d: their affine sprites')
    std::vector<Inst> insts;
    // the models: triangles in the screen's DS pixels (z toward the viewer, 0-1, the front figure nearest), materials
    std::vector<models::MeshVert> verts;
    std::vector<const models::Material *> mats;
    std::vector<HiresTri> ptris;       // the effects' cards (mg_particles; tex: an index into pmats), as figure_tris hands them over
    std::vector<const models::Material *> pmats;
    std::vector<uint32_t> vtint;       // each vertex's colour times (0xRRGGBB, 0 none: its sprite's palette, Pose "tint")
    std::vector<uint32_t> vemi;        // each vertex's glow (0xRRGGBB, 0 none: its pose's)
    // each vertex's water (its pose's "water"): y the line (DS pixels of the screen; NaN none), below it the model alpha
    // (0-1) see-through, eased in over soft DS pixels across the line -- figure_tris cuts its triangles there
    struct Water { float y, alpha, soft; };
    std::vector<Water> vwater;
    // the figures' own shadows ("shadow"): each an outline (x, y pairs, the screen's DS pixels, convex), its colour
    // (0xRRGGBB) and see-through (alpha); drawn behind every figure
    struct Shadow { std::vector<float> xy; uint32_t rgb = 0; float alpha = 0.5f; };
    std::vector<Shadow> shadows;
    std::vector<float> zraw;           // each vertex's own depth (DS pixels toward the viewer, the nearest 0; later figures further)
    float box[4] = {};                 // the picture: x0, y0, w, h, DS pixels of the screen (round every figure)
    float amb = 0.5f, spec = 0.25f;    // their light (bmd_render.lit's)
    uint64_t gen = 0;                  // a change (the renderer draws the picture again)
    // tiles2d's: the screen they are on (-1 none)
    int screen = -1;
    // the OAM entry drawing the tile data address `data` at the screen's (X, Y) with that texel, -1 none
    int oam_at(uint32_t data, int X, int Y, int tx, int ty) const;
};

// The figures as the DS's 3D chip would hand them over (the 3D pass's HiresTri; mg3d's own renderer for the screen draws
// them as it draws the game's models): DS pixels on the screen, an orthographic view, eye space kEyeUnit view units a DS
// pixel (a 24-pixel Bob-omb is about Mario's height), lit by light 0. tex: the index into f.mats
constexpr float kEyeUnit = 0.8f;
void figure_tris(const FigureFrame &f, std::vector<HiresTri> &out);
// Touchless minigames' halo (game_rt.cpp mg_trace hands over the cursor's thing traced from its DS sprites): where those
// sprites are a figure's, its model's own outline instead -- the 3D chest, wider than its sprite, its lid opening out
// of it, a whole Wiggler. shape: the traced bits (w x h at x, y, DS dots, rows from the top, margin M round them); the
// figure covering most of them, its triangles filled into out -- sub x sub bits a DS dot (ox, oy: its corner in DS dots;
// ow x oh: its size in bits, kMaxW x kMaxH dots at most; its pictures' see-through texels left out; the line's dark rim
// laid over the model's soft edge), true; false: none (keep shape)
bool figure_shape(const FigureFrame &f, int x, int y, int w, int h, const uint8_t *shape, int &ox, int &oy, int &ow, int &oh,
                  uint8_t *out, int M = 8, int kMaxW = 160, int kMaxH = 96, int sub = 1);
// the orthographic view figure_tris draws with (HiresPresent::proj, column-major as the game's)
void figure_proj(float proj[16]);

struct MgFigures {
    // the figures of the scene mg_scene (a minigame's, or star select's) on sprite engine `engine` (0 A, 1 B)
    void frame(const uint8_t *mem, const HiresPresent &hp, uint32_t mg_scene, int engine, FigureFrame &out);
    const models::Material *lit_mat(const models::Material *m, uint32_t emi);
    const models::Material *gained_mat(const models::Material *m, const float gain[3]);

private:
    struct Track {
        int fig, pose, x, y; bool hf; double clock; uint32_t id;   // (the DS's pose, its clock)
        // what is drawn: the pose (behind the DS's while one leaves, or while one enters), its frame, and the ease into it
        int shown = -1, phase = 0;   // (phase 0: the DS's pose; 1: its enter playing; 2: the shown pose's leave playing)
        double shown_clock = 0, ease = 1, ease_len = 0;
        std::vector<models::Local> from, last;   // (the bones eased from; as last drawn)
        models::View from_view, last_view;   // (from_view's ax, ay: from the key entry's corner; last_view's: the screen's)
        double air = 0;   // (its DS pose's frames so far: a "hop"'s time in the air)
        double hold_ax = 0, hold_ay = 0;   // (while a leave plays: its place, from the key entry's corner)
        double from_floor[3] = {0, 0, 0}, last_floor[3] = {0, 0, 0};   // (its "floor": eased as its view)
    };
    struct EmitPt { uint64_t owner; int fx; float x, y, z, unit; };
    std::map<uint32_t, std::array<int, 2>> owner_place;   // each figure's last priority and OAM entry (its effects', once it is gone)
    bool effects(const uint8_t *mem, const HiresPresent &hp, FigureFrame &out, bool same, uint64_t state);
    void figures_gone(const uint8_t *mem, const HiresPresent &hp, FigureFrame &out);
    std::vector<EmitPt> emit_pts;      // the figures' effects' places, as last posed
    MgParticles parts;
    // a glowing pose's textures (a Bob-omb lit up before it goes off: the DS swaps its sprite's palette for a yellow one),
    // per material and glow colour
    std::map<std::pair<const models::Material *, uint32_t>, std::unique_ptr<models::Material>> lit_mats;
    std::map<std::pair<const models::Material *, std::string>, std::unique_ptr<models::Material>> swapped;   // (a pose's textures)
    uint32_t next_track = 0;
    std::vector<Track> tracks;         // last frame's figures (each keeps its animation's clock)
    std::vector<std::array<float, 4>> prev_boxes;
    std::vector<std::array<size_t, 2>> prev_vr;   // (and their verts)
    uint32_t last_hp = 0;
    uint64_t last_state = 0;
};

}  // namespace scene

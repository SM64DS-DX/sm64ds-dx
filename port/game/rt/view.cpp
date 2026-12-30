// What is drawn beyond the DS's own view: the clipper widened for 16:9 and for shadows cast from off screen, the draw
// distance, views taller than 4:3 (game_view), and which actors sleep off screen.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

#include "../snd7.h"
#include "runtime.h"
#include "split_view.h"   // (game_cam's settings, read-only: rt/split_view.cpp)
#include "view.h"

using rt::g_frames;   // (read-only view)
using rt::sm64ds_clip_margin; using rt::sm64ds_clip_wide; using rt::sm64ds_draw_far;   // (game_rt.cpp's game_cam writes them: read-only here)


int sm64ds_true_aspect = 0x1555, sm64ds_true_fov = 0xe38;   // the view the player sees (the clipper's, before the shadow margin)
// sm64ds_view_tall: a view taller than the DS's 4:3 (split screen's side-by-side halves) shows the DS's
// width and more above and below (game_view): T = (4:3) / the view's aspect, x4096; 0 a 4:3 or wide view.
// The clipper's view angle opens by T up and down, its aspect narrows by T: as wide as before, taller
// Bit 30 set: T is against 16:9 -- a widescreen view taller than 16:9 (split screen's 3-4 player quarters:
// the wide picture's width, more above and below)
// Bit 31 set: a view wider than 16:9 (split screen's two parts above and below), U (bits 0-26) the square root of
// how much wider than 16:9, x4096 -- the wide picture opened sideways by U and narrowed up and down by U, slid down
// (ultra_cull_height): the clipper's width as 16:9's times U, its height what the slid window reaches
// Bits 31 and 26 set: Widescreen's Fill, a view wider than 16:9 at 16:9's height (an ultra-wide window, co-op's shared
// screen, wide quarters), W (bits 0-25) how much wider than 16:9, x4096 -- the clipper's width as 16:9's times W, its
// height 16:9's
int sm64ds_view_tall = 0;
static bool g_view_tall_wide = false;
// Bits 27-29: the picture's part as the host lays it out in play, for present's 16:9 margins -- bit 29 sent, 28 the
// 16:9 setting, 27 the part narrower than 16:9 (split screen's halves and 16:10 quarters, a tall window): the
// window's shape alone, so it holds on the frame the parts change and the first in play after a load, where T
// (worked out from the last picture: in play or not) is a picture late
static uint32_t g_view_part = 0;
static int g_view_ultra = 0;
static int g_view_hplus = 0;
// ... its window over the 16:9 picture slid down (the host's lens shift, upload.mm ultra_lens_shift: its middle at
// c = -0.6 (1 - 1/U), a fifth of what's left out taken from the bottom): the culling covers 1/U + |c| = 0.6 + 0.4 / U of
// 16:9's height either way, the width as before (aspect 16:9 times U over that)
static double ultra_cull_height() { return 0.6 + 0.4 * 4096.0 / g_view_ultra + 0.01; }
EXPORT("game_view") void game_view(uint32_t tall) {
    g_view_part = (tall >> 27) & 7;
    if (tall >> 31) {   // (wider than 16:9)
        g_view_tall_wide = false;
        sm64ds_view_tall = 0;
        if ((tall >> 26) & 1) {   // (Fill: 16:9's height)
            g_view_ultra = 0;
            g_view_hplus = static_cast<int>(tall & 0x03FFFFFFu) > 4096 ? static_cast<int>(tall & 0x03FFFFFFu) : 0;
            return;
        }
        g_view_hplus = 0;
        g_view_ultra = static_cast<int>(tall & 0x07FFFFFFu) > 4096 ? static_cast<int>(tall & 0x07FFFFFFu) : 0;
        return;
    }
    g_view_ultra = 0;
    g_view_hplus = 0;
    g_view_tall_wide = (tall >> 30) & 1;
    tall &= 0x07FFFFFFu;
    sm64ds_view_tall = tall > 4096 ? static_cast<int>(tall) : 0;
}
// (present: this picture's HUD counters drawn out into the 16:9 margins -- player 1's game_view before the frame,
//  each other part's before its pass. They had gone by player 1's camera's 16:9 flag (game_cam, one for every pass,
//  from its last picture): the lives rows drawn out past the edges of tall halves -- a teammate's while player 1
//  aimed from a cannon, everyone's on the frame the parts split and the first in play after a load)
bool rt::view_margins(bool play) {
    if (play && (g_view_part & 4)) return (g_view_part & 2) && !(g_view_part & 1);
    return sm64ds_clip_wide && !sm64ds_view_tall;
}
extern "C" int sm64ds_clip_aspect(int aspect) {
    if (sm64ds_view_tall) aspect = static_cast<int>((long long)aspect * (g_view_tall_wide ? 4 : 3) / 3 * 4096 / sm64ds_view_tall);
    else if (g_view_ultra) aspect = static_cast<int>(aspect * 4.0 / 3.0 * g_view_ultra / 4096.0 / ultra_cull_height());
    else if (g_view_hplus) aspect = static_cast<int>(aspect * 4.0 / 3.0 * g_view_hplus / 4096.0);
    else if (sm64ds_clip_wide) aspect = aspect * 4 / 3;
    sm64ds_true_aspect = aspect;
    if (sm64ds_clip_margin) aspect = aspect * 5 / 4;
    return aspect;
}
// SM64DS_CLIP_FAR=k (map renders): the clipper's far distance k times the camera's -- a camera
// high above the level culls nothing
extern "C" int sm64ds_clip_far(int far) {
    static const int k = std::getenv("SM64DS_CLIP_FAR") ? std::atoi(std::getenv("SM64DS_CLIP_FAR")) : 1;
    return far * std::max(k, 1) * sm64ds_draw_far;
}
// An actor past its own draw distance (mClipDistance) but within sm64ds_draw_far times it, in the view:
// drawn though culled as on the DS (dActor_c::BeforeRender) -- once it has behaved (placed its model);
// it behaves, or sleeps, as on the DS. By unique id; dActor_c::BeforeBehavior notes it each frame.
static std::unordered_set<uint32_t> g_far_drawn;
void sm64ds_far_note(unsigned id, int r, int thresh) {
    if (sm64ds_draw_far > 1 && r != 0x7FFFFFFF && r > thresh && (long long)r <= (long long)thresh * sm64ds_draw_far) g_far_drawn.insert(id);
    else g_far_drawn.erase(id);
}

extern "C" int sm64ds_clip_fov(int fov) {   // the half angle (65536 a turn), capped at 60 degrees
    if (sm64ds_view_tall) {   // (a tall view: tan of the half angle times T)
        const double a = std::atan(std::tan(fov * 6.283185307179586 / 65536.0) * sm64ds_view_tall / 4096.0);
        fov = std::min(static_cast<int>(a * 65536.0 / 6.283185307179586), 0x2AAA);
    }
    else if (g_view_ultra) {   // (wider than 16:9: tan of the half angle times the window's height, slid: ultra_cull_height)
        const double a = std::atan(std::tan(fov * 6.283185307179586 / 65536.0) * ultra_cull_height());
        fov = static_cast<int>(a * 65536.0 / 6.283185307179586);
    }
    sm64ds_true_fov = fov;
    return sm64ds_clip_margin ? std::min(fov * 5 / 4, 0x2AAA) : fov;
}
// The shadow margin draws actors a little past the view's edges (for their shadows), but they must
// not come alive there: an actor that sleeps off screen (dActor_c mFlags bit 0) sleeps outside the
// view the player sees, as on the DS (a Scuttlebug past the edge of Big Boo's Haunt's courtyard
// walked and stepped on, out of sight). sm64ds_offview: a camera-space point (fx, view units) with
// its clip radius outside that view (dActor_c::BeforeBehavior, hostfix_manual.json)
int sm64ds_behave_off = 0;
int sm64ds_offview(const int *cs, int radius) {
    if (!sm64ds_clip_margin) return 0;
    const double x = cs[0] / 4096.0, y = cs[1] / 4096.0, depth = -cs[2] / 4096.0, r = radius / 4096.0 * 1.2;
    if (depth < -r) return 1;   // behind the camera
    const double ty = std::tan(sm64ds_true_fov * 6.283185307179586 / 65536.0), tx = ty * sm64ds_true_aspect / 4096.0;
    return std::fabs(x) > depth * tx + r || std::fabs(y) > depth * ty + r;
}
// An actor drawn before it has ever behaved -- asleep in the shadow margin past the view's edges,
// it never ran its update, so its model's matrix was never set and it drew at the level's origin
// (the castle grounds' cannon, sunk under its grate, appeared under the moat bridge in the opening
// fly-by). With the margin on, such an actor, outside the view the player sees, is not drawn
// until it has behaved once (in the view, as on the DS: the moat's water sleeps there and draws). By unique id
// (fBase_c +4: never reused).
static std::unordered_set<uint32_t> g_behaved;
static std::unordered_set<uint32_t> g_offview;   // actors this frame outside the view the player sees (in the margin)
void sm64ds_actor_behaved(unsigned id) { g_behaved.insert(id); }
void sm64ds_actor_view(unsigned id, int off) { if (off) g_offview.insert(id); else g_offview.erase(id); }
// The continuation (the host's, Enhanced / Cinematic): an actor that sleeps off screen plays no sound
// -- a Goomba walking beside Mario fell silent the moment the camera turned from it (as on the DS).
// Which actors sleep now and where (dActor_c::BeforeBehavior, each update; a host fix), so the host
// can keep a nearby one's last sounds going at its place for a little while, fading. Read only.
static std::unordered_map<uint32_t, SleepNote> g_sleeping;
void sm64ds_actor_state(void *actor, int off) {
    if (snd7::quality() == 0 || !actor) return;   // (Original: nothing)
    const uint8_t *a = static_cast<const uint8_t *>(actor);
    const uint32_t flags = *reinterpret_cast<const uint32_t *>(a + 0xb0), uid = *reinterpret_cast<const uint32_t *>(a + 4);
    // asleep off screen: the clip test on (bit 0) and off screen (bit 3, the game's) or outside the
    // view the player sees (the port's shadow margin); not in a hidden area (bit 5)
    const bool asleep = (flags & 1) && ((flags & 8) || off) && !(flags & 0x20);
    if (!asleep) { g_sleeping.erase(uid); return; }
    SleepNote &s = g_sleeping[uid];
    std::memcpy(s.pos, a + 0x5c, sizeof s.pos);
    s.frame = g_frames;
}
// Only actors known to draw at the level's origin until placed: the cannon (actor 207, sunk under
// its grate), the players not in play (191: the file's other characters' player actors, never
// updated -- in the new file's fly-by Mario stood in mid air under the moat bridge) and the ambient birds and fish
// (343, 344: a bird stood at his feet, the same way). Others that never behave place their own models (Jolly
// Roger Bay's actor 13 among them), and hiding them all cost the ray tracer about 5 ms a frame there
// for nothing seen.
int sm64ds_actor_unplaced(unsigned id, unsigned actor) {
    // SM64DS_UNPLACED_LOG=1: each actor type drawn here before it has ever behaved, once (to audit the list)
    static const bool log = std::getenv("SM64DS_UNPLACED_LOG") != nullptr;
    if (log && sm64ds_clip_margin && g_offview.count(id) && !g_behaved.count(id)) {
        static std::unordered_set<unsigned> seen;
        if (seen.insert(actor).second) std::fprintf(stderr, "unplaced: actor %u (uid %u)\n", actor, id);
    }
    return sm64ds_clip_margin && (actor == 207 || actor == 191 || actor == 343 || actor == 344) && g_offview.count(id) && !g_behaved.count(id);
}
// The general rule behind that list, model by model: an actor drawn only for the margin that has never
// behaved may not have placed its models yet -- a model whose matrix still has no translation (as its
// constructor left it) while the actor stands away from the level's origin would draw there, not where
// the actor is. That model is not drawn; the actor's others, and every model once it has behaved, are.
// (The castle's four tower flags stood under the moat bridge, actor 342.)
// sm64ds_actor_render: dActor_c::BeforeRender, every actor; sm64ds_model_unplaced: dExtSimpleModel_c /
// dExtCommonModel_c::Render (hostfix_manual.json). A model is the actor's own if it lies inside the
// actor's object (models are members), so anything drawn outside an actor's render is never matched.
static const char *g_margin_actor;
void sm64ds_actor_render(const void *actor, unsigned id) {
    g_margin_actor = sm64ds_clip_margin && g_offview.count(id) && !g_behaved.count(id) ? static_cast<const char *>(actor) : nullptr;
}
int sm64ds_model_unplaced(const void *model, const int32_t *mtx) {
    const char *a = g_margin_actor;
    if (!a || static_cast<const char *>(model) < a || static_cast<const char *>(model) >= a + 0x1000) return 0;
    if (mtx[9] || mtx[10] || mtx[11]) return 0;   // placed (translation at 0x24)
    const int32_t *pos = reinterpret_cast<const int32_t *>(a + 0x5c);
    for (int k = 0; k < 3; ++k)
        if (std::abs(pos[k] / 4096) > 50) {   // stands away from the origin: the model would not be where it is
            static const bool log = std::getenv("SM64DS_UNPLACED_LOG") != nullptr;
            if (log) {
                static std::unordered_set<unsigned> seen;
                const unsigned aid = *reinterpret_cast<const uint16_t *>(a + 0xc);
                if (seen.insert(aid).second) std::fprintf(stderr, "unplaced model: actor %u at %d %d %d\n", aid, pos[0] / 4096, pos[1] / 4096, pos[2] / 4096);
            }
            return 1;
        }
    return 0;
}
int sm64ds_far_drawn(unsigned id) { return g_far_drawn.count(id) && g_behaved.count(id); }
// The shadow margin's reach: an actor within it of the camera is drawn (into the ray tracer's scene)
// whichever way the camera faces -- behind it, above or below the view -- since its shadow can fall
// into the view from anywhere near. (Tilting the camera down took Big Boo's Haunt's shed and fences
// out of the clipper's view and their shadows off the yard; they moved as it tilted.)
// r: dClipper::ClipSphere's result (the depth, or 0x7FFFFFFF outside); fx view units (game / 8).
// SM64DS_SHADOW_REACH=n (view units) changes it, 0 off.
int sm64ds_shadow_reach(const int *cs, int radius, int r) {
    if (!sm64ds_clip_margin || r != 0x7FFFFFFF) return r;
    static const double reach = std::getenv("SM64DS_SHADOW_REACH") ? std::atof(std::getenv("SM64DS_SHADOW_REACH")) : 800.0;
    const double x = cs[0] / 4096.0, y = cs[1] / 4096.0, z = cs[2] / 4096.0;
    if (std::sqrt(x * x + y * y + z * z) - radius / 4096.0 > reach) return r;
    return std::max(0, -cs[2]);   // its depth (0 behind the camera): near enough for the distance cut
}

// view.h's writable reference, B: audio's cont_fill, in game_rt.cpp, erases the expired notes)
namespace rt {
std::unordered_map<uint32_t, SleepNote> &g_sleeping = ::g_sleeping;
}

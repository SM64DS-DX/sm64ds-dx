// Every player's part of a recording (team.h).
#include "core/session/team.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include "core/app/options.h"
#include "core/app/session.h"
#include "core/game/game_calls.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/input/mapper.h"
#include "core/layout/layout.h"
#include "core/session/netlink.h"
#include "core/session/vs_flow.h"
#include "core/settings/settings.h"
#include "game_guest.h"

namespace session {

struct TeamPad { int keys = 0, sx = 0, sy = 0, cx = 0, cy = 0; 
    bool operator==(const TeamPad &o) const { return keys == o.keys && sx == o.sx && sy == o.sy && cx == o.cx && cy == o.cy; } };
static TeamPad g_noted[4], g_replayed[4];

static void send(int k, const TeamPad &p) {
    const int cx = g_set.cam_invert ? -p.cx : p.cx, cy = g_set.cam_invert ? -p.cy : p.cy;   // (Invert camera: as player 1's, game_step)
    if (netlink_local_players() > 1) netlink_local_pad(k, (uint16_t)p.keys, (int16_t)p.sx, (int16_t)p.sy, (int16_t)cx, (int16_t)cy);
    else game_call_coop_pad(&g_game, (uint32_t)k, (uint32_t)p.keys, p.sx, p.sy, cx, cy);
}

void team_pad(int k, uint32_t keys, int sx, int sy, int cx, int cy) {
    const TeamPad p{(int)keys, sx, sy, cx, cy};
    if (!(p == g_noted[k & 3])) { g_noted[k & 3] = p; g_rec.act("in", {k, p.keys, sx, sy, cx, cy}); }
    send(k, p);
}

void team_note_pads() {
    static int last = -1;
    if (const int n = pads_connected_n(); g_rec.f && n != last) { last = n; g_rec.act("pads", {n}); }
}

// the view past the rooms' edges, each picture's, and whether it is indoors: the camera keeps inside by them (game_cam)
static int view_word() {
    int w = g_view_indoors ? 1 << 16 : 0;
    for (int k = 0; k < 4; ++k) w |= (int)((g_view_void_l[k] & 3) | (g_view_void_r[k] & 3) << 2) << (4 * k);
    return w;
}

struct Pass { bool on; uint32_t shape; bool operator==(const Pass &o) const { return on == o.on && shape == o.shape; } };
static Pass g_passes[4], g_passes_noted[4];   // (since the last step; as last recorded)
static bool g_pass_replay, g_pass_done[4];   // (a replay: the ones it has done since its last step)

bool team_pass(int who, uint32_t *shape) {
    who &= 3;
    if (!g_pass_replay) { g_passes[who] = {true, *shape}; return true; }
    const Replay::Pass &p = g_replay.pass_now[who];
    // (test runs: SM64DS_REPLAY_PASSES=own -- co-op's parts as this build splits them, not as they were on the day: a
    //  recorded session under another rule for splitting and joining)
    static const bool own = std::getenv("SM64DS_REPLAY_PASSES") && std::strcmp(std::getenv("SM64DS_REPLAY_PASSES"), "own") == 0;
    const bool on = own && g_coop_n > 1 ? g_opt.split > 1 && g_coop_lead[who] == who && who < g_coop_n : p.on;
    if (!on || g_pass_done[who]) return false;
    if (g_replay.same_shape && p.shape) *shape = p.shape;
    return g_pass_done[who] = true;
}

void team_passes_due(unsigned next_step) {
    g_pass_replay = true;
    g_replay.passes_before(next_step);
    for (bool &d : g_pass_done) d = false;
}

void team_passes_done() {
    bool any = false;
    for (int k = 1; k < 4; ++k) {
        uint32_t shape = g_replay.pass_now[k].shape, at = 0;
        if (!team_pass(k, &shape)) continue;
        any = true;
        game_call_view(&g_game, shape);
        game_call_vs_view(&g_game, (uint32_t)k, &at);
    }
    if (any) game_call_view(&g_game, g_view_tall | g_view_part);
}

void team_note_step() {
    for (int k = 1; k < 4; ++k) {
        if (g_rec.f && !(g_passes[k] == g_passes_noted[k])) { g_passes_noted[k] = g_passes[k]; g_rec.act("pass", {k, g_passes[k].on, (int)g_passes[k].shape}); }
        g_passes[k] = {};
    }
    if (!g_rec.f) return;
    static int native = -2, look = -1, view = -1, w = 0, h = 0;
    if (g_split_native != native) { native = g_split_native; g_rec.act("native", {native}); }
    if ((g_look_held ? 1 : 0) != look) { look = g_look_held; g_rec.act("look", {look}); }
    if (const int v = view_word(); v != view) { view = v; g_rec.act("view", {v}); }
    // (the shape of player 1's picture: what it leaves out sleeps, and the actors awake draw on the random numbers. Live
    //  play works it out with each picture, a replay draws only some)
    static uint32_t tall = ~0u, part = ~0u;
    if (g_view_tall != tall || g_view_part != part) { tall = g_view_tall; part = g_view_part; g_rec.act("shape", {(int)tall, (int)part}); }
    if (g_hud_win_w != w || g_hud_win_h != h) { w = g_hud_win_w; h = g_hud_win_h; g_rec.act("window", {w, h}); }
}

void team_do(const Replay::Act &a, const std::function<void(VsChoice)> &apply, const std::function<void()> &ask) {
    const int *v = a.v;
    auto is = [&](const char *n) { return std::strcmp(a.name, n) == 0; };
    auto answer = [&](VsChoice r) { if (r != VsChoice::None) apply(r); };
    if (is("in")) g_replayed[v[0] & 3] = TeamPad{v[1], v[2], v[3], v[4], v[5]};
    else if (is("pads")) { g_replay.pads = v[0]; if (vs_choice_open()) vs_choice_set_pads(v[0]); }
    else if (is("native")) g_split_native = v[0];
    else if (is("look")) g_look_held = v[0] != 0;
    else if (is("view")) g_replay.view = v[0];
    else if (is("window")) {
        const float was = v[1] > 0 ? (float)v[0] / v[1] : 0, now = (float)g_opt.width / std::max(1, g_opt.height);
        g_replay.same_shape = was > now * 0.98f && was < now * 1.02f;
        if (was > 0 && !g_replay.same_shape)
            std::fprintf(stderr, "sm64ds: replay: played in a %d x %d window from frame %u -- pictures of another shape split the screen their own way\n", v[0], v[1], a.frame);
    }
    else if (is("shape")) { g_replay.shaped = true; g_replay.tall = (uint32_t)v[0]; g_replay.part = (uint32_t)v[1]; }
    else if (is("ask")) ask();
    else if (is("step")) vs_choice_step(v[0], v[1]);
    else if (is("confirm")) answer(vs_choice_confirm());
    else if (is("cancel")) answer(vs_choice_cancel());
    else if (is("pick")) answer(vs_choice_pad(v[0], v[1], v[2] != 0, v[3] != 0));
    else if (is("colour")) vs_choice_pad_dy(v[0], v[1]);
    else if (is("picked")) answer(vs_choice_tick());
    else if (is("join")) coop_join(0, 0);
    else if (is("leave")) coop_leave(v[0]);
    else if (is("switch")) game_call_coop_switch(&g_game, (uint32_t)v[0]);
    else if (is("quit")) vs_quit();
    else std::fprintf(stderr, "sm64ds: replay: \"%s\" at frame %u is from a newer version, left out\n", a.name, a.frame);
}

void team_step() {
    if (g_replay.view >= 0) {
        g_view_indoors = g_replay.view >> 16 & 1;
        for (int k = 0; k < 4; ++k) { g_view_void_l[k] = (uint32_t)g_replay.view >> (4 * k) & 3; g_view_void_r[k] = (uint32_t)g_replay.view >> (4 * k + 2) & 3; }
    }
    if (g_replay.shaped && g_replay.same_shape) { g_view_tall = g_replay.tall; g_view_part = g_replay.part; }
    if (vs_choice_page() == 1) return;   // (the colour page: the controllers pick, nothing goes to the players)
    const int n = netlink_local_players() > 1 ? netlink_local_players() : g_coop_n;
    for (int k = 1; k < n && k < 4; ++k) send(k, g_replayed[k]);
}

}  // namespace session

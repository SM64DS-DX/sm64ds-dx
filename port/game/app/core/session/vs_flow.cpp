// The VS and co-op boards' flow (vs_flow.h).
#include "core/session/vs_flow.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "core/app/options.h"
#include "core/app/session.h"
#include "core/app/split_pace.h"
#include "core/audio/audio.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/input/mapper.h"
#include "core/input/replay.h"
#include "core/settings/settings.h"
#include "core/ui/menu.h"
#include "platform/platform.h"
#include "core/session/netlink.h"
#include "game_guest.h"

using namespace sound;

// The VS screens' hints: this controller's confirm and back buttons, as it names them (the menus' mapping: a
// Nintendo pad confirms with its A, the others with their east button, B or circle -- the DS's layout)
void vs_hint_buttons(plat::Pad c) {
    if (const char *e = std::getenv("SM64DS_PAD_GLYPHS")) {   // (test runs: "confirm,back" symbol names, or "keys")
        std::string s = e, a = s.substr(0, s.find(',')), b = s.find(',') == std::string::npos ? "" : s.substr(s.find(',') + 1);
        vs_choice_set_hint_mode(true, s == "keys");
        vs_choice_set_buttons(a.c_str(), b.c_str());
        return;
    }
    const bool g = plat::pad_gamepad(c);
    vs_choice_set_hint_mode(true, !g);   // (no controller: the keys)
    if (!g) { vs_choice_set_buttons("", ""); return; }
    const std::string kind = plat::pad_kind(c);
    const bool nin = pad_pro(kind);
    const std::string a = plat::pad_symbol(c, nin ? plat::pb_a : plat::pb_b), b = plat::pad_symbol(c, nin ? plat::pb_b : plat::pb_a);
    vs_choice_set_buttons(a.c_str(), b.c_str());
    {   // (and the DS's A, B, X, Y as play maps them -- pad_read: by label on a Nintendo pad, by position on the others)
        const bool nint = nin || pad_nintendo(kind);
        const plat::PadButton ds[4] = {nint ? plat::pb_a : plat::pb_b, nint ? plat::pb_b : plat::pb_a, nint ? plat::pb_x : plat::pb_y, nint ? plat::pb_y : plat::pb_x};
        std::string n[4];
        for (int i = 0; i < 4; ++i) n[i] = plat::pad_symbol(c, ds[i]);
        vs_choice_set_ds_buttons(n[0].c_str(), n[1].c_str(), n[2].c_str(), n[3].c_str());
    }
}

// The VS choice board (vs_choice.h): the game asked who is playing (the VS lobby opened alone after
// the title) -- up over the lobby, the game waiting, unless this game is already linked
int pads_connected() {
    if (const char *e = std::getenv("SM64DS_PADS")) return std::atoi(e);   // (test runs: as if this many)
    return pads_connected_n();
}


namespace session {

void vs_board_step(int dx, int dy) { g_rec.act("step", {dx, dy}); vs_choice_step(dx, dy); }
VsChoice vs_board_confirm() { g_rec.act("confirm"); return vs_choice_confirm(); }
VsChoice vs_board_cancel() { g_rec.act("cancel"); return vs_choice_cancel(); }

void vs_ask(FlowHost &host, bool batch) {
    if (!netlink_take_ask() || netlink_role() != NET_NONE || (g_opt.split > 0 && g_coop_n <= 1)) return;
    g_rec.act("ask");
    if (g_coop_n > 1) {   // (VS from the title: the co-op team breaks up -- VS seats its own players)
        std::fprintf(stderr, "sm64ds: co-op: ended for VS\n");
        g_coop_n = 0; g_opt.split = 0; g_coop_pad_set = false;
        for (plat::Pad &c : g_coop_pad) c = 0;
    }
    vs_choice_set_pads(pads_connected());
    vs_choice_show();
    vs_hint_buttons(g_opt.split > 0 ? split_pad(0) : active_pad());
    if (const char *e = std::getenv("SM64DS_VS_CHOICE"); e && std::strcmp(e, "back") == 0) {   // (test runs: Back on how many)
        if (!std::getenv("SM64DS_VS_CHOICE_DELAY")) vs_apply(host, vs_choice_cancel(), batch);
    } else if (e) {   // (test runs: that choice made, 0..5 -- at once, or after
        const int want = std::atoi(e);   //  SM64DS_VS_CHOICE_DELAY frames of the board up, the game waiting)
        if (want >= 4) { vs_choice_step(0, 1); if (want == 5) vs_choice_step(1, 0); }
        else for (int i = 0; i < want; ++i) vs_choice_step(1, 0);
        if (!std::getenv("SM64DS_VS_CHOICE_DELAY")) vs_apply(host, vs_choice_confirm(), batch);
        if (vs_choice_page() == 2) vs_apply(host, vs_choice_test_mode(std::getenv("SM64DS_VS_MODE")), batch);   // (the mode: SM64DS_VS_MODE="battle[,5]", Star Search unset)
        vs_colours_test(host, batch);
    }
}

// (test runs, the colour page up: SM64DS_VS_COLOURS="1,0" -- each controller's colour locked in, "~k"
// only its cursor there; unset, each its own number's)
void vs_colours_test(FlowHost &host, bool batch) {
    if (vs_choice_page() != 1) return;
    if (std::getenv("SM64DS_VS_COLOURS_DELAY") && !host.colours_due()) return;   // (SM64DS_VS_COLOURS_DELAY=frames: picked that many frames into the page)
    static std::string def;
    const char *e = std::getenv("SM64DS_VS_COLOURS");
    if (!e) { def.clear(); for (int p = 0; p < vs_choice_players(); ++p) def += (p ? "," : "") + std::to_string(p); e = def.c_str(); }
    vs_apply(host, vs_choice_test_colours(e), batch);
}

void vs_apply(FlowHost &host, VsChoice c, bool batch) {
    host.render_wait();
    if (g_coop_asking) {   // the adventure's board: Solo, or the team with their characters
        if (c == VsChoice::Practice) {
            g_coop_asking = false;
            game_call_coop_answer(&g_game, 1);
            std::fprintf(stderr, "sm64ds: co-op: the adventure solo\n");
        } else if (c == VsChoice::Picked) {
            g_coop_asking = false;
            const int n = vs_choice_players();
            uint32_t packed = (uint32_t)n;
            for (int k = 0; k < n && k < 4; ++k) {
                const int ch = vs_choice_character(k);
                packed |= (uint32_t)(ch < 0 ? 3 : ch) << (8 + 4 * k);
                g_coop_pad[k] = split_pad(k);
            }
            g_coop_pad_set = true;
            coop_cols_from_board();   // (their Yoshis' colours, as locked in)
            g_coop_n = n;
            g_opt.split = g_coop_shared ? 0 : n;
            split_pans(n);
            game_call_coop_answer(&g_game, packed);
            std::fprintf(stderr, "sm64ds: co-op: the adventure for %d (characters %08x) at step %llu\n", n, packed, (unsigned long long)g_step_frame);
        }
        return;
    }
    if (c != VsChoice::None && c != VsChoice::Picked && c != VsChoice::Back) g_vs_solo = c == VsChoice::Practice;   // (Practice: VS alone on this Mac)
    switch (c) {
    case VsChoice::Back:   // (Back on how many: out of VS, to the title -- as the pause's Quit VS)
        g_vs_quit_now = true;
        std::fprintf(stderr, "sm64ds: VS: left from the board\n");
        break;
    case VsChoice::Split2: case VsChoice::Split3: case VsChoice::Split4: {
        const int n = c == VsChoice::Split2 ? 2 : c == VsChoice::Split3 ? 3 : 4;
        // split screen as ONE game, a camera, a picture and a HUD per player
        netlink_local(n);
        g_opt.split = n;
        split_pans(n);
        g_set.layout = g_opt.layout = SINGLE;
        host.set_layout(SINGLE);
        break;
    }
    case VsChoice::LanHost:
        if (netlink_role() == NET_NONE) netlink_host(g_opt.vs_port, "Super Mario 64 DS");
        break;
    case VsChoice::LanJoin:
        host.vs_exec(false, true);
        break;
    case VsChoice::Picked: {   // the colour page done: each controller plays its own number's game, in the colour it chose
        const int n = vs_choice_players();
        static const char *names[8] = {"green", "red", "blue", "yellow", "pink", "light blue", "purple", "orange"};
        uint32_t packed = 0x80000000u;
        bool used[8] = {};
        int col[4];
        for (int g = 0; g < n; ++g) { col[g] = vs_choice_colour(g); used[col[g]] = true; }
        for (int g = n, c = 0; g < 4; ++g) { while (c < 7 && used[c]) ++c; col[g] = c; used[c] = true; }   // (the rest: the colours not taken, to walk off)
        for (int g = 0; g < 4; ++g) { g_pad_of_game[g] = g; packed |= (uint32_t)col[g] << (8 * g); }
        g_vs_colours = packed;
        std::fprintf(stderr, "sm64ds: VS colours: player 1 %s, 2 %s, 3 %s, 4 %s\n", names[col[0]], names[col[1]], names[col[2]], names[col[3]]);
        game_call_vs_go(&g_game, (uint32_t)n);   // (straight on: no TOUCH TO START once everyone has chosen)
        break;
    }
    default: break;   // practice: alone, its Yoshi's colour picked on the page; then (Picked) the lobby goes straight on,
                      // "Practice alone?" answered Yes (game_rt.cpp sm64ds_vs_go)
    }
}

void vs_pause_pick() {
    if (g_vs_pause_sel == 1) { g_vs_howto = true; g_vs_pause = false; return; }   // How to Play, then back to the match
    g_vs_pause = false;
    if (g_vs_pause_sel == 2) {   // Quit VS: the lead's game to the title; the players' games close once it is there
        g_rec.act("quit");
        vs_quit();
    }
}
void vs_quit() {
    g_vs_quit_now = true;
    g_vs_split_end_at = 1;
    std::fprintf(stderr, "sm64ds: VS: quit from the pause\n");
}

void vs_pause_pads(FlowHost &host) {
    static uint32_t was[4];
    vs_howto_check();
    const bool can = host.have_frame() && !menu_open() && (host.frame().play || g_vs_pause || g_vs_howto);   // (the in-game menu's presses: its own)
    for (int p = 0; p < g_opt.split && p < 4; ++p) {
        const plat::Pad pc = split_pad(g_pad_of_game[p]);
        const uint32_t keys = pc ? pad_read(pc).keys : 0, down = keys & ~was[p];
        was[p] = keys;
        if (!can || !down) continue;
        if (g_vs_howto) {   // (any player: A, B or Start -- back to the match, or to the pause it came from)
            if (down & (BTN_A | BTN_B | BTN_START)) g_vs_howto = false;
            continue;
        }
        if (!g_vs_pause) {
            if (down & BTN_START) { g_vs_pause = true; g_vs_pause_sel = 0; g_vs_pause_by = p; std::fprintf(stderr, "sm64ds: VS paused by player %d\n", p + 1); }
            continue;
        }
        if (down & (BTN_LEFT | BTN_UP)) g_vs_pause_sel = std::max(0, g_vs_pause_sel - 1);
        else if (down & (BTN_RIGHT | BTN_DOWN)) g_vs_pause_sel = std::min(2, g_vs_pause_sel + 1);
        else if (down & BTN_START) g_vs_pause = false;
        else if (down & BTN_B) g_vs_pause = false;
        else if (down & BTN_A) vs_pause_pick();
    }
}

// The course select on the hall: its arrows take a click, as the D-pad steps
static Box g_course_arrows[2];
void vs_course_arrows(const Box &left, const Box &right) { g_course_arrows[0] = left; g_course_arrows[1] = right; }
uint32_t vs_course_click(float x, float y) {
    if (g_vs_course_state == 0xFFFFFFFFu || !(g_vs_course_state & 0x100)) return 0;
    for (int i = 0; i < 2; ++i) {
        const Box &b = g_course_arrows[i];
        const float m = b.w * 0.25f;   // (a little round them too)
        if (b.on && x >= b.x - m && x < b.x + b.w + m && y >= b.y - m && y < b.y + b.h + m) return i ? BTN_RIGHT : BTN_LEFT;
    }
    return 0;
}

void vs_howto_check() {
    {   // VS Battle's How to Play, the first time a Battle match begins on this Mac (then from the pause)
        static bool asked = false;
        uint32_t bt = 0;
        if (!asked && ok(game_call_battle(&g_game, 0, &bt), "game_battle") && (bt >> 31) && (bt & 0x4000)) {   // (Battle in play, its countdown up)
            asked = true;
            int seen = 0;   // (the app's preferences: NSUserDefaults on the Mac)
            const bool test = g_opt.frames > 0;   // (a scripted run: neither shown unasked nor remembered -- it shares the app's settings)
            if (std::getenv("SM64DS_HOWTO") || (!test && !(plat::pref_int("SM64DS.battle_howto_seen", seen) && seen))) {
                g_vs_howto = true;
                if (!test) plat::set_pref_int("SM64DS.battle_howto_seen", 1);
                std::fprintf(stderr, "sm64ds: VS Battle: How to Play shown\n");
            }
        }
    }
}

// The views' pictures into the window (or a shot): each scaled into its part with a plain textured
// quad -- one small pipeline per target format
// Split screen VS, Start: every game holds (the shared memory's hold) and the window shows Continue / Quit VS;
// any player's Start pauses, any player moves and picks, Start again carries on
// Co-op drop-in (the design: Start on another controller): in the adventure, in play, Start on a controller
// that isn't playing yet joins the team as the next player (up to four) -- split screen opens, the game seats them
// beside player 1 at once (game_rt.cpp, sm64ds_coop_join). Player 1 keeps the controller they were on.
void coop_join(plat::Pad p1, plat::Pad pc) {
    if (g_coop_n >= 4) return;
    if (g_coop_n < 2) { g_coop_pad[0] = p1; g_coop_n = 1; g_coop_pad_set = true; }
    g_coop_start_wait |= (uint8_t)(1 << g_coop_n);
    g_coop_pad[g_coop_n++] = pc;
    g_opt.split = g_coop_shared ? 0 : g_coop_n;
    split_pans(g_coop_n);
    std::fprintf(stderr, "sm64ds: co-op: player %d joined (%s)\n", g_coop_n, pc ? plat::pad_vendor(pc, "a controller").c_str() : "the recording's");
}
// a co-op player leaves (their controller gone, or Select held): the game takes them off, the last player moves into
// their place (controller too), the split screen closes up
void coop_join_pads(FlowHost &host) {
    host.render_wait();
    static bool was[8];
    static plat::Pad p1_prev;   // (held weakly: weak_pad)
    const bool team = g_coop_n > 1;
    if (team && !g_coop_pad_set) {   // (SM64DS_COOP: the team from the start -- the controllers in this Mac's order)
        for (int k = 0; k < g_coop_n && k < 4; ++k) g_coop_pad[k] = split_pad(k);
        g_coop_pad_set = true;
    }
    // drop-out: an extra player's controller gone -- they leave (the last player takes their place), the team shrinks
    for (int k = 1; team && k < g_coop_n && k < 4; ++k) {
        const plat::Pad pc = weak_pad(g_coop_pad[k]);
        if (pc && plat::pad_listed(pc)) continue;
        if (!pc && std::getenv("SM64DS_COOP")) continue;   // (test runs: players with no controller stay)
        std::fprintf(stderr, "sm64ds: co-op: player %d's controller gone\n", k + 1);
        coop_leave(k);
        return;
    }
    const plat::Pad p1 = weak_pad(g_coop_n > 1 ? g_coop_pad[0] : p1_prev);
    const bool can = g_coop_adv && host.have_frame() && host.frame().play && netlink_local_players() <= 1 && !vs_choice_open() && (team || g_opt.split == 0) &&
                     g_coop_n < 4;
    int i = 0;
    for (const plat::Pad pc : plat::pads()) {
        plat::PadState g;
        if (!plat::pad_state(pc, g)) continue;
        const bool m = g.pressed[plat::pb_menu], down = m && !was[i & 7];
        was[i & 7] = m;
        ++i;
        bool playing = pc == p1;
        for (int k = 1; k < g_coop_n && k < 4; ++k) playing |= g_coop_pad[k] == pc;
        if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr && down)   // (debugging: a Start that may join)
            std::fprintf(stderr, "co-op join: Start on %s -- can %d (adventure %d, frame %d, play %d, board %d, split %d, players %d) player 1's %s, playing %d\n",
                         plat::pad_vendor(pc, "?").c_str(), (int)can, (int)g_coop_adv, (int)host.have_frame(), host.have_frame() ? (int)host.frame().play : -1,
                         (int)vs_choice_open(), g_opt.split, g_coop_n, p1 ? plat::pad_vendor(p1, "?").c_str() : "none", (int)playing);
        if (down && can && p1 && !playing) {
            g_rec.act("join");
            coop_join(p1, pc);
            break;
        }
    }
    p1_prev = g_coop_n > 1 ? g_coop_pad[0] : active_pad();
}

// Split screen's pacing (core/app/split_pace.h): native 60 or the DS's 30 while the screen is split, the parts' size and
// the window's rate -- tried when a place's part count is first seen, kept through co-op's merges, watched after (the
// CPU's and GPU's times of each split picture: split_pace_cpu / _gpu; its pictures and the game's steps counted too:
// cheap pictures that are not 60 a second are not native 60, a pause or a load is not load). Live windows only (a test run draws only its
// shots: g_split_native stays -1, native 60 as set). SM64DS_PACE_TRACE: every change, not only the try's verdicts
static pacing::SplitPacer g_split_pacer;
void split_pace_cpu(double ms) { g_split_pacer.cpu(ms); }
void split_pace_gpu(double ms) { g_split_pacer.gpu(ms); }
int split_probe(bool shown, uint32_t place, int w, int h, int rate) {
    pacing::SplitIn in;
    in.now = plat::now();
    in.shown = shown;
    in.players = local_players();
    in.parts = g_opt.split;
    in.want60 = g_set.framerate >= 2;
    in.smoother = g_set.split_quality == 0;
    in.may_switch = netlink_role() != NET_CHILD && (netlink_role() != NET_HOST || netlink_local_players() > 1);   // (a LAN match's children step as told at its start)
    in.place = place;
    in.w = w; in.h = h;
    in.views_built = g_views_built;
    in.steps = (int64_t)g_step_frame;
    in.single_rate = rate;
    in.top = g_set.framerate == 3 || g_set.framerate == 5 ? 120 : 60;   // (as the one-picture pacer's: core/app/pacing.cpp)
    static const double need = std::getenv("SM64DS_SPLIT_NATIVE_NEED") ? std::atof(std::getenv("SM64DS_SPLIT_NATIVE_NEED")) : 54.0;   // (testing: what keeps 60)
    in.need = need;
    pacing::SplitOut out;
    const bool changed = g_split_pacer.step(in, out);
    g_split_native = out.native;
    g_split_scale_k = out.k;
    static const bool tr = std::getenv("SM64DS_PACE_TRACE") != nullptr;
    if (tr && out.native < 0 && out.rate > 0 && out.rate != rate) std::fprintf(stderr, "sm64ds: split screen merged: the window %d -> %d (as before the split)\n", rate, out.rate);
    static int last_native = -1;
    if (changed && (g_split_pacer.probed() || tr || out.native != last_native))
        std::fprintf(stderr, "sm64ds: split screen, %d players in %d parts: %s -- %s, pictures at %.0f%%, the window at %d (counted: %.0f pictures, %.0f a part a second; watched: GPU %.1f ms, CPU %.1f ms)\n",
                     in.players, in.parts, g_split_pacer.last_note(), out.native == 1 ? "native 60" : out.native == 0 ? "the DS's 30" : "trying",
                     out.k * 100, out.rate, g_split_pacer.last_fps(), g_split_pacer.last_vps(), g_split_pacer.last_gpu(), g_split_pacer.last_cpu());
    last_native = out.native;
    return out.rate;
}

}  // namespace session

// A test run (core/app/run_batch.h).
#include "core/app/run_batch.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "core/app/options.h"
#include "core/app/session.h"
#include "core/audio/audio.h"
#include "core/audio/wav.h"
#include "core/ds.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/input/replay.h"
#include "core/layout/layout.h"
#include "core/session/netlink.h"
#include "core/session/team.h"
#include "core/session/vs_flow.h"
#include "platform/platform.h"
#include "game_guest.h"
using namespace sound;

extern "C" __attribute__((noinline, used)) void sm64ds_debug_watch(volatile uint8_t *p) {   // (a debugger's marker, SM64DS_WATCH)
    std::fprintf(stderr, "sm64ds: watch %p\n", (void *)p);
}

int run_batch(BatchHost &host) {
    g_window_w = g_opt.width; g_window_h = g_opt.height;
    // debugging: SM64DS_WATCH=<guest addr>@<frame> calls the marker (sm64ds_debug_watch, above) with that address's
    // host pointer before the frame, for a debugger watchpoint (lldb: b sm64ds_debug_watch, then watchpoint set expression)
    uint32_t watch_addr = 0;
    int watch_frame = -1;
    if (const char *w = std::getenv("SM64DS_WATCH")) std::sscanf(w, "%x@%d", &watch_addr, &watch_frame);
    // a replay of everyone's part (core/session/team.h): `step` the recording's game step, `held` how long it has been
    // waited for (a board up). f counts the pictures, the held ones too, so a board shows for as long as it did
    const bool team = !g_opt.replay.empty() && g_replay.team;
    unsigned step = 1, held = 0;
    auto board_shot = [&](int f) {   // (a picture of the board, the game held)
        if (g_opt.shot_every <= 0 || f % g_opt.shot_every != 0 || f >= g_opt.frames) return true;
        std::string sp = g_opt.shot;
        const size_t dot = sp.rfind('.');
        char tag[16];
        std::snprintf(tag, sizeof tag, "_f%05d", f);
        sp.insert(dot == std::string::npos ? sp.size() : dot, tag);
        return host.shot(sp, g_opt.width, g_opt.height);
    };
    for (int f = 1; f <= g_opt.frames; ++f) {
        if (team) {
            while (const Replay::Act *a = g_replay.act_due(step, held)) session::team_do(*a, [&](VsChoice c) { host.vs_apply(c); }, [&] { host.vs_ask(); });
            if (const unsigned n = g_replay.held_before(step); n > held) {
                if (++held == n) std::fprintf(stderr, "sm64ds: replay: step %u waited %u frames, picture %d on\n", step, n, f + 1);
                board_audio_frame();
                if (vs_choice_open()) vs_hint_buttons(0);
                if (!board_shot(f)) return 1;
                continue;
            }
            session::team_step();
        }
        if (f == watch_frame) sm64ds_debug_watch(game_memory(&g_game) + watch_addr);
        const char *lp_e = std::getenv("SM64DS_LOCAL_PRESS"), *ls_e = std::getenv("SM64DS_LOCAL_STICK");
        if ((lp_e || ls_e) && local_players() > 1) {   // (test runs: "player:keys@frame+frames;..." -- the one game's other players;
            uint16_t keys[4] = {};                       //  SM64DS_LOCAL_STICK "player:x,y,camera@frame+frames;...")
            int sx[4] = {}, sy[4] = {}, cx[4] = {};
            for (const char *q = lp_e; q && *q; q = std::strchr(q, ';') ? std::strchr(q, ';') + 1 : nullptr) {
                int pl = 0, at = 0, dur = 1; unsigned k = 0;
                if (std::sscanf(q, "%d:%x@%d+%d", &pl, &k, &at, &dur) >= 3 && pl > 0 && pl < 4 && f >= at && f < at + dur) keys[pl] |= (uint16_t)k;
            }
            for (const char *q = ls_e; q && *q; q = std::strchr(q, ';') ? std::strchr(q, ';') + 1 : nullptr) {
                int pl = 0, x = 0, y = 0, c = 0, at = 0, dur = 1;
                if (std::sscanf(q, "%d:%d,%d,%d@%d+%d", &pl, &x, &y, &c, &at, &dur) >= 5 && pl > 0 && pl < 4 && f >= at && f < at + dur) { sx[pl] = x; sy[pl] = y; cx[pl] = c; }
            }
            for (int pl = 1; pl < 4; ++pl) {
                if (netlink_local_players() > 1) netlink_local_pad(pl, keys[pl], (int16_t)sx[pl], (int16_t)sy[pl], (int16_t)cx[pl], 0);
                else if (g_coop_n > 1) game_call_coop_pad(&g_game, (uint32_t)pl, keys[pl], sx[pl], sy[pl], cx[pl], 0);
            }
        }
        if (const char *e = std::getenv("SM64DS_COOP_JOIN")) {   // (test runs: "frame,frame..." -- a controller's Start: co-op drop-in)
            for (const char *q = e; q && *q; q = std::strchr(q, ',') ? std::strchr(q, ',') + 1 : nullptr)
                if (std::atoi(q) == f && g_coop_adv && g_coop_n < 4) {
                    g_coop_n = g_coop_n < 2 ? 2 : g_coop_n + 1;
                    g_opt.split = g_coop_shared ? 0 : g_coop_n;
                    split_pans(g_coop_n);
                    std::fprintf(stderr, "sm64ds: co-op: player %d joined (test)\n", g_coop_n);
                }
        }
        if (const char *e = std::getenv("SM64DS_COOP_LEAVE")) {   // (test runs: "k@frame" -- player k+1's controller gone)
            int k = 0, at = 0;
            if (std::sscanf(e, "%d@%d", &k, &at) == 2 && f == at && k >= 1 && k < g_coop_n) {
                coop_leave(k);
            }
        }
        if (g_opt.split > 0) { host.howto_check(); if (const char *e = std::getenv("SM64DS_HOWTO_CLOSE"); e && f == std::atoi(e)) g_vs_howto = false; }   // (test runs)
        if (const char *e = std::getenv("SM64DS_VS_PAUSE")) {   // (test runs: "at[,quit-at]" -- the split screen's pause up, then Quit VS)
            int at = 0, quit = 0;
            std::sscanf(e, "%d,%d", &at, &quit);
            if (f == at) { g_vs_pause = true; g_vs_pause_sel = 0; g_vs_pause_by = 1; }
            if (quit && f == quit) { g_vs_pause_sel = 2; host.pause_pick(); }
        }
        if (vs_choice_page() == 1 && std::getenv("SM64DS_VS_COLOURS_DELAY")) {
            static int on_page = 0;
            if (++on_page == std::atoi(std::getenv("SM64DS_VS_COLOURS_DELAY"))) { host.colours_due(); }
        }
        // the adventure board's last lock-in: Picked a beat after it (vs_choice_tick; the window's Input::poll ticks it
        // each frame -- here too, whoever locked in: SM64DS_COOP_ASK, test pads)
        if (const VsChoice r = team ? VsChoice::None : vs_choice_tick(); r != VsChoice::None) host.vs_apply(r);
        if (vs_choice_adventure() && std::getenv("SM64DS_COOP_ASK")) {   // (test runs: "n[:c0,c1,..]@frame" -- the adventure's board answered)
            int n = 1, at = 0; char chars[32] = "";
            const char *e = std::getenv("SM64DS_COOP_ASK");
            if (std::sscanf(e, "%d:%31[0-9,/~]@%d", &n, chars, &at) < 3) { std::sscanf(e, "%d@%d", &n, &at); chars[0] = 0; }
            static int page_at = -1;   // (the character page shown a little before it is answered: a picture of it)
            if (f >= at && vs_choice_page() == 0 && n > 1) { for (int i = 0; i < n - 1; ++i) vs_choice_step(1, 0); host.vs_apply(vs_choice_confirm()); page_at = f; }
            else if (f >= at && n > 1 && page_at >= 0 && f >= page_at + 60) host.vs_apply(vs_choice_test_chars(chars));
            else if (f >= at) {
                if (n <= 1) host.vs_apply(vs_choice_cancel());
            }
        }
        if (!team && (vs_choice_page() == 0 || vs_choice_page() == 2 || vs_choice_adventure()) && !(vs_choice_adventure() && (g_coop_hall || g_coop_hall_coming()))) {   // the VS choice board up: the game waits, as in the window (test runs: SM64DS_VS_CHOICE_DELAY)
            board_audio_frame();   // (its music playing on, as in the window)
            static int up = 0;
            const char *d = std::getenv("SM64DS_VS_CHOICE_DELAY");
            if (d && ++up == std::atoi(d)) {
                host.vs_apply(vs_choice_confirm());
                if (vs_choice_page() == 2) host.vs_apply(vs_choice_test_mode(std::getenv("SM64DS_VS_MODE")));   // (the mode: SM64DS_VS_MODE, Star Search unset)
                host.vs_colours_test();
            }
            if (!board_shot(f)) return 1;
            continue;
        }
        bool touch = false;
        int tx = 0, ty = 0;
        for (const Tap &t : g_opt.taps)
            if (f >= t.frame && f < t.frame + t.frames) { touch = true; tx = t.x; ty = t.y; }
        uint32_t keys = 0;
        int sx = 0, sy = 0, cx = 0, cy = 0;
        for (const StickHold &h : g_opt.cams)
            if (f >= h.frame && f < h.frame + h.frames) { cx = h.x; cy = h.y; }
        for (const Press &pr : g_opt.presses)
            if (f >= pr.frame && f < pr.frame + pr.frames) keys |= pr.keys;
        for (const StickHold &h : g_opt.sticks)
            if (f >= h.frame && f < h.frame + h.frames) { sx = h.x; sy = h.y; }
        if (!touch) {   // the minigames' pointer (--pstick; --press 0x10000, R2)
            int prx = 0, pry = 0;
            for (const StickHold &h : g_opt.psticks)
                if (f >= h.frame && f < h.frame + h.frames) { prx = h.x; pry = h.y; }
            const bool r2 = keys & 0x10000;
            touch = host.pointer(prx, pry, r2, (keys & BTN_A) != 0, keys & 0xF0, &tx, &ty);
        }
        keys &= 0xFFFF;
        if (const char *e = std::getenv("SM64DS_CLICK")) {   // (test runs: "x,y@frame;..." -- a click on the picture, its pixels)
            for (const char *q = e; q && *q; q = std::strchr(q, ';') ? std::strchr(q, ';') + 1 : nullptr) {
                int x = 0, y = 0, at = 0;
                if (std::sscanf(q, "%d,%d@%d", &x, &y, &at) == 3 && f == at) keys |= session::vs_course_click((float)x, (float)y);
            }
        }
        if (!g_opt.replay.empty()) {
            const InputState &s = g_replay.at(team ? step : (unsigned)f);
            keys |= s.keys;
            if (s.touch) { touch = true; tx = s.tx; ty = s.ty; }
            if (s.sx || s.sy) { sx = s.sx; sy = s.sy; }
            if (s.cx) cx = s.cx;
            if (s.cy) cy = s.cy;
        }
        {   // scripted controllers (SM64DS_TEST_PADS): polled as the window polls real ones, through the same routing --
            // the scripted presses here stand for the keyboard (co-op: another player's menu leaves it out, as clock.cpp)
            uint32_t pk = 0;
            int psx = 0, psy = 0, pcx = 0, pcy = 0;
            if (host.pad_poll(pk, psx, psy, pcx, pcy)) {
                keys = (g_coop_menu_by > 0 ? 0u : keys) | pk;
                if (psx || psy) { sx = psx; sy = psy; }
                if (pcx) cx = pcx;
                if (pcy) cy = pcy;
            }
        }
        // SM64DS_STEP_TIME=F (debugging): from frame F on, each frame's game step and
        // (with SM64DS_UPLOAD_EVERY) 3D upload CPU time
        static const int step_from = std::getenv("SM64DS_STEP_TIME") ? std::atoi(std::getenv("SM64DS_STEP_TIME")) : -1;
        const double st0 = plat::now();
        for (int sub = 1; sub < native_refreshes(); ++sub) {   // native 120: the refresh between
            if (!game_substep()) break;
            // (SM64DS_SHOT_SUB, with --shot-every: the in-between refresh shot too, tagged _fNNNNN_s)
            static const bool shot_sub = std::getenv("SM64DS_SHOT_SUB") != nullptr;
            static const int sub_from = std::getenv("SM64DS_SHOT_FROM") ? std::atoi(std::getenv("SM64DS_SHOT_FROM")) : 0;
            if (shot_sub && g_opt.shot_every > 0 && f % g_opt.shot_every == 0 && f < g_opt.frames && f >= sub_from) {
                std::string p = g_opt.shot;
                const size_t dot = p.rfind('.');
                char tag[20];
                std::snprintf(tag, sizeof tag, "_f%05d_s", f);
                p.insert(dot == std::string::npos ? p.size() : dot, tag);
                if (!host.shot(p, g_opt.width, g_opt.height)) return 1;
            }
        }
        // (co-op's moving split line: the window works it out every frame from the last picture, and the game
        //  puts each part's HUD on its side from it -- a batch run pictures only its shots, so the line is
        //  worked out just before one, or the HUD went by a stale side and the line hid it)
        if (g_coop_n > 1 && g_opt.split >= 2 && (f == g_opt.frames - 1 || (g_opt.shot_every > 0 && f % g_opt.shot_every == 0))) {
            host.upload();
            host.line_step(g_opt.width, g_opt.height);
        }
        if (!game_step(keys, tx, ty, touch, sx, sy, cx, cy)) {
            std::fprintf(stderr, "sm64ds: stopped at frame %d\n", f);
            break;
        }
        ++step;
        held = 0;
        if (team) {
            session::team_passes_due(step);
            // (the split line below goes by the picture before: made while its step's passes are due)
            if (g_coop_n > 1 && g_opt.split >= 2 && (f + 1 == g_opt.frames - 1 || (g_opt.shot_every > 0 && (f + 1) % g_opt.shot_every == 0))) host.upload();
        }
        if (g_opt.split > 0) host.howto_check();   // (as the window: before the frame is drawn)
        if (!team) host.vs_ask();
        const double st1 = plat::now();
        // debugging: 60 fps (=N: from frame N on)
        static const int every = std::getenv("SM64DS_UPLOAD_EVERY") ? std::max(0, std::atoi(std::getenv("SM64DS_UPLOAD_EVERY"))) : -1;
        if (every >= 0 && f >= every && f < g_opt.frames) host.upload();
        if (step_from >= 0 && f >= step_from)
            std::fprintf(stderr, "step %d: game %.2f ms, upload %.2f ms\n", f, (st1 - st0) * 1e3, (plat::now() - st1) * 1e3);
        if (static const char *sa = std::getenv("SM64DS_SIZE_AT"); sa) {   // (test runs: "frame:WxH[;frame:WxH]" -- the window resized there)
            for (const char *q = sa; q && *q;) {
                int at = 0, w = 0, h = 0;
                if (std::sscanf(q, "%d:%dx%d", &at, &w, &h) == 3 && at == f && w >= 64 && h >= 64) { g_window_w = g_opt.width = w; g_window_h = g_opt.height = h; }
                q = std::strchr(q, ';');
                if (q) ++q;
            }
        }
        static const int shot_from = std::getenv("SM64DS_SHOT_FROM") ? std::atoi(std::getenv("SM64DS_SHOT_FROM")) : 0;   // debugging
        // SM64DS_SHOT_AT="from-to/every[;from-to/every]" (debugging): more pictures over those frames. (The game's camera
        // reads the last picture drawn -- the void past a room's edge -- so a replay goes its own way with the pictures
        // before it changed: the ones --shot-every took kept as they were, and these added)
        bool at = false;
        for (const char *q = std::getenv("SM64DS_SHOT_AT"); q && *q && !at;) {
            int a = 0, b = 0, n = 0;
            if (std::sscanf(q, "%d-%d/%d", &a, &b, &n) == 3 && n > 0) at = f >= a && f <= b && (f - a) % n == 0;
            q = std::strchr(q, ';');
            if (q) ++q;
        }
        if (f < g_opt.frames && (at || (g_opt.shot_every > 0 && f % g_opt.shot_every == 0 && f >= shot_from))) {
            std::string p = g_opt.shot;
            const size_t dot = p.rfind('.');
            char tag[16];
            std::snprintf(tag, sizeof tag, "_f%05d", f);
            p.insert(dot == std::string::npos ? p.size() : dot, tag);
            if (!host.shot(p, g_opt.width, g_opt.height)) return 1;
        }
        if (team) session::team_passes_done();
    }
    host.render_wait();   // (the last shot's hand-off, on the render thread: SM64DS_RENDER_THREAD_TEST)
    audio_drain();
    if (!g_opt.wav.empty()) write_wav(g_opt.wav);
    if (const char *rt = std::getenv("SM64DS_AUDIO_RENDER"); rt && !g_render.empty()) { g_wav.swap(g_render); write_wav(rt, 48000); }
    if (const char *pk = std::getenv("SM64DS_PEEK")) {   // debugging: ADDR:WORDS[,ADDR:WORDS] of guest memory
        for (const char *q = pk; q && *q;) {
            unsigned a = 0, n = 0;
            if (std::sscanf(q, "%x:%u", &a, &n) != 2) break;
            std::fprintf(stderr, "peek %08x:", a);
            for (unsigned i = 0; i < n; ++i)
                std::fprintf(stderr, " %08x", *reinterpret_cast<const uint32_t *>(game_memory(&g_game) + a + i * 4));
            std::fprintf(stderr, "\n");
            q = std::strchr(q, ',');
            if (q) ++q;
        }
    }
    if (!host.shot(g_opt.shot, g_opt.width, g_opt.height)) return 1;
    host.render_wait();   // (written before the run ends)
    std::printf("sm64ds: %d frames, %s layout%s -> %s\n", g_opt.frames, layout_name(g_opt.layout),
                g_opt.swap ? " (swapped)" : "", g_opt.shot.c_str());
    return g_trapped ? 1 : 0;
}

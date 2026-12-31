// The controller and its pointer (input.h).
#include "core/session/input.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "core/ds.h"
#include "core/app/options.h"
#include "core/app/session.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/input/mapper.h"
#include "core/input/replay.h"
#include "core/session/vs_flow.h"
#include "core/settings/settings.h"
#include "core/input/remap.h"
#include "core/ui/menu.h"
#include "platform/platform.h"
#include "core/session/netlink.h"
#include "core/session/team.h"
#include "game_guest.h"
#include "core/game/game_calls.h"

namespace session {

void Input::mg_pointer(InputHost &host, double dt, float rx, float ry, float lx, float ly) {
    const HiresPresent &hp = host.frame();
    const uint32_t mg = hp.mg;
    if (mg & 0x100) {
        const int cx = (mg >> 16) & 0xFF, cy = (int)(mg >> 24);
        if (cx != mg_cur_x || cy != mg_cur_y) { mg_cur_x = cx; mg_cur_y = cy; px = (float)cx; py = (float)cy; }
        pointer_active = 0;   // (following the halo is not the player's pointer: when the halo goes -- a card turning, a
                              //  deal, between rounds -- no round pointer pops up where it was; the stick or mouse shows it)
    } else {
        mg_cur_x = mg_cur_y = -1;
        if ((mg & 7) >= 2 && std::hypot(lx, ly) > std::hypot(rx, ry)) { rx = lx; ry = ly; }   // (in play: either stick)
    }
    if ((mg & 7) >= 2 && ((mg >> 9 & 3) | (mg >> 10 & 4)) == 7) return;   // (the Bounce games: the stick aims the bounce, no pointer)
    if ((mg & 7) >= 2 && (mg & 0x100) && touchless() && (((mg >> 3) & 31) + 0x168 == 0x173 || ((mg >> 3) & 31) + 0x168 == 0x183)) return;   // (Mario's Slides' rung, Hide and Boo Seek's torch: the sticks move them)
    if (band_state == 1 || band_state == 2 || snow_left > 0) return;   // (the rubber band, or a snowball tap's stroke, has it)
    if (touchless()) return;   // (Touchless: the sticks pick, snapping as the D-pad -- game_rt.cpp mg_pad -- not a free pointer)
    const float dead = 0.18f, r = std::hypot(rx, ry);
    if (r <= dead) return;
    static const float speeds[3] = {0.55f, 1.0f, 1.7f};
    const float m = std::min(1.0f, (r - dead) / (1.0f - dead)), pace = 900.0f * m * m * speeds[std::clamp(g_set.pointer_speed, 0, 2)];
    px = std::clamp(px + rx / r * pace * (float)dt, 0.0f, DS_W - 1.0f);
    py = std::clamp(py - ry / r * pace * (float)dt, 0.0f, DS_H - 1.0f);
    pointer_active = plat::now();
}
// The minigames that read how the stylus moves, not just where it is ("a rubber band ... using the analogue
// stick to get speed and angle"). A (R2 too) held is the
// finger down (R2 is off in them); returns the touch to send:
//  1 the slingshots (Bob-omb Squad, the basket throw): A grabs -- anywhere: the Bob-omb or ball follows the stylus by
//    the offset it was grabbed at -- the stick pulls it back as far as it leans (90 dots at full, past the 82 of full
//    power), and letting go of A lets go of it.
//  2 curling (both): the same grab and pull, then on letting go of A the stylus swings forward through the grab, as
//    fast as the pull was long (the game reads a throw's power and angle from the stylus's last moves).
//  3 the snowball's rub: each tap of A a stroke (below).
//  4 Pinball's spring: the stick pulled down draws it down (56 dots at full, all it goes), letting go of A shoots.
// The pull is the furthest of the last eighth of a second: a stick let go a moment before A still shoots at full.
bool Input::mg_band(InputHost &host, double dt, bool r2, bool a, uint32_t dpad, float sx, float sy) {
    const HiresPresent &hp = host.frame();
    band_t += dt;
    const int mode = host.have_frame() && (hp.mg & 7) >= 2 && !(hp.mg & 0x900) ? (int)((hp.mg >> 9) & 3) | (int)((hp.mg >> 10) & 4) : 0;   // (not paused)
    const bool a_tap = a && !snow_a_was;
    snow_a_was = a;
    if (mode) r2 = a;   // (in these four games A alone is the finger: R2 is off)
    if (mode == 7) { band_state = 0; return false; }   // (the Bounce games: A bounces the Mario in the halo -- game_rt.cpp mg_pad)
    if (mode == 3) {   // the snowball by taps ("A button presses controlling the speed and then the analogue or
        // Dpad to help determine the direction"): each tap of A is a rub of 96 dots, drawn at up to 24 a DS frame, the
        // way the stick leans (or the D-pad points; up when neither) -- up rolls it on, sideways steers, down brakes.
        // Taps quicker than a stroke draws add to it (two strokes' worth at most), so the faster the taps, the faster
        if (a_tap) {
            float dx = 0, dy = 0;
            if (std::hypot(sx, sy) > 0.3f) { dx = sx; dy = -sy; }
            else {
                dx = (dpad & BTN_RIGHT) ? 1.0f : (dpad & BTN_LEFT) ? -1.0f : 0.0f;
                dy = (dpad & BTN_DOWN) ? 1.0f : (dpad & BTN_UP) ? -1.0f : 0.0f;
                if (dx == 0 && dy == 0) dy = -1;
            }
            const float l = std::hypot(dx, dy);
            snow_dx = dx / l; snow_dy = dy / l;
            if (snow_left <= 0) {   // a new stroke: set down behind the middle, room to draw it
                px = DS_W / 2.0f - snow_dx * 48; py = DS_H / 2.0f - snow_dy * 48;
                band_state = 5;   // (down next frame: a fresh touch, not a jump from where the last lifted)
                snow_left = 96;
                return false;
            }
            snow_left = std::min(snow_left + 96, 192.0f);
        }
        if (snow_left <= 0) { if (band_state != 4) band_state = 0; return false; }
        if (band_state == 5) { band_state = 6; pointer_active = plat::now(); return true; }   // (set down, still)
        if (band_state == 4) {   // lifted at the edge: set down again in the middle after a frame and a half
            if (band_t - band_at < 1.5 / DS_HZ) return false;
            px = DS_W / 2.0f - snow_dx * 48; py = DS_H / 2.0f - snow_dy * 48; band_state = 6;
            return true;
        }
        const float step = std::min(snow_left, 24.0f * (float)(dt * DS_HZ));
        const float nx = px + snow_dx * step, ny = py + snow_dy * step;
        if (nx < 10 || nx > DS_W - 11 || ny < 10 || ny > DS_H - 11) { band_state = 4; band_at = band_t; return false; }
        px = nx; py = ny; snow_left -= step;
        pointer_active = plat::now();
        return true;
    }
    if (mode == 2 && band_state == 2) {   // the swing: back along the pull, through the grab and on, then lifted
        // (the game reads the throw from the stylus's last four frames in Touchless mode -- game_rt.cpp sm64ds_curl_get
        // -- in its own measure: the side move halved. The swing's speed is set so that measure is the pull's power:
        // the pull past the dead zone, 1.8 dots a frame (short of the house) to 9.2 (enough to knock shells out) --
        // half a pull reaches the house's middle (about 4). It goes on until the shell has crossed the throw line: the
        // pull's length back and some 50 dots past -- a slow swing takes longer, as a gentle push does)
        const float f = (float)((band_t - band_at) * DS_HZ);
        const float pull = std::clamp((band_peak - 0.1f) / 0.9f, 0.0f, 1.0f), power = 1.8f + 4.4f * pull + 3.0f * pull * pull * pull * pull;
        const float len = std::max(1e-3f, std::hypot(band_vx, band_vy)), cx = -band_vx / len, cy = band_vy / len;
        const float speed = power / std::max(0.3f, std::sqrt(cx * cx * 0.25f + cy * cy));   // dots a DS frame
        if (f >= std::min(90.0f, (90.0f * band_peak + 50.0f) / speed)) { band_state = 3; return false; }
        px = std::clamp(band_x0 + cx * speed * f, 0.0f, DS_W - 1.0f);
        py = std::clamp(band_y0 + cy * speed * f, 0.0f, DS_H - 1.0f);
        pointer_active = plat::now();
        return true;
    }
    if (mode == 2 && band_state == 1 && !r2 && band_peak > 0.1f) {   // A let go: the throw
        band_state = 2; band_at = band_t; band_x0 = px; band_y0 = py;
        return true;
    }
    if (!mode || !r2) { band_state = 0; return r2; }
    const float ax = DS_W / 2.0f, ay = DS_H / 2.0f, R = 90.0f;
    if (band_state == 3) return false;   // (thrown: nothing till A is let go)
    const float m = mode == 4 ? std::clamp(-sy, 0.0f, 1.0f) : std::min(1.0f, std::hypot(sx, sy));
    if (band_state == 0) {   // A down: the grab, in the middle (room to pull every way) -- the spring's near the top
        px = ax; py = mode == 4 ? 60.0f : ay; band_peak = 0; band_vx = band_vy = 0; band_state = 1; band_at = band_t;
        band_x0 = px; band_y0 = py;
        pointer_active = plat::now();
        return true;
    }
    if (m >= band_peak || band_t - band_at > 0.125) {   // further, or eased off for an eighth of a second: the pull now
        band_peak = m; band_at = band_t;
        if (mode == 4) { band_vx = 0; band_vy = -m; } else { band_vx = sx; band_vy = sy; }
    }
    const float r = mode == 4 ? 64.0f : R;
    px = std::clamp(band_x0 + band_vx * r, 0.0f, DS_W - 1.0f);
    py = std::clamp(band_y0 - band_vy * r, 0.0f, DS_H - 1.0f);
    pointer_active = plat::now();
    return true;
}
// A test run's pointer (--pstick, --press 0x10000): as the controller's, a DS frame at a time
bool Input::batch_pointer(InputHost &host, int rx, int ry, bool touch, bool a, uint32_t dpad, int *x, int *y) {
    const HiresPresent &hp = host.frame();
    if (host.have_frame() && (hp.mg & 7)) {
        mg_pointer(host, 1.0 / DS_HZ, rx / 1000.0f, ry / 1000.0f, 0, 0);
        touch = mg_band(host, 1.0 / DS_HZ, touch, a, dpad, rx / 1000.0f, ry / 1000.0f);
    }
    pad_touch = touch;
    if (touch || (host.have_frame() && (hp.mg & 7))) { *x = (int)px; *y = (int)py; }
    return touch;
}

// Home and Star on every connected controller, whoever plays with it. Home (and View + Menu together, on a pad without
// one) opens the in-game menu -- its player's, menu_owner -- and closes it; Star, Share or Capture freezes the game and
// frees it, for screenshots. A Nintendo pad's come from its own reports (plat::hid_buttons): macOS hands its Home and
// Share on late, so the two paths together made two presses of one. The other makes' come from the platform -- the
// Nintendo reports had stood for every pad, and an Xbox pad's Home did nothing with a Pro Controller connected too
void Input::system_buttons(InputHost &host) {
    plat::hid_start();
    struct Was { plat::Pad pad; bool home, star; };
    static std::vector<Was> was;   // (pad 0: the Nintendo pads not told apart yet)
    static const bool trace = std::getenv("SM64DS_PAD_TRACE") != nullptr;   // debugging: the buttons down, a pad at a time
    std::vector<plat::Pad> all = plat::pads();
    was.erase(std::remove_if(was.begin(), was.end(), [&](const Was &w) { return w.pad && std::find(all.begin(), all.end(), w.pad) == all.end(); }), was.end());
    if (menu_by && std::find(all.begin(), all.end(), menu_by) == all.end()) menu_by = 0;   // (unplugged: anyone's)
    all.push_back(0);
    for (plat::Pad p : all) {
        const plat::HidButtons hid = plat::hid_buttons(p);
        bool home = hid.home, star = hid.capture;
        if (p) {
            plat::PadState s;
            if (!plat::pad_state(p, s)) continue;
            plat::pad_claim_home(p);   // (macOS would take Home for its own overlay)
            if (!hid.live) { home = s.pressed[plat::pb_home] || s.named_home; star = s.named_star; }
            home |= s.pressed[plat::pb_menu] && s.pressed[plat::pb_options];
        }
        auto w = std::find_if(was.begin(), was.end(), [&](const Was &x) { return x.pad == p; });
        if (w == was.end()) {
            was.push_back({p, false, false});
            w = was.end() - 1;
            if (p) {   // (its buttons, once a pad: for a Home or a Star that does nothing)
                std::string names;
                for (const std::string &n : plat::pad_button_names(p, false)) names += (names.empty() ? "" : ", ") + n;
                std::fprintf(stderr, "sm64ds: %s buttons: %s\n", plat::pad_vendor(p, "controller").c_str(), names.c_str());
            }
        }
        if (trace && (home != w->home || star != w->star))
            std::fprintf(stderr, "pad %s: home %d star %d\n", p ? plat::pad_vendor(p, "controller").c_str() : "(not told apart)", (int)home, (int)star);
        if (home && !w->home) { menu_toggle(); menu_by = menu_open() ? p : 0; }
        if (star && !w->star) host.toggle_freeze();
        w->home = home; w->star = star;
    }
    if (!menu_open()) menu_by = 0;
}
// The in-game menu's controller with several players: its opener's; opened from the keyboard, or by a pad that can't be
// told apart, whichever was used last (one player: active_pad, the same rule)
plat::Pad Input::menu_owner(plat::Pad lead) {
    if (menu_by) return menu_by;
    if (local_players() <= 1 && g_coop_n <= 1 && g_opt.split <= 0) return lead;
    const plat::Pad p = active_pad();
    return p ? p : lead;
}

// The first connected controller: buttons, D-pad / left stick, and the pointer
// (the gyro moves it, R2 touches, L2 re-centres).
void Input::poll(InputHost &host, double dt) {
    const HiresPresent &hp = host.frame();
    team_note_pads();
    if (g_opt.split == 0 && g_coop_n < 2 && vs_choice_page() != 1 && netlink_local_players() <= 1)   // (one player: their controller
        g_lead_pad = active_pad();                                                                    //  leads the next board)
    // (the VS screens' hints: the board, the colour page, the course select, the split pause -- player 1's controller's buttons)
    if (vs_choice_open() || g_vs_course_state != 0xFFFFFFFFu || g_vs_pause || g_vs_rematch_up || (host.have_frame() && hp.hints))   // (the hints' buttons: player 1's controller's)
        vs_hint_buttons(g_opt.split > 0 || vs_choice_page() == 1 ? split_pad(0) : active_pad());
    if (const VsChoice r = vs_choice_tick(); r != VsChoice::None) { g_rec.act("picked"); host.vs_apply(r); }   // (the last lock-in shown, then the team goes)
    if (vs_choice_page() == 1) {   // the VS board's colour page: every controller picks at once
        static MenuKeys keys;
        static uint64_t page_seen = 0;   // (the page's first frame: buttons already held -- the A that chose Practice or
        if (page_seen + 2 < g_step_frame) keys.reset();   //  Two..Four -- are not new presses: Practice's Yoshi locked
        page_seen = g_step_frame;                          //  in at once, the page gone before it was seen)
        std::vector<plat::Pad> who;
        for (int i = 0; i < vs_choice_players(); ++i) who.push_back(split_pad(i));
        for (const MenuPress &m : keys.step(who, plat::now(), 0.2)) {
            const int i = (int)(std::find(who.begin(), who.end(), m.pad) - who.begin());
            const int dy = m.dir == 1 ? -1 : m.dir == 2 ? 1 : 0, dx = m.dir == 3 ? -1 : m.dir == 4 ? 1 : 0;   // (up / down: a Yoshi's colour)
            if (dy) { g_rec.act("colour", {i, dy}); vs_choice_pad_dy(i, dy); }
            const bool yes = m.ok || m.start;
            if (!dx && !yes && !m.back) continue;
            g_rec.act("pick", {i, dx, yes ? 1 : 0, m.back ? 2 : 0});
            const VsChoice r = vs_choice_pad(i, dx, yes, m.back);
            if (r != VsChoice::None) { host.vs_apply(r); break; }
        }
        menu_keys.reset();
        pad_keys = 0; pad_touch = false; stick_x = stick_y = cam_x = 0;
        return;
    }
    host.coop_join_pads();
    system_buttons(host);
    const plat::Pad lead = g_coop_n > 1 ? weak_pad(g_coop_pad[g_coop_menu_by & 3]) : g_opt.split > 0 ? split_pad(g_pad_of_game[0]) : active_pad();
    const plat::Pad c = menu_open() ? menu_owner(lead) : lead;
    if (g_opt.split > 0 && g_coop_n <= 1) host.vs_pause_pads();
    if (const int n = netlink_local_players(); n > 1)   // one game for everyone: the others' controllers, to their virtual consoles
        for (int k = 1; k < n && k < 4; ++k) {
            const plat::Pad pc = split_pad(g_pad_of_game[k]);
            const PadIn in = pc ? pad_read(pc) : PadIn{};
            team_pad(k, (uint16_t)(in.keys & ~(uint32_t)BTN_START), in.sx, in.sy, in.cx, in.cy);
        }
    else if (g_coop_n > 1) {   // co-op: the others' controllers, to their players (game_coop_pad); their Start pauses, as player 1's
        g_coop_start = false;
        for (int k = 1; k < g_coop_n && k < 4; ++k) {
            const plat::Pad pc = weak_pad(g_coop_pad[k]);
            PadIn in = pc ? pad_read(pc) : PadIn{};
            if (menu_open()) {   // (the in-game menu up: nothing for the game, nor from a button still held as it closes)
                if (in.keys & BTN_START) g_coop_start_wait |= (uint8_t)(1 << k);
                g_coop_sel_at[k] = in.keys & BTN_SELECT ? -1 : 0;
                team_pad(k, 0, 0, 0, 0, 0);
                continue;
            }
            if (!(in.keys & BTN_START)) g_coop_start_wait &= (uint8_t)~(1 << k);
            else if (g_coop_start_wait >> k & 1) in.keys &= ~(uint32_t)BTN_START;   // (the Start they joined with: the pause came up on it)
            if (k == g_coop_menu_by) { team_pad(k, 0, 0, 0, 0, 0); continue; }   // (running a menu: its controller is player 1's slot's)
            if (in.keys & BTN_START) g_coop_start_at[k] = plat::now();
            if (g_coop_menu_by == 0) g_coop_start |= (in.keys & BTN_START) != 0;   // (someone else's menu: theirs to close)
            // Select: a short press their next character (game_coop_switch), held 2 s they leave the game
            const double now = plat::now();
            if (in.keys & BTN_SELECT) {
                if (g_coop_sel_at[k] == 0) g_coop_sel_at[k] = now;
                else if (g_coop_sel_at[k] > 0 && now - g_coop_sel_at[k] >= 2.0) { g_coop_sel_at[k] = -1; coop_leave(k); break; }
            } else {
                if (g_coop_sel_at[k] > 0 && now - g_coop_sel_at[k] < 0.6) { g_rec.act("switch", {k}); game_call_coop_switch(&g_game, (uint32_t)k); }
                g_coop_sel_at[k] = 0;
            }
            team_pad(k, in.keys & ~(uint32_t)(BTN_START | BTN_SELECT), in.sx, in.sy, in.cx, in.cy);
        }
    }
    plat::PadState ps;
    const bool g = plat::pad_state(c, ps);
    g_pad_connected = g;
    g_caps.gyro = g && plat::pad_has_gyro(c);   // (the menu's note on the Gyro pointer)
    if (!g) {
        if (menu_open()) menu_pad(0);   // (no controller in hand)
        if (!pad_name.empty()) std::fprintf(stderr, "sm64ds: controller disconnected\n");
        pad_keys = 0; pad_touch = false; pad_name.clear(); stick_x = stick_y = cam_x = 0; g_look_held = false;
        return;
    }
    if (std::string v = plat::pad_vendor(c, "controller"); pad_name.empty() || pad_name != v) {
        pad_name = v;
        std::fprintf(stderr, "sm64ds: controller %s (gyro %s)\n", pad_name.c_str(),
                     plat::pad_has_gyro(c) ? "yes" : "no -- the pointer needs a gyro or the mouse");
    }
    if (vs_choice_open()) {                                   // the VS choice board has the controllers: anyone's
        vs_choice_set_pads(pads_connected());
        for (const MenuPress &m : menu_keys.step(plat::pads(), plat::now(), 0.15)) {
            if (m.dir) vs_board_step(m.dir == 3 ? -1 : m.dir == 4 ? 1 : 0, m.dir == 1 ? -1 : m.dir == 2 ? 1 : 0);
            if (m.ok || m.start) { host.vs_apply(vs_board_confirm()); break; }   // (what it leads to: from the next step on)
            if (m.back) { host.vs_apply(vs_board_cancel()); break; }
        }
        pad_keys = 0; pad_touch = false; stick_x = stick_y = cam_x = 0;
        return;
    }
    if (menu_open()) {                                        // the menu has the controller: its opener's, or anyone's
        if (menu_pad(c)) {                                    // Change buttons waits for a press: no menu action
            menu_keys.reset();                                // (nor from a button still held as it is set)
            pad_keys = 0; pad_touch = false; stick_x = stick_y = cam_x = 0; g_look_held = false;
            return;
        }
        for (const MenuPress &m : menu_keys.step(menu_by ? std::vector<plat::Pad>{menu_by} : plat::pads(), plat::now(), 0.12)) {
            if (m.dir) menu_action(m.dir == 1 ? MenuAction::Up : m.dir == 2 ? MenuAction::Down : m.dir == 3 ? MenuAction::Left : MenuAction::Right);
            // the DS-side A (right face button) advances, B (bottom) closes
            if (m.ok) menu_action(MenuAction::Next);
            if (m.back) menu_action(MenuAction::Close);
            if (m.tab_prev) menu_action(MenuAction::TabPrev);
            if (m.tab_next) menu_action(MenuAction::TabNext);
        }
        pad_keys = 0;
        pad_touch = false;
        stick_x = stick_y = cam_x = 0;
        g_look_held = false;
        return;
    }
    menu_keys.reset();                                        // (buttons held as one opens: no presses in it)
    {
        const PadIn in = pad_read(c);
        if (g_coop_n > 1 && g_coop_menu_by == 0 && (in.keys & BTN_START)) g_coop_start_at[0] = plat::now();
        pad_keys = g_opt.split > 0 && g_coop_n <= 1 && host.have_frame() && hp.play ? in.keys & ~(uint32_t)BTN_START : in.keys;   // (split VS: Start pauses all)
        if (g_coop_n > 1 && g_coop_start) pad_keys |= BTN_START;   // (co-op: anyone's Start is the game's pause)
        stick_x = in.sx; stick_y = in.sy;
        cam_x = in.cx; cam_y = in.cy;
    }

    const double now = plat::now();
    float dx = 0, dy = 0;
    // the pointer moves with the gyro only
    static const float speeds[3] = {0.55f, 1.0f, 1.7f};
    const float sp = speeds[std::clamp(g_set.pointer_speed, 0, 2)];
    // gyro: yaw moves across, pitch up and down; ~40 degrees spans the screen
    if (double wx, wy; g_set.gyro && plat::pad_rotation(c, wx, wy)) {   // (radians / second)
        const float kGyro = 360.0f * sp;           // dots per radian
        if (std::fabs(wy) > 0.03) dx -= (float)wy * kGyro * (float)dt;
        if (std::fabs(wx) > 0.03) dy -= (float)wx * kGyro * (float)dt;
    }
    // Touchless mode's menu screens (Mario's face, the file boards) have no camera: the
    // right stick moves the pointer there too, and R2 grabs -- the N64's hand on the face
    const bool mg = host.have_frame() && (hp.mg & 7);   // a minigame or their select: the sticks move it (mgPointer)
    if (mg) mg_pointer(host, dt, ps.rx, ps.ry, ps.lx, ps.ly);
    if (!mg && touchless() && host.have_frame() && hp.menu_screen == 1) {
        const float rx = ps.rx, ry = ps.ry, dead = 0.18f;
        auto axis = [dead](float v) { const float a = std::fabs(v); return a > dead ? std::copysign((a - dead) / (1.0f - dead), v) : 0.0f; };
        dx += axis(rx) * 220.0f * sp * (float)dt;
        dy -= axis(ry) * 220.0f * sp * (float)dt;
    }
    if (dx != 0 || dy != 0) {
        px = std::clamp(px + dx, 0.0f, DS_W - 1.0f);
        py = std::clamp(py + dy, 0.0f, DS_H - 1.0f);
        pointer_active = now;
    }
    const bool l2 = ps.lt > 0.4f;
    // L2: on the touchless menu screens (the pointer's) it centres the pointer -- in play, nothing (kept free
    // for a later target lock). L, held two seconds in play: the first-person look (game_step), till it is let go; a
    // press recentres the camera as before (the game's L)
    const bool pointer_screen = (touchless() && host.have_frame() && hp.menu_screen == 1) || mg;
    if (l2 && !pad_l2_was && pointer_screen) { px = DS_W / 2.0f; py = DS_H / 2.0f; pointer_active = now; }
    const bool l1 = ps.pressed[plat::pb_l];
    if (!l1) pad_l1_at = 0;
    else if (pad_l1_at == 0) pad_l1_at = now;
    g_look_held = l1 && !pointer_screen && host.have_frame() && hp.play && now - pad_l1_at >= 2.0;
    pad_l2_was = l2;
    pad_touch = ps.rt > 0.4f;
    if (mg) {   // (the rubber band's stick: the one leant further)
        const float rx = ps.rx, ry = ps.ry, lx = ps.lx, ly = ps.ly;
        const bool left = std::hypot(lx, ly) > std::hypot(rx, ry);
        const int mode = host.have_frame() && (hp.mg & 7) >= 2 ? (int)((hp.mg >> 9) & 3) | (int)((hp.mg >> 10) & 4) : 0;
        const int mscene = (int)((hp.mg >> 3) & 31) + 0x168;
        const bool game_stick = mode == 7 || (host.have_frame() && (hp.mg & 7) >= 2 && touchless() && (mscene == 0x173 || mscene == 0x183));
        if (!game_stick && touchless() && !left && std::hypot(rx, ry) > 0.15f) {   // (the picking games: either stick snaps the halo -- mg_pad)
            const float r = std::hypot(rx, ry), t = std::min(1.0f, (r - 0.15f) / 0.85f) * 4096.0f / r;
            stick_x = (int)std::lround(rx * t); stick_y = (int)std::lround(ry * t);
        }
        if (game_stick && !left && std::hypot(rx, ry) > 0.15f) {   // (the Bounce games aim, Mario's Slides' rung and Hide and Boo Seek's torch move, with the game's stick: either one)
            const float r = std::hypot(rx, ry), t = std::min(1.0f, (r - 0.15f) / 0.85f) * 4096.0f / r;
            stick_x = (int)std::lround(rx * t); stick_y = (int)std::lround(ry * t);
        }
        pad_touch = mg_band(host, dt, pad_touch, (pad_keys & BTN_A) != 0, pad_keys & 0xF0, left ? lx : rx, left ? ly : ry);
    }
    if (pad_touch) pointer_active = now;
}

// The mouse, one screen: the picture is no touch screen in play, and the logo's TOUCH TO START is the DS's top
// screen, so a click there did nothing. A click starts the title; a drag in play turns the camera, as the right stick
// does (keyboard and mouse had no way to: the DS's camera arrows are touch buttons, not shown on one screen)
bool Input::mouse_press(InputHost &host) {
    look_x = look_y = look_px = look_py = 0;
    if (!host.have_frame() || menu_open() || vs_choice_open()) return false;
    if (host.frame().title_start) { click_keys |= BTN_A; return false; }
    return host.frame().cam_stick != 0;
}

void Input::take_look(InputHost &host, int *cx, int *cy) {
    if (!host.have_frame() || !host.frame().cam_stick || menu_open() || *cx || *cy) {   // (not in play, or the stick has it)
        look_x = look_y = look_px = look_py = 0;
        return;
    }
    // Mouse speed: degrees a point of the mouse. The stick's turn is its tilt squared (camera.cpp cam_rate_ds,
    // sm64ds_cam_pitch): at full tilt Camera speed's rate round, and 0.024 radians a DS step up at Normal -- so the points that
    // make full tilt are worked out from it, and the mouse turns the same whatever Camera speed says. The tilt may go past full,
    // to twice (four times the turn: a hand is quicker than a stick), what is over waiting for the next steps (a tenth of a
    // second's worth: a flick must not go on turning after the hand stops). The game reads the stick every other step, and
    // natively each for half: each step's drag is given for two
    static const float kMouseTurn[5] = {0.10f, 0.16f, 0.25f, 0.38f, 0.55f};
    const float turn = kMouseTurn[std::clamp(g_set.mouse_speed, 0, 4)], rate = (float)kCamRates[std::clamp(g_set.cam_speed, 0, 2)];
    auto take = [](float &left, float &before, float full) {
        const float half = full * 2, d = std::clamp(left, -half, half), sum = d + before;
        left = std::clamp(left - d, -6 * half, 6 * half);
        before = d;
        return (int)std::lround(std::copysign(4096.0f * std::sqrt(std::fabs(sum) / full), sum));
    };
    *cx = take(look_x, look_px, rate * 360.0f / 65536.0f / turn);
    *cy = -take(look_y, look_py, 0.024f * 57.29578f * rate / kCamRates[1] / turn);
}

}  // namespace session

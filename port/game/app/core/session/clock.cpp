// The game's clock (clock.h).
#include "core/ui/i18n.h"
#include "core/session/clock.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include "core/ds.h"
#include "core/app/session.h"
#include "core/audio/audio.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/input/replay.h"
#include "core/ui/menu.h"
#include "platform/platform.h"
#include "core/session/netlink.h"
#include "core/session/team.h"

namespace session {

void Clock::tick(ClockHost &host, Input &in) {
    const double now = plat::now();
    if (last == 0) last = now;
    const double dt = now - last;
    acc = std::min(acc + dt, 4.0 / DS_HZ);
    last = now;
    // the VS link kept alive while the game holds still (frozen, a menu up): the others would take its silence
    // for a lost player after 3 seconds -- "Wireless Communications Failed!" (split screen, the star)
    netlink_tick();
    in.poll(host, dt);
    if (const char *e = std::getenv("SM64DS_LIVE_PRESS")) {   // (testing a live window: "keys@step+steps;..." by the game's steps)
        for (const char *q = e; q && *q; q = std::strchr(q, ';') ? std::strchr(q, ';') + 1 : nullptr) {
            unsigned k = 0, at = 0, dur = 1;
            if (std::sscanf(q, "%x@%u+%u", &k, &at, &dur) >= 2 && g_step_frame >= at && g_step_frame < at + dur) in.pad_keys |= k;
        }
    }
    // a joined VS game: nothing to run until its host starts the match (Download Play's wait)
    if (netlink_role() == NET_CHILD && !vs_booted) {
        acc = 0;
        const NetChildState st = netlink_child_wait(0);
        if (st == NET_CHILD_BOOT) vs_booted = true;
        static NetChildState shown = NET_CHILD_FAILED;
        if (st != shown) {
            shown = st;
            host.set_title(st == NET_CHILD_SEARCHING ? i18n::tr("SM64DS DX \u2014 VS: looking for a host")
                         : st == NET_CHILD_JOINING ? i18n::tr("SM64DS DX \u2014 VS: joining")
                         : st == NET_CHILD_SEATED ? i18n::tr("SM64DS DX \u2014 VS: waiting for the host to start")
                         : st == NET_CHILD_FAILED ? i18n::tr("SM64DS DX \u2014 VS: no host (lobby closed or gone)")
                         : "SM64DS DX");
        }
        if (!vs_booted) return;
    }
    host.coop_board_watch();
    if ((vs_choice_page() == 0 || vs_choice_page() == 2 || vs_choice_adventure()) && !(vs_choice_adventure() && (g_coop_hall || g_coop_hall_coming()))) {   // (the
    //  co-op start's hall still coming: the game steps on, else its scene never loads -- the board over a white screen)   // ... and while the VS choice board is up (not VS's colour page: the Yoshis walk in; nor the adventure's over the hall, its figures too)
        while (acc >= 1.0 / DS_HZ) { acc -= 1.0 / DS_HZ; board_audio_frame(); ++g_rec.held; plat::test_pads_hold(); }   // (the game held, its music playing on)
        return;
    }
    if (menu_open()) { acc = 0; return; }                    // the game waits while the menu is up
    if (host.frozen()) { acc = 0; return; }                        // held still for a screenshot
    if (g_vs_howto) { while (acc >= 1.0 / DS_HZ) { acc -= 1.0 / DS_HZ; board_audio_frame(); } return; }   // How to Play up (its music on)
    if (g_vs_pause) { acc = 0; return; }       // split screen VS paused (Start)
    if (g_coop_n > 1 && (in.keys & BTN_START)) g_coop_start_at[0] = plat::now();   // (player 1 on the keyboard)
    const uint32_t keys = (g_coop_menu_by > 0 ? 0u : in.keys) | in.pad_keys;   // (co-op: another player's menu -- the keyboard is player 1's)
    const bool touch = in.touch || in.pad_touch;
    const int tx = in.touch ? in.tx : (int)in.px, ty = in.touch ? in.ty : (int)in.py;
    int steps = 0;
    const int k = native_refreshes();   // (native 120: two host refreshes to each of the DS's)
    while (acc >= 1.0 / (DS_HZ * k)) {
        acc -= 1.0 / (DS_HZ * k);
        if (sub + 1 < k) {   // a refresh between two DS ones
            ++sub;
            if (game_substep()) ++steps;
            continue;
        }
        sub = 0;
        uint32_t now_keys = keys | in.click_keys;
        if ((now_keys & BTN_B) && host.have_frame() && host.frame().title_start) now_keys |= BTN_A;   // (PRESS START: the bottom button too --
            //  on an Xbox or PlayStation pad the DS's A is the right one, and A or cross, a new player's first try, did nothing)
        in.click_keys = 0;
        team_note_step();
        int cam_x = in.cam_x, cam_y = in.cam_y;
        in.take_look(host, &cam_x, &cam_y);   // (the mouse's drag)
        g_rec.note(frames + 1, InputState{now_keys, tx, ty, touch, in.stick_x, in.stick_y, cam_x, cam_y}, std::max(local_players(), g_coop_n));
        if (game_step(now_keys, tx, ty, touch, in.stick_x, in.stick_y, cam_x, cam_y)) { ++steps; ++frames; g_rec.stepped(); }
        else if (g_trapped) {
            static bool told;
            if (!told) {
                told = true;
                std::fprintf(stderr, "sm64ds: stopped at game frame %u; your input is in build/last_run.inputs "
                                     "(sm64ds --replay build/last_run.inputs reproduces it)\n", frames + 1);
            }
        }
    }
    if (steps) host.upload();
    host.vs_ask();
}

}  // namespace session

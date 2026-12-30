// The spot notes (spots.h).
#include "core/session/spots.h"

#include <cmath>
#include <cstdio>
#include <ctime>
#include <string>
#include "core/app/options.h"
#include "core/app/session.h"
#include "core/game/guest.h"
#include "core/input/mapper.h"
#include "core/settings/settings.h"
#include "core/ui/vs_board.h"
#include "platform/platform.h"
#include "core/session/netlink.h"
#include "game_guest.h"
#include "core/game/game_calls.h"

namespace session {

// a new note's file: spots/<kind>-<local date and time>.txt, the folder made if need be
static std::string spot_path(const char *kind) {
    const std::string dir = plat::app_data_dir() + "/spots";
    plat::make_dirs(dir);
    char stamp[32];
    const std::time_t t = std::time(nullptr);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&t));   // (the main thread's)
    return dir + "/" + kind + "-" + stamp + ".txt";
}

bool note_spot(const HiresPresent &hp, const float *fx_view, unsigned frames) {
    const float *V = fx_view, *P = hp.proj;
    float cw[3], fw[3];
    for (int r = 0; r < 3; ++r) {
        cw[r] = -8.0f * (V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]);
        fw[r] = -V[r * 3 + 2];   // (the eye's forward, -z, in the world)
    }
    const float fov = std::fabs(P[5]) > 1e-9f ? 2.0f * std::atan(std::fabs(P[11]) / std::fabs(P[5])) * 57.2957795f : 60.0f;   // (the DS's projection is scaled: y's over w's)
    const std::string path = spot_path("spot");
    if (FILE *f = std::fopen(path.c_str(), "w")) {
        std::fprintf(f, "frame %u sublevel %d\n", hp.frame, (int)hp.sublevel);
        if (!hp.play) {   // (out of play -- a cutscene, a menu: the frame alone, to find it in build/last_run.inputs; someone froze
                           // the intro's letter, and nothing was noted)
            std::fprintf(f, "out of play (game frame %u in build/last_run.inputs)\n", frames);
            std::fclose(f);
            std::fprintf(stderr, "sm64ds: spot noted in %s\n", path.c_str());
            return false;
        }
        std::fprintf(f, "SM64DS_CAM=\"%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.1f\"\n", cw[0], cw[1], cw[2], cw[0] + fw[0] * 1000, cw[1] + fw[1] * 1000, cw[2] + fw[2] * 1000, fov);
        for (int i = 0; i < 4; ++i)
            if (hp.players[i][3] > 0.5f) std::fprintf(f, "player %d %.0f %.0f %.0f (state %.0f)\n", i, hp.players[i][0] * 8, hp.players[i][1] * 8, hp.players[i][2] * 8, hp.players[i][3]);
        std::fprintf(f, "framerate %d shadows %d ao %d reflections %d materials %d grass %d widescreen %d\n", g_set.framerate, g_set.shadows, g_set.ao,
                     g_set.reflections, g_set.materials, g_set.grass, g_set.widescreen);
        std::fprintf(f, "view %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.4f %.4f %.4f\n", V[0], V[1], V[2], V[3], V[4], V[5], V[6], V[7], V[8], V[9], V[10], V[11]);
        if (uint32_t na = 0; ::ok(game_call_vs_colour_note(&g_game, &na), "game_vs_colour_note") && na)   // (each VS Yoshi's colour state)
            std::fputs(reinterpret_cast<const char *>(game_memory(&g_game) + na), f);
        std::fclose(f);
        std::fprintf(stderr, "sm64ds: spot noted in %s\n", path.c_str());
    }
    return true;
}

void coop_board_watch(bool have_hp, const HiresPresent &hp, int layout) {
    static double since = 0;
    static bool written = false;
    if (!(vs_choice_open() && vs_choice_adventure() && !g_coop_hall)) { since = 0; written = false; return; }
    const double now = plat::now();
    if (since == 0) since = now;
    if (written || now - since < 3.0) return;
    written = true;
    char buf[1024];
    std::snprintf(buf, sizeof buf,
                  "co-op board without its hall for 3 s\nhall state %08x (1 asked, 2 up, 4 board asked, 8 two pads; frames since asked %u)\n"
                  "page %d players %d asking %d coop_n %d split %d shared %d touchless %d layout %d pads %d local %d coop_adv %d\n"
                  "frame %u play %d menu_screen %d cutscene %d sublevel %d master %08x\n",
                  g_coop_hall_st, g_coop_hall_st >> 16, vs_choice_page(), vs_choice_players(), (int)g_coop_asking, g_coop_n, g_opt.split, (int)g_coop_shared,
                  (int)touchless(), layout, pads_connected_n(), netlink_local_players(), (int)g_coop_adv,
                  have_hp ? hp.frame : 0u, have_hp ? (int)hp.play : -1, have_hp ? hp.menu_screen : -9, have_hp ? (int)hp.cutscene : -1,
                  have_hp ? (int)hp.sublevel : -1, have_hp ? hp.master : 0u);
    std::fputs(buf, stderr);
    if (FILE *f = std::fopen(spot_path("coop-board").c_str(), "w")) { std::fputs(buf, f); std::fclose(f); }
}

}  // namespace session

// What the other files use of hud.cpp: the HUD groups' OAM entries, the course HUD's last frame, the colour page's
// flag, the OAM sort, and the VS lobby's "ask who is playing" flag, which game_frame sets.
#pragma once
#include <cstdint>

static constexpr int kHudGroups = 4, kHudGroupKeys = 24;

namespace rt {
extern const int (&g_hud_count)[kHudGroups];                // the count each counter on screen shows, -1 none
extern const uint64_t (&g_hud_group_oam)[kHudGroups][2][2]; // each group's OAM entries: [group][engine A, B][0-63, 64-127]
extern const uint32_t &g_meter_frame;                       // the frame the course HUD (dMeter_c) last drew in
extern const bool &g_vs_hold;                               // the host app's VS colour page is up (game_vs_hold)
extern bool &g_vs_ask_armed;   // writable: hud's; core's game_frame arms it (the title menu program has run)
void hud_oam_for_ppu();                                     // the OAM shown, sorted into the HUD's (before the PPU draws)
}

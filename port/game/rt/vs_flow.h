// What the other files use of vs_flow.cpp: VS's mode, rules, clock and Battle settings, the course menu's state, the
// sounds flag and the rematch's. Writable for a second writer: the course menu's pick (vs_colours), the adventure map
// chosen (vs_play), the rematch's quit (split_cam) and the clock (battle).
#pragma once
#include <cstdint>

namespace rt {
extern const bool &g_battle;                    // VS Battle mode
extern const int &g_vs_time;                    // VS's clock: seconds left, -1 none
extern const int &g_battle_lives, &g_battle_n, &g_battle_time;   // Battle's lives, players, time pick (the mode page's)
int bt_course(int what);                        // the Battle course's own numbers (battle)
extern const bool &g_vs_versus_sounds;          // VS on one screen: a player's sounds are theirs (game_vs_rematch)
extern const uint64_t &g_vs_course_at;          // the frame the course menu last moved
extern const uint64_t &g_vs_solo_yes_until;     // Practice's "Practice alone?" answered Yes until then
extern const int (&kVsExtraLevels)[5];          // the extra VS courses' levels
bool vs_extras_offered();                       // the extra courses are offered (no link icon)
extern int &g_vs_course;   // writable: vs_colours' game_vs_course sets it to -1 in play
extern int &g_vs_extra;    // writable: vs_colours' sm64ds_vs_course_pad steps it
extern const int &g_vs_rules;                   // VS's rules: 1 the DS's stars (game_vs_rules)
extern int &g_vs_level_over;   // writable: vs_play's game_vs_level sets the adventure map chosen
extern const bool &g_vs_local;                  // the rematch asked on this Mac only (split_cam)
extern bool &g_quit_from_rematch;   // writable: split_cam's sm64ds_vs_rematch_done and sm64ds_vs_quit_confirm set it
namespace rw {
extern int &g_vs_time;     // writable: battle's bt_new_match and sm64ds_battle_cleanup clear the clock
}
}

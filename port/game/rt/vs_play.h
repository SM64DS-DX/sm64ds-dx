// What the other files use of vs_play.cpp: the star spots' pool, the steps the frame runs, the marker and star
// finder, the arena's files and the adventure map chosen. Writable for a second writer: the pool's count (battle) and
// the hall's left flag (coop).
#pragma once
#include <cstdint>

struct VsSpot { int32_t x, y, z; };
struct dActor_c;

namespace rt {
extern const VsSpot (&g_vs_pool)[24];   // the VS stars' spots (vs_pool_build): battle's starts and items
extern int &g_vs_pool_n;     // writable: vs_play's; battle's bt_new_match empties the pool
extern bool &g_hall_leaving; // writable: vs_play's; coop's sm64ds_coop_hall_leaving / _hall_go set it
uint32_t vs_rand();                     // VS's own random numbers (the stars' order; battle's picks)
void vs_pool_build();                   // the star spots gathered (battle, at a match's start)
dActor_c *vs_find(unsigned id, int star);   // a star marker (180) or star (178) with that star id (core)
void vs_stars_step();                   // core's game_frame, each frame: the VS stars
void vs_bombs_step();                   // ... Bowser's arena's Bob-ombs
void vs_arena_rim_step();               // ... the arena's rim
void vs_shells_step();                  // ... the arena's shells
void vs_shell_ride_step();              // ... a shell ridden
void vs_bomb_files(bool hold);          // the arena Bob-ombs' files held or let go (vs_course)
int vs_level_over();                    // the adventure map a VS match loads instead, -1 none (vs_course)
}

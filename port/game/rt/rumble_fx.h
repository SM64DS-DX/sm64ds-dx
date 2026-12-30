// What the other files use of rumble_fx.cpp: the hit and collection counts the 2D effects read, and a player's state
// as rumble sees it.
#pragma once
#include <cstdint>

namespace rt {
extern const uint32_t (&g_hit_seq)[4];   // each player's hits taken (read-only view; rumble_state counts them)
extern const uint32_t (&g_got_seq)[4];   // each player's stars and keys collected (read-only view)
void rumble_state(void *pl, const char *name);   // a player state begun: its rumble, the hit count, the cannon's blast
}

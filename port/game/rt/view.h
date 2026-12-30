// What the other files use of view.cpp: the notes of the actors asleep off screen. The sound continuation reads them,
// and cont_fill removes the expired ones.
#pragma once
#include <cstdint>
#include <unordered_map>

struct SleepNote { int32_t pos[3]; uint64_t frame; };

namespace rt {
extern std::unordered_map<uint32_t, SleepNote> &g_sleeping;   // writable: view's; audio's cont_fill erases
bool view_margins(bool play);   // this picture's HUD counters drawn out into the 16:9 margins (game_view's part, set per picture)
}

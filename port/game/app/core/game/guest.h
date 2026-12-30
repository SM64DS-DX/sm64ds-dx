// The recompiled game's one instance, and the trap check every call
// into it goes through. The calls themselves: game_calls.h.
#pragma once

#include "core/game/game_calls.h"

extern struct w2c_game g_game;
extern bool g_trapped;               // the game trapped: it is not called again
bool ok(int code, const char *what);   // code 0: true; else says where the game trapped, sets g_trapped

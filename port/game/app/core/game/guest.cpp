#include "core/game/guest.h"

#include <cstdio>
#include "game_guest.h"

w2c_game g_game;
bool g_trapped;

bool ok(int code, const char *what) {
    if (code == 0) return true;
    std::fprintf(stderr, "sm64ds: the game trapped in %s: %s\n", what, game_trap_name(code));
    g_trapped = true;
    return false;
}

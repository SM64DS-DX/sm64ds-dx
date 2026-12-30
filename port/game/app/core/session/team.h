// Every player's part of a recording (core/input/replay.h): what steers the game beside player 1's input -- players
// 2-4's controllers, who joins, leaves or switches character, the VS and co-op boards' choices, and the few things this
// Mac decides as it runs (split screen at 60 or 30, the held look, the view past a room's edge, the parts' shape). Live play notes them;
// a replay does the same calls again, before the same game step. Portable C++.
//
// A step's passes for the other players' pictures count too (team_pass).
#pragma once

#include <cstdint>
#include <functional>
#include "core/input/replay.h"
#include "core/ui/vs_board.h"

namespace session {

// Live play: players 2-4's controllers to the game (VS as one game, or the co-op team), noted as they change
void team_pad(int k, uint32_t keys, int sx, int sy, int cx, int cy);
void team_note_pads();   // ... how many controllers are connected (each poll)
void team_note_step();   // ... what this Mac decided, as the next step takes it

// A replay: one recorded act done again (apply: a board's answer, ask: the game's question -- the board comes up)
void team_do(const Replay::Act &a, const std::function<void(VsChoice)> &apply, const std::function<void()> &ask);
void team_step();        // ... the players' controllers as they stand, before each step (as live play sends them each poll)

// Another player's picture's pass of the game (the renderer, before each): live play notes it; a replay does it only if
// live play did, in the shape it had then (*shape: game_view's)
bool team_pass(int who, uint32_t *shape);
void team_passes_due(unsigned next_step);   // a replay, a step taken: the passes before the next one
void team_passes_done();   // ... and its picture drawn, or not: those no picture made

}  // namespace session

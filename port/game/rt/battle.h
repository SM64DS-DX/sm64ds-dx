// What the other files use of battle.cpp: the step each frame, starting a match, whether Battle is on, and the flag
// for a stage torn down, which present clears.
#pragma once

extern "C" int sm64ds_battle_on(void);

namespace rt {
void battle_step();          // core's game_frame, each frame: VS Battle
void bt_new_match();         // a Battle level's load: the last match's state cleared (vs_play)
extern const bool &g_stage_gone;   // no stage: from one's teardown till the next begins (present tells the host no level)
}

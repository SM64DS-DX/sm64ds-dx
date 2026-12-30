// VS Battle's music, in place of each course's own song (rt/battle_music.cpp).
#pragma once

enum class BattleMusic { Courses, Theme, Medley };   // each course's own song; the pack's Battle theme; the Mario medley
void battle_music_pick(BattleMusic which);           // (every frame, with the match's rules)

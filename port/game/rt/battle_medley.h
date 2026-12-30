// The Mario medley for VS Battle, put together from the player's own cartridge (rt/battle_medley.cpp).
#pragma once
#include <cstdint>
#include <vector>

struct SoundArchive;

struct BattleMedley {
    std::vector<uint8_t> seq;    // the song (an SSEQ file)
    std::vector<uint8_t> bank;   // its instruments (an SBNK file, its four wave-archive links left empty)
    int waves[4] = {-1, -1, -1, -1};   // the wave archives those links want, by number (-1: none)
};
// false where the cartridge hasn't the songs or instruments the score names
bool battle_medley_build(const SoundArchive &sounds, BattleMedley &out);

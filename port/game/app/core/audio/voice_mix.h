// The voices mixed by the host on its own core (voice_mix.cpp; port/game/snd7.cpp's MixFrame).
#pragma once
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "snd7.h"

namespace vmix {
// One frame of the driver's voices (mf.frames samples) into the buses (10 floats a sample: the music's
// lead, pad, bass, percussion, then the effects; L R each) and the placed streams (16 x 4096 floats,
// mono; `active` those with sound). guest: the game's memory (the waves).
// waves: the bytes of each voice started this frame (by its serial), copied by the game's thread when
// it started (wave_copies).
using WaveCopies = std::unordered_map<uint32_t, std::shared_ptr<const std::vector<uint8_t>>>;
// The voice pack's clips (core/pack/addons.h), by the FNV-1a 64 of the DS wave's bytes they stand in for: each a
// 48 kHz clip, `ratio` of its samples to one of the wave's. Only ADPCM waves that don't loop; a voice whose wave has
// one plays it in its place (its pitch, volumes, place and end as the game has them). Set from any thread.
struct HdClip { std::vector<float> s; double ratio = 6; };
struct HdVoices {
    std::unordered_map<uint64_t, std::shared_ptr<const HdClip>> by_hash;
    std::vector<uint32_t> lengths;   // the waves' byte lengths (only those are hashed)
};
void set_hd_voices(std::shared_ptr<const HdVoices> v);   // null: none
void mix(const uint8_t *guest, const snd7::MixFrame &mf, const WaveCopies &waves, int quality, float *buses, float *pos, uint16_t &active);
// (the game's thread) the waves of the voices new in mf, copied -- a wave seen before, unchanged (a
// checksum of its bytes), shared, not copied again
void wave_copies(const uint8_t *guest, const snd7::MixFrame &mf, WaveCopies &out);
}

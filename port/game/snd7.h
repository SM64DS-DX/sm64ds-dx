// The ARM7 sound driver, high-level (snd7.cpp).
#ifndef PORT_GAME_SND7_H
#define PORT_GAME_SND7_H

#include <cstdint>

namespace snd7 {

// The voices for the host's mixer (snd7.cpp, offloaded): each voice at the frame's start and after
// each driver tick (seg_at: the frame's sample where it begins), the SND players placed then.
// The same layout in the guest (wasm32) and the host (port/game/app/core/audio/voice_mix.cpp).
struct VoiceSnap {
    double step;
    uint32_t serial, data, loop_start, end;
    float gain_l, gain_r;
    uint8_t on, type, format, loop, raw, running, duty, cat;
    int8_t player;
    uint8_t music, pad[6];
};
static_assert(sizeof(VoiceSnap) == 48, "VoiceSnap: one layout, guest and host");
struct MixFrame {
    static constexpr int kMaxSeg = 64, kVoices = 48;
    uint32_t frames, nseg, base, pad;
    uint32_t seg_at[kMaxSeg];
    uint16_t positioned[kMaxSeg];
    VoiceSnap v[kMaxSeg][kVoices];
};
const MixFrame *take_mixframe();                 // this frame's voices when the host mixes them, else null
uint16_t positioned_players();                   // the SND players placed now

void command(int32_t id, const uint32_t *arg);   // one SNDCommand from the ARM9
void set_shared_work(uint32_t addr);             // SNDi_SharedWork, if no command named it yet
void set_alarm_sink(void (*sink)(uint32_t));     // where alarm messages go (the PXI sound tag)
void set_native(bool on);                        // dry mix out; the host does the sound mode's effect
void render_frame();                             // one game frame of audio
const int16_t *take(uint32_t *frames);           // the rendered stereo frames since the last take
const float *take_float();                       // the same frames in float, 10 a frame: the music's buses by
                                                 // instrument (lead, pad, bass, percussion) L R, the effects L R
                                                 // (Original: the one mix as the lead bus)
void set_quality(int q);                         // 0 Original (the DS's playback), 1 Enhanced, 2 Cinematic
int quality();                                   // (the one set)
void set_music_players(uint16_t mask);           // the SND players playing the game's music
void set_solo_players(uint16_t mask, bool on);   // debugging: only these players' voices sound (on)
// A new song in place of some of the game's (the pack's music): a sequence whose first 64 bytes have one of
// these n fingerprints plays `seq` (an SSEQ file) instead, on `bank` (an SBNK file with its wave-archive links
// filled in). n 0: none.
void set_song_swap(const uint32_t *fingerprints, int n, const uint8_t *seq, const uint8_t *bank);
uint32_t song_fingerprint(uint32_t at);          // (a sequence's, at that address)
// The positioned sound effects (Enhanced, the Mac's sound processing): one mono stream a SND player,
// 4096 floats each, the frames take() returned; `active` the players with any, pos their place
// relative to the camera (camera units). clear_positioned once they are copied.
const float *take_positioned(uint16_t *active, float pos[16][3], int kind[16]);   // kind: 0 a thing, 1 player one, 2 a ghost
void clear_positioned();
void set_player_pos(int player, float x, float y, float z, int kind);   // a positioned sound's place (game_rt.cpp)
void set_world_pitch(float k);                   // placed sounds not player one's, faster (> 1) or slower

}  // namespace snd7

#endif

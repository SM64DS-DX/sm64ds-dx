// The ARM7 sound driver, high-level: the Nitro SDK's sequence player, bank
// and wave-archive lookups, envelopes and channel mixer, written for the host
// from the file formats (SSEQ/SSAR sequences, SBNK banks, SWAR wave archives)
// and the SDK's documented behaviour. The ARM9 side -- the game's own SND
// library, decompiled -- sends commands (arm7.cpp hands each list here) and
// reads back the shared work block: which players are active, their tick
// counters and sequence variables.
//
// Timing is the DS's: the driver runs every 64 x 2728 ARM7 cycles (~192 Hz);
// each run adds the tempo (scaled by the tempo ratio) to a counter and steps
// the sequence one tick per 240. Channels are mixed at 32768 Hz, the
// hardware's output rate, into a buffer the host drains every frame.
//
// Volumes follow the SDK's decibel model (tenths of a dB, -72.3 dB silent):
// velocity, track and player volumes go through a square law, the external
// faders are decibels already, the envelope is a decibel level scaled by 128.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "snd7.h"

namespace snd7 {
namespace {

constexpr int kRate = 32768;                               // the DS mixer's output rate
constexpr double kDriverHz = 33513982.0 / (64.0 * 2728.0); // ~191.97 Hz
constexpr int kSilentDb = -723;                            // tenths of a dB
constexpr int kEnvMin = kSilentDb * 128;
constexpr int kPlayers = 16, kTracks = 32, kChannels = 48;
// The DS has 16 hardware channels (0..15, what the game sees and locks). The Mac has room for more:
// 16..47 are extra voices for sequence notes when every hardware channel is busy -- on the DS a new
// note there took a fading one's channel or was not played at all (the title theme lost notes on its
// quieter tracks). Nothing of the game's sees them.
constexpr int kHwChannels = 16;

inline uint8_t rd8(uint32_t a) { return *reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(a)); }
inline uint16_t rd16(uint32_t a) { return static_cast<uint16_t>(rd8(a) | (rd8(a + 1) << 8)); }
inline uint32_t rd32(uint32_t a) { return rd16(a) | (static_cast<uint32_t>(rd16(a + 2)) << 16); }

int db_square(int v) {   // 0..127 through the square law, in tenths of a dB
    if (v <= 0) return kSilentDb;
    const int d = static_cast<int>(std::lround(400.0 * std::log10(std::min(v, 127) / 127.0)));
    return d < kSilentDb ? kSilentDb : d;
}

uint8_t attack_rate(int a) {   // the SDK's: 255 - a below 109, then a table
    static const uint8_t t[19] = {0, 1, 5, 14, 26, 38, 51, 63, 73, 84, 92, 100, 109, 116, 123, 127, 132, 137, 143};
    a &= 127;
    return a < 109 ? static_cast<uint8_t>(255 - a) : t[127 - a];
}
int fall_rate(int x) {         // decay and release
    x &= 127;
    if (x == 127) return 0xFFFF;
    if (x == 126) return 0x3C00;
    if (x < 50) return x * 2 + 1;
    return 0x1E00 / (126 - x);
}

uint32_t g_rng = 0x12345678;
int rnd() { g_rng = g_rng * 1664525u + 1013904223u; return static_cast<int>(g_rng >> 16); }

// ---- instruments -------------------------------------------------------------------
struct Inst {
    int type = 0;                  // 1 PCM, 2 PSG, 3 noise, 4 direct PCM; 0 none
    uint16_t wave = 0, arc = 0;
    uint8_t key = 60, a = 127, d = 127, s = 127, r = 127, pan = 64;
    bool drum = false;             // from a drum set
};

Inst read_param(uint32_t at, int type) {
    Inst i;
    i.type = type;
    i.wave = rd16(at);
    i.arc = rd16(at + 2);
    i.key = rd8(at + 4); i.a = rd8(at + 5); i.d = rd8(at + 6); i.s = rd8(at + 7); i.r = rd8(at + 8);
    i.pan = rd8(at + 9);
    return i;
}

bool find_inst(uint32_t bank, int program, int key, Inst &out) {
    if (!bank || program < 0 || static_cast<uint32_t>(program) >= rd32(bank + 0x38)) return false;
    const uint32_t ent = rd32(bank + 0x3C + program * 4);
    const int type = ent & 0xFF;
    const uint32_t at = bank + (ent >> 8);
    if (type >= 1 && type <= 5) { out = read_param(at, type); return true; }
    if (type == 16) {                                       // drum set: one instrument per key
        const int lo = rd8(at), hi = rd8(at + 1);
        if (key < lo || key > hi) return false;
        const uint32_t e = at + 2 + (key - lo) * 12;
        out = read_param(e + 2, rd8(e));
        out.drum = true;
        return out.type != 0;
    }
    if (type == 17) {                                       // key split: up to 8 regions
        int n = 0;
        for (int i = 0; i < 8; ++i) {
            const int k = rd8(at + i);
            if (!k) break;
            if (key <= k) {
                const uint32_t e = at + 8 + n * 12;
                out = read_param(e + 2, rd8(e));
                return out.type != 0;
            }
            ++n;
        }
    }
    return false;
}

// ---- channels ----------------------------------------------------------------------------
struct Track;
struct Channel {
    bool on = false;
    double born = 0; float peak = 0; int dbg_key = 0;   // debugging (GAME_SOUND_LIFE)
    int type = 0;                   // 1 PCM, 2 PSG, 3 noise
    // PCM source
    uint32_t data = 0;              // first sample (past the SWAV header)
    int format = 0;                 // 0 PCM8, 1 PCM16, 2 IMA ADPCM
    bool loop = false;
    double pos = 0;                 // in samples
    uint32_t loop_start = 0, end = 0;   // samples
    double base_rate = 0;           // the wave's own sample rate (Hz) at its original key
    // ADPCM
    int adpcm_pred = 0, adpcm_index = 0;
    uint32_t adpcm_at = 0;          // samples decoded so far
    int adpcm_loop_pred = 0, adpcm_loop_index = 0;
    bool adpcm_loop_saved = false;
    int16_t cur = 0, prev = 0;      // ADPCM: the last two decoded samples
    // PSG / noise
    int duty = 0;
    double phase = 0;
    uint16_t lfsr = 0x7FFF;
    // voice
    int player = -1;
    Track *track = nullptr;
    int key = 60, orig_key = 60, velocity = 127;
    int prio = 0;
    int length = 0;                 // sequence ticks left; -1 held (tie)
    bool fresh = false;             // started since the last envelope update: its length not yet counted
    int env = kEnvMin, stage = 0;   // 0 attack, 1 decay, 2 sustain, 3 release
    uint8_t att = 255;
    int dec = 0, sus = 0, rel = 0;
    int inst_pan = 64;
    int sweep = 0, sweep_len = 0, sweep_t = 0;   // portamento / sweep, 1/64 semitones
    uint16_t lfo_counter = 0;
    int lfo_delay_count = 0;
    // a channel the ARM9 set up itself (SND_SetupChannelPcm): fixed volume
    // and pan, playing once its timer starts -- the capture effect's playback
    bool raw = false, running = true;
    int raw_vol = 127, raw_shift = 0, raw_pan = 64;
    // computed each driver tick
    float gain_l = 0, gain_r = 0;
    double step = 0;
    // the host's quality: which voice this is (a new one each start), its loop played through once
    uint32_t serial = 0;
    bool wrapped = false;
    std::shared_ptr<const std::vector<int16_t>> decoded;   // an ADPCM wave decoded whole (looked up once a voice)
    int cat = 0;                    // what kind of instrument (the music's buses): 0 lead, 1 pad, 2 bass, 3 percussion
};
Channel g_ch[kChannels];
uint16_t g_locked;

// The capture units: unit 0 records the left mix (or channel 0), unit 1 the
// right (or channel 2), into a ring in main RAM, clocked by channel 1's / 3's
// timer. The game's capture effect plays the rings back on channels 1 and 3
// and has the ARM9 process each finished block in between (an alarm).
struct Capture {
    bool set = false, running = false;
    uint32_t buf = 0, len = 0;      // samples
    bool pcm8 = false, loop = true, from_channel = false;
    double pos = 0;
};
Capture g_cap[2];
// The output selector: each side from the mix (0), channel 1 (1), channel 3
// (2) or both (3); channels 1 / 3 can be kept out of the mix
int g_sel_l, g_sel_r;
bool g_ch1_unmixed, g_ch3_unmixed;
// alarms, in output samples; each sends `alarm | id << 8` to the ARM9
struct Alarm { bool set = false, running = false; double next = 0, period = 0; uint32_t id = 0; };
Alarm g_alarm[8];
void (*g_alarm_sink)(uint32_t);
// Native effects (the host's choice): the game's capture effect -- its
// Surround / Headphones sound modes, done on the DS by mixing L-R back in or
// cross-echoing -- still runs, but the output is the dry mix, for the host
// to spatialise properly
bool g_native;
double g_now;                       // output samples since boot
constexpr double kAlarmUnit = 64.0 * kRate / 33513982.0;   // an alarm tick, in samples
// PCM interpolation: cubic by default; SM64DS_AUDIO_DS=1 keeps the
// hardware's nearest-sample playback
bool g_nearest = std::getenv("SM64DS_AUDIO_DS") != nullptr;
// The host's audio quality (set_quality): 0 Original -- the DS's own playback, nearest-sample, its
// 16 voices, one 16-bit mix; 1 Enhanced, 2 Cinematic -- each voice band-limited (windowed sinc;
// PSG squares with their edges smoothed), its volume changes eased over a millisecond, a voice cut
// off fading out instead of clicking, extra voices when all 16 are busy, and the mix in floating
// point with the music and the sound effects apart (the host treats them each its own way)
int g_quality = 1;
uint32_t g_serial;
uint32_t g_swap_fp[16];             // set_song_swap: the songs replaced (their fingerprints)
int g_swap_n;                       // ... how many (0 none)
const uint8_t *g_swap_seq;          // ... the new song (an SSEQ file)
const uint8_t *g_swap_bank;         // ... its instruments (an SBNK file, its wave-archive links filled in)
uint16_t g_music_mask;              // the SND players the game's music plays on (set_music_players)
uint16_t g_solo_mask;               // debugging (SM64DS_SOLO_SOUND, game_rt.cpp): only these players' voices sound
bool g_solo_on;

// ---- tracks and players --------------------------------------------------------------------
struct Track {
    bool on = false;
    int player = -1;
    uint32_t base = 0, pc = 0;
    int wait = 0;
    bool note_wait = true, tie = false, muted = false, cmp = true;
    bool finish_wait = false;       // note-wait mode, a length-0 note: wait until it has finished sounding
    int vol = 127, expr = 127, pan = 0, transpose = 0, bend = 0, bend_range = 2, prio = 64;
    int ext_fader = 0, ext_pitch = 0, ext_pan = 0;
    int a = 255, d = 255, s = 255, r = 255;
    int mod_depth = 0, mod_speed = 16, mod_type = 0, mod_range = 1, mod_delay = 0;
    bool porta = false;
    int porta_key = 60, porta_time = 0, sweep_pitch = 0;
    int program = 0;
    uint32_t stack[3];
    int loops[3];
    int sp = 0;
    Channel *last = nullptr;        // the tied note's channel
};
Track g_tr[kTracks];

struct Player {
    bool on = false, paused = false;
    uint32_t bank = 0;
    int prio = 64, vol = 127, ext_fader = 0;
    int tempo = 120, tempo_ratio = 256, tempo_counter = 0;
    int tracks[16];
    int ntracks = 0;
    uint32_t ticks = 0;
};
Player g_pl[kPlayers];
// Where each player's sound is, relative to the camera (set_player_pos, from the game's positional
// sound helpers), and the frame it was last placed; a player started (START_SEQ) after its last
// placing is not positioned (a 2D sound on a player a positioned one had)
struct Place { int frame = -1, start = 0; float x = 0, y = 0, z = 0; int kind = 0; };   // kind: 0 a thing, 1 player one, 2 a ghost
float g_world_pitch = 1.0f;         // the world's sounds (placed, not player one's) played faster / slower: THI's scale
Place g_place[kPlayers];
int g_frame_no;                     // render_frame calls
bool positioned(int player) {
    // (placed up to 3 frames before its start is processed counts: the ARM9 places a sound as it asks
    // for it, and the start command reaches the driver two frames later -- a one-off sound, a voice or a
    // laugh, is never placed again; without this only the sounds placed every frame were in 3D)
    return player >= 0 && player < kPlayers && g_place[player].frame >= 0 && g_place[player].frame >= g_place[player].start - 3;
}

uint32_t g_shared;   // SNDSharedWork

int16_t *var_ptr(int player, int n) {
    if (!g_shared) return nullptr;
    if (n < 16) return reinterpret_cast<int16_t *>(static_cast<uintptr_t>(g_shared + 0x20 + player * 0x24 + n * 2));
    if (n < 32) return reinterpret_cast<int16_t *>(static_cast<uintptr_t>(g_shared + 0x260 + (n - 16) * 2));
    return nullptr;
}
int get_var(int player, int n) { int16_t *p = var_ptr(player, n); return p ? *p : 0; }
void set_var(int player, int n, int v) { if (int16_t *p = var_ptr(player, n)) *p = static_cast<int16_t>(v); }

void publish_status() {
    if (!g_shared) return;
    uint32_t players = 0;
    for (int i = 0; i < kPlayers; ++i)
        if (g_pl[i].on) players |= 1u << i;
    uint16_t chans = 0;
    for (int i = 0; i < kHwChannels; ++i)
        if (g_ch[i].on) chans |= static_cast<uint16_t>(1u << i);
    *reinterpret_cast<uint32_t *>(static_cast<uintptr_t>(g_shared + 4)) = players;
    *reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(g_shared + 8)) = chans;
    for (int i = 0; i < kPlayers; ++i)
        *reinterpret_cast<uint32_t *>(static_cast<uintptr_t>(g_shared + 0x20 + i * 0x24 + 0x20)) = g_pl[i].ticks;
}

void release(Channel &c) {
    if (c.on && c.stage != 3) c.stage = 3;
}
void kill(Channel &c) {
    {   // GAME_SOUND_LIFE="player:track" (debugging): each note of that track as its channel ends
        static int lp = -2, lt = -2;
        if (lp == -2) { lp = lt = -1; if (const char *m = std::getenv("GAME_SOUND_LIFE")) std::sscanf(m, "%d:%d", &lp, &lt); }
        if (c.on && c.track && c.player == lp && static_cast<int>(c.track - g_tr) % 16 == lt)
            std::fprintf(stderr, "snd7 life %.3fs key %d: %.1f ms, peak gain %.4f, stage %d, pos %.0f of %u\n", c.born / kRate, c.dbg_key, (g_now - c.born) / kRate * 1000, c.peak, c.stage, c.pos, c.end);
    }
    c.on = false;
    if (c.track && c.track->last == &c) c.track->last = nullptr;
    c.track = nullptr;
    c.player = -1;
}

// A free channel for this kind of voice, else the lowest-priority one (a
// releasing voice first). PSG voices live on channels 8-13, noise on 14-15.
Channel *alloc_channel(int type, int prio) {
    int lo = 0, hi = 15;
    if (type == 2) { lo = 8; hi = 13; }
    if (type == 3) { lo = 14; hi = 15; }
    Channel *best = nullptr;
    int best_score = 1 << 30;
    for (int i = hi; i >= lo; --i) {
        if (g_locked & (1u << i)) continue;
        Channel &c = g_ch[i];
        if (!c.on) return &c;
        const int score = c.prio * 2 + (c.stage == 3 ? 0 : 1);
        if (score < best_score && c.prio <= prio) { best_score = score; best = &c; }
    }
    static const bool no_extra = std::getenv("SM64DS_NO_EXTRA_VOICES") != nullptr;   // debugging
    if (g_quality > 0 && !no_extra)
        for (int i = kHwChannels; i < kChannels; ++i)   // all busy: an extra voice, rather than cut a note short
            if (!g_ch[i].on) return &g_ch[i];
    if (best) kill(*best);
    return best;
}

// ---- notes ----------------------------------------------------------------------------------
bool setup_wave(Channel &c, uint32_t bank, const Inst &in) {
    if (in.arc >= 4) return false;
    const uint32_t swar = rd32(bank + 0x18 + in.arc * 8);   // waveArcLink[arc].waveArc
    if (!swar || in.wave >= rd32(swar + 0x38)) return false;
    const uint32_t off = rd32(swar + 0x3C + in.wave * 4);
    if (!off) return false;
    const uint32_t w = swar + off;
    c.format = rd8(w);
    c.loop = rd8(w + 1) != 0;
    const uint16_t timer = rd16(w + 4);
    const uint32_t ls = rd16(w + 6), ll = rd32(w + 8);
    c.data = w + 12;
    c.base_rate = timer ? 16756991.0 / timer : rd16(w + 2);
    if (c.format == 0) { c.loop_start = ls * 4; c.end = (ls + ll) * 4; }
    else if (c.format == 1) { c.loop_start = ls * 2; c.end = (ls + ll) * 2; }
    else {
        c.loop_start = ls ? (ls * 4 - 4) * 2 : 0;
        c.end = (ls + ll) * 4 > 4 ? ((ls + ll) * 4 - 4) * 2 : 0;
        c.adpcm_pred = static_cast<int16_t>(rd16(c.data));
        c.adpcm_index = std::min<int>(rd8(c.data + 2), 88);
        c.adpcm_at = 0;
        c.adpcm_loop_saved = false;
        c.cur = static_cast<int16_t>(c.adpcm_pred);
    }
    c.pos = 0;
    return c.end > 0;
}

void note_on(Track &t, Player &p, int key, int vel, int len) {
    key = std::min(std::max(key, 0), 127);
    if (t.tie && t.last && t.last->on && t.last->track == &t) {   // tie: retune the held note
        Channel &c = *t.last;
        c.key = key;
        c.velocity = vel;
        c.length = -1;
        return;
    }
    {   // GAME_SOUND_MUTE="player:track" / GAME_SOUND_SOLO="player:track" (debugging): one track muted, or alone
        static int mp = -2, mt = -2, sp = -2, st = -2;
        if (mp == -2) {
            mp = mt = sp = st = -1;
            if (const char *m = std::getenv("GAME_SOUND_MUTE")) std::sscanf(m, "%d:%d", &mp, &mt);
            if (const char *m = std::getenv("GAME_SOUND_SOLO")) std::sscanf(m, "%d:%d", &sp, &st);
        }
        const int tr_i = static_cast<int>(&t - g_tr);
        if (t.player == mp && tr_i % 16 == mt) return;
        if (sp >= 0 && !(t.player == sp && tr_i % 16 == st)) return;
    }
    // GAME_SOUND_STATS=1 (debugging): per track, notes asked for, no instrument found, no free voice
    static const bool stats = std::getenv("GAME_SOUND_STATS") != nullptr;
    static int st_n[64], st_noinst[64], st_novoice[64], st_prog[64], st_player[64];
    static double st_last = 0;
    const int ti = static_cast<int>(&t - g_tr) & 63;
    if (stats) {
        ++st_n[ti]; st_prog[ti] = t.program; st_player[ti] = t.player;
        if (g_now - st_last > kRate * 5) {
            st_last = g_now;
            std::fprintf(stderr, "snd7 stats %.0fs:", g_now / kRate);
            for (int i = 0; i < 64; ++i)
                if (st_n[i]) std::fprintf(stderr, " [tr%d pl%d prog%d n%d noinst%d novoice%d]", i, st_player[i], st_prog[i], st_n[i], st_noinst[i], st_novoice[i]);
            std::fprintf(stderr, "\n");
        }
    }
    Inst in;
    if (!find_inst(p.bank, t.program, key, in)) { if (stats) ++st_noinst[ti]; return; }
    const int type = in.type == 2 ? 2 : in.type == 3 ? 3 : 1;
    const int prio = std::min(p.prio + t.prio, 255);
    Channel *cp = alloc_channel(type, prio);
    if (!cp) {
        if (stats) ++st_novoice[ti];
        static const bool vt = std::getenv("GAME_SOUND_VOICETRACE") != nullptr;   // debugging: what holds the channels when a note finds none
        if (vt) {
            std::fprintf(stderr, "snd7 novoice %.2fs player %d track %ld prio %d:", g_now / kRate, t.player, (long)(&t - g_tr) % 16, prio);
            for (int i = 0; i < 16; ++i) std::fprintf(stderr, " [%d pl%d tr%ld p%d st%d env%d%s]", i, g_ch[i].player, g_ch[i].track ? (long)(g_ch[i].track - g_tr) % 16 : -1L, g_ch[i].prio, g_ch[i].stage, g_ch[i].env >> 7, (g_locked >> i) & 1 ? " L" : "");
            std::fprintf(stderr, "\n");
        }
        return;
    }
    Channel &c = *cp;
    c = Channel();
    c.type = type;
    if (type == 1 && !setup_wave(c, p.bank, in)) return;
    if (type == 2) c.duty = in.wave & 7;
    c.on = true;
    c.serial = ++g_serial;
    c.player = t.player;
    c.track = &t;
    c.key = key;
    c.born = g_now; c.dbg_key = key;
    c.orig_key = in.key;
    // the instrument's kind, for the host's per-instrument treatment (Enhanced): a drum set's or noise
    // percussion; low notes bass; a looping wave that fades out slowly a pad (strings, choirs, organs)
    c.cat = in.drum || type == 3 ? 3 : key <= 47 ? 2 : (type == 1 && c.loop && in.r <= 115) ? 1 : 0;
    c.velocity = vel;
    c.prio = prio;
    c.length = t.tie ? -1 : len;
    c.fresh = true;
    c.att = attack_rate(t.a != 255 ? t.a : in.a);
    c.dec = fall_rate(t.d != 255 ? t.d : in.d);
    c.sus = db_square(t.s != 255 ? t.s : in.s) * 128;
    c.rel = fall_rate(t.r != 255 ? t.r : in.r);
    c.env = kEnvMin;
    c.stage = 0;
    c.inst_pan = in.pan;
    static const bool trace = std::getenv("GAME_SOUND_TRACE") != nullptr;   // debugging: every note
    if (trace)
        std::fprintf(stderr, "snd7 %.2fs note player %d track %ld prog %d key %d (inst key %d) type %d fmt %d rate %.0f len %u loop %d vel %d dur %d ch %ld\n",
                     g_now / kRate, t.player, (long)(&t - g_tr), t.program, key, in.key, type, c.format, c.base_rate, c.end, c.loop, vel, len,
                     (long)(cp - g_ch));
    c.lfo_delay_count = 0;
    c.lfo_counter = 0;
    if (t.porta || t.sweep_pitch) {                          // glide from the porta key
        c.sweep = (t.porta ? (t.porta_key - key) * 64 : 0) + t.sweep_pitch;
        if (t.porta_time == 0) c.sweep_len = std::max(len, 1) * 240 / 120;   // over the note
        else {                                                // time^2 x |sweep| >> 11 (the SDK's)
            const int64_t v = static_cast<int64_t>(t.porta_time) * t.porta_time * std::abs(c.sweep);
            c.sweep_len = static_cast<int>(std::max<int64_t>(v >> 11, 1));
        }
        c.sweep_t = 0;
    }
    t.porta_key = key;
    if (t.tie) t.last = &c;
}

// ---- the sequence interpreter -----------------------------------------------------------------
uint32_t read_varlen(uint32_t &pc) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        const uint8_t b = rd8(pc++);
        v = (v << 7) | (b & 0x7F);
        if (!(b & 0x80)) break;
    }
    return v;
}

void stop_track(Track &t) {
    for (Channel &c : g_ch)
        if (c.on && c.track == &t) { release(c); c.track = nullptr; }
    t.on = false;
}

void stop_player(int i, bool hard) {
    Player &p = g_pl[i];
    for (int k = 0; k < p.ntracks; ++k) stop_track(g_tr[p.tracks[k]]);
    for (Channel &c : g_ch)
        if (c.on && c.player == i) { if (hard) kill(c); else release(c); }
    p.on = false;
    p.ntracks = 0;
}

int alloc_track() {
    for (int i = 0; i < kTracks; ++i)
        if (!g_tr[i].on) return i;
    return -1;
}

void start_track(Player &p, int pi, int slot, uint32_t base, uint32_t pc) {
    const int ti = alloc_track();
    if (ti < 0 || slot >= 16) return;
    Track &t = g_tr[ti];
    t = Track();
    t.on = true;
    t.player = pi;
    t.base = base;
    t.pc = pc;
    p.tracks[slot] = ti;
    if (slot >= p.ntracks) p.ntracks = slot + 1;
}

// Runs one track until it waits. Returns false when it ends.
bool run_track(Track &t, Player &p, int pi) {
    int guard = 0;
    while (t.wait <= 0) {
        if (++guard > 10000) return false;                    // a sequence that never waits
        uint32_t pc = t.pc;
        uint8_t op = rd8(pc++);
        bool exec = true;
        int arg_mode = 0;                                     // 0 plain, 1 random, 2 variable
        if (op == 0xA2) { exec = t.cmp; op = rd8(pc++); }     // if: only when the last compare held
        if (op == 0xA0 || op == 0xA1) { arg_mode = op == 0xA0 ? 1 : 2; op = rd8(pc++); }
        // the command's last argument, as the prefix gives it
        auto last_arg = [&](int plain_kind) -> int {          // plain_kind: 0 u8, 1 s16, 2 varlen, 3 s8
            if (arg_mode == 1) {
                const int lo = static_cast<int16_t>(rd16(pc)), hi = static_cast<int16_t>(rd16(pc + 2));
                pc += 4;
                return hi > lo ? lo + rnd() % (hi - lo + 1) : lo;
            }
            if (arg_mode == 2) return get_var(pi, rd8(pc++));
            switch (plain_kind) {
            case 0: return rd8(pc++);
            case 1: { const int v = static_cast<int16_t>(rd16(pc)); pc += 2; return v; }
            case 3: return static_cast<int8_t>(rd8(pc++));
            default: return static_cast<int>(read_varlen(pc));
            }
        };
        if (op < 0x80) {                                      // note: key, velocity, length
            const int vel = rd8(pc++);
            const int len = last_arg(2);
            t.pc = pc;
            if (exec) {
                if (!t.muted) note_on(t, p, op + t.transpose, vel, len);
                if (t.note_wait) {
                    t.wait = len;
                    // a length-0 note in note-wait mode plays to its end, and the
                    // track waits for that (the SDK's noteFinishWait): Peach's letter
                    // is six clips one after another, not on top of each other
                    if (len == 0 && !t.tie) { t.finish_wait = true; return true; }
                }
            }
            continue;
        }
        switch (op) {
        case 0x80: { const int v = last_arg(2); if (exec) t.wait = v; break; }
        case 0x81: { const int v = last_arg(2); if (exec) t.program = v; break; }
        case 0x93: {                                          // open track
            const int slot = rd8(pc);
            const uint32_t off = rd8(pc + 1) | (rd8(pc + 2) << 8) | (rd8(pc + 3) << 16);
            pc += 4;
            if (exec) start_track(p, pi, slot, t.base, t.base + off);
            break;
        }
        case 0x94: {                                          // jump
            const uint32_t off = rd8(pc) | (rd8(pc + 1) << 8) | (rd8(pc + 2) << 16);
            pc += 3;
            if (exec) pc = t.base + off;
            break;
        }
        case 0x95: {                                          // call
            const uint32_t off = rd8(pc) | (rd8(pc + 1) << 8) | (rd8(pc + 2) << 16);
            pc += 3;
            if (exec && t.sp < 3) { t.stack[t.sp] = pc; t.loops[t.sp] = 0; ++t.sp; pc = t.base + off; }
            break;
        }
        case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6:
        case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: {
            const int n = rd8(pc++);
            const int v = last_arg(1);
            if (!exec) break;
            const int cur = get_var(pi, n);
            switch (op) {
            case 0xB0: set_var(pi, n, v); break;
            case 0xB1: set_var(pi, n, cur + v); break;
            case 0xB2: set_var(pi, n, cur - v); break;
            case 0xB3: set_var(pi, n, cur * v); break;
            case 0xB4: if (v) set_var(pi, n, cur / v); break;
            case 0xB5: set_var(pi, n, v >= 0 ? cur << v : cur >> -v); break;
            case 0xB6: set_var(pi, n, v ? (v > 0 ? rnd() % (v + 1) : -(rnd() % (-v + 1))) : 0); break;
            case 0xB8: t.cmp = cur == v; break;
            case 0xB9: t.cmp = cur >= v; break;
            case 0xBA: t.cmp = cur > v; break;
            case 0xBB: t.cmp = cur <= v; break;
            case 0xBC: t.cmp = cur < v; break;
            case 0xBD: t.cmp = cur != v; break;
            }
            break;
        }
        case 0xC0: { const int v = last_arg(0); if (exec) t.pan = v - 64; break; }
        case 0xC1: { const int v = last_arg(0); if (exec) t.vol = v; break; }
        case 0xC2: { const int v = last_arg(0); if (exec) p.vol = v; break; }
        case 0xC3: { const int v = last_arg(3); if (exec) t.transpose = v; break; }
        case 0xC4: { const int v = last_arg(3); if (exec) t.bend = v; break; }
        case 0xC5: { const int v = last_arg(0); if (exec) t.bend_range = v; break; }
        case 0xC6: { const int v = last_arg(0); if (exec) t.prio = v; break; }
        case 0xC7: { const int v = last_arg(0); if (exec) t.note_wait = v != 0; break; }
        case 0xC8: {
            const int v = last_arg(0);
            if (exec) {
                t.tie = v != 0;
                if (!t.tie && t.last) { release(*t.last); t.last = nullptr; }
            }
            break;
        }
        case 0xC9: { const int v = last_arg(0); if (exec) { t.porta_key = v + t.transpose; t.porta = true; } break; }
        case 0xCA: { const int v = last_arg(0); if (exec) t.mod_depth = v; break; }
        case 0xCB: { const int v = last_arg(0); if (exec) t.mod_speed = v; break; }
        case 0xCC: { const int v = last_arg(0); if (exec) t.mod_type = v; break; }
        case 0xCD: { const int v = last_arg(0); if (exec) t.mod_range = v; break; }
        case 0xCE: { const int v = last_arg(0); if (exec) t.porta = v != 0; break; }
        case 0xCF: { const int v = last_arg(0); if (exec) t.porta_time = v; break; }
        case 0xD0: { const int v = last_arg(0); if (exec) t.a = v; break; }
        case 0xD1: { const int v = last_arg(0); if (exec) t.d = v; break; }
        case 0xD2: { const int v = last_arg(0); if (exec) t.s = v; break; }
        case 0xD3: { const int v = last_arg(0); if (exec) t.r = v; break; }
        case 0xD4: {                                          // loop start
            const int v = last_arg(0);
            if (exec && t.sp < 3) { t.stack[t.sp] = pc; t.loops[t.sp] = v; ++t.sp; }
            break;
        }
        case 0xD5: { const int v = last_arg(0); if (exec) t.expr = v; break; }
        case 0xD6: { last_arg(0); break; }                    // print variable (debug)
        case 0xE0: { const int v = last_arg(1); if (exec) t.mod_delay = v; break; }
        case 0xE1: { const int v = last_arg(1); if (exec) p.tempo = v; break; }
        case 0xE3: { const int v = last_arg(1); if (exec) t.sweep_pitch = v; break; }
        case 0xFC:                                            // loop end
            if (exec && t.sp > 0) {
                const int top = t.sp - 1;
                if (t.loops[top] == 0) pc = t.stack[top];     // 0: forever
                else if (--t.loops[top] > 0) pc = t.stack[top];
                else t.sp = top;
            }
            break;
        case 0xFD:                                            // return
            if (exec && t.sp > 0) pc = t.stack[--t.sp];
            break;
        case 0xFE: pc += 2; break;                            // which tracks to allocate
        case 0xFF:                                            // end of track
            if (exec) { t.pc = pc; return false; }
            break;
        default:
            if (std::getenv("GAME_SOUND_TRACE"))
                std::fprintf(stderr, "snd7: unknown sequence command %02x at %08x\n", op, t.pc);
            return false;
        }
        t.pc = pc;
    }
    return true;
}

void seq_tick(int pi) {
    Player &p = g_pl[pi];
    bool any = false;
    for (int k = 0; k < p.ntracks; ++k) {
        const int ti = p.tracks[k];
        if (ti < 0 || !g_tr[ti].on) continue;
        Track &t = g_tr[ti];
        if (t.finish_wait) {   // still sounding: the track holds
            bool sounding = false;
            for (const Channel &c : g_ch) sounding |= c.on && c.track == &t;
            if (sounding) { any = true; continue; }
            t.finish_wait = false;
        }
        if (t.wait > 0) --t.wait;
        if (t.wait <= 0 && !run_track(t, p, pi)) { stop_track(t); p.tracks[k] = -1; continue; }
        any = true;
    }
    // note lengths count in sequence ticks -- from the tick after a note starts: counted in the tick
    // it started, a one-tick note (the title theme's drums, every hit) was released before its
    // attack had run once and so released from silence: never heard
    for (Channel &c : g_ch)
        if (c.on && c.player == pi && c.length > 0 && !c.fresh && --c.length == 0) release(c);
    ++p.ticks;
    if (!any) {                                               // every track ended: done once silent
        p.ntracks = 0;
        bool sounding = false;
        for (Channel &c : g_ch) sounding |= c.on && c.player == pi;
        if (!sounding) p.on = false;
    }
}

// ---- the driver tick: sequences, envelopes, volume, pitch, pan ---------------------------------
double timer_rate(double base_rate, int pitch) {   // pitch in 1/64 semitones
    return base_rate * std::pow(2.0, pitch / 768.0);
}

// The SDK's LFO: a 128-step sine from a quarter table, the counter's high
// byte the phase, stepped by speed << 6 per driver tick after the delay; the
// value is sin x depth x range.
int sin_idx(int x) {
    static const int8_t q[33] = {0, 6, 12, 19, 25, 31, 37, 43, 49, 54, 60, 65, 71, 76, 81, 85, 90,
                                 94, 98, 102, 106, 109, 112, 115, 117, 120, 122, 123, 125, 126, 126, 127, 127};
    x &= 127;
    if (x < 32) return q[x];
    if (x < 64) return q[64 - x];
    if (x < 96) return -q[x - 64];
    return -q[128 - x];
}
int lfo(Channel &c, const Track &t) {
    if (c.lfo_delay_count < t.mod_delay) { ++c.lfo_delay_count; return 0; }
    uint32_t hi = (static_cast<uint32_t>(c.lfo_counter) + (t.mod_speed << 6)) >> 8;
    while (hi >= 128) hi -= 128;
    c.lfo_counter = static_cast<uint16_t>(((c.lfo_counter + (t.mod_speed << 6)) & 0xFF) | (hi << 8));
    if (!t.mod_depth) return 0;
    return sin_idx(c.lfo_counter >> 8) * t.mod_depth * t.mod_range;
}

void driver_tick() {
    for (int i = 0; i < kPlayers; ++i) {
        Player &p = g_pl[i];
        if (!p.on || p.paused) continue;
        p.tempo_counter += p.tempo * p.tempo_ratio / 256;
        while (p.tempo_counter >= 240 && p.on) {
            p.tempo_counter -= 240;
            seq_tick(i);
        }
    }
    for (Channel &c : g_ch) {
        if (!c.on) continue;
        if (c.raw) {                                          // fixed volume, divider and pan
            static const float div[4] = {1.0f, 0.5f, 0.25f, 0.0625f};
            const float amp = c.raw_vol / 127.0f * div[c.raw_shift & 3];
            c.gain_l = amp * (128 - c.raw_pan) / 128.0f;
            c.gain_r = amp * c.raw_pan / 128.0f;
            continue;
        }
        c.fresh = false;
        // envelope
        switch (c.stage) {
        case 0:
            c.env = (static_cast<int>(c.att) * c.env) >> 8;
            if (c.env >= -128 || c.att == 0) { c.env = 0; c.stage = 1; }
            break;
        case 1:
            c.env -= c.dec;
            if (c.env <= c.sus) { c.env = c.sus; c.stage = 2; }
            break;
        case 2: break;
        case 3:
            c.env -= c.rel;
            if (c.env <= kEnvMin) { kill(c); continue; }
            break;
        }
        const Player *p = c.player >= 0 ? &g_pl[c.player] : nullptr;
        const Track *t = c.track;
        if (p && p->paused) { c.gain_l = c.gain_r = 0; continue; }
        int db = db_square(c.velocity) + (c.env >> 7);
        int pitch = (c.key - c.orig_key) * 64;
        int pan = c.inst_pan;
        if (t) {
            db += db_square(t->vol) + db_square(t->expr) + t->ext_fader;
            pitch += t->bend * t->bend_range * 64 / 128 + t->ext_pitch;
            pan += t->pan + t->ext_pan;
            const int64_t l = lfo(c, *t);                   // the SDK's scaling
            if (t->mod_type == 0) pitch += static_cast<int>((l * 64) >> 14);
            else if (t->mod_type == 1) { if (db > kSilentDb) db += static_cast<int>((l * 60) >> 14); }
            else pan += static_cast<int>((l * 64) >> 14);
        }
        if (p) db += db_square(p->vol) + p->ext_fader;
        {   // GAME_SOUND_DBTRACE="player:track" (debugging): a note's loudness terms, on its first ticks
            static int dp = -2, dt = -2;
            if (dp == -2) { dp = dt = -1; if (const char *m = std::getenv("GAME_SOUND_DBTRACE")) std::sscanf(m, "%d:%d", &dp, &dt); }
            if (t && c.player == dp && static_cast<int>(t - g_tr) % 16 == dt && c.stage <= 1)
                std::fprintf(stderr, "snd7 db %.2fs: vel %d env %d trackvol %d expr %d trackfader %d playervol %d playerfader %d -> db %d stage %d\n", g_now / kRate,
                             c.velocity, c.env >> 7, t->vol, t->expr, t->ext_fader, p ? p->vol : -1, p ? p->ext_fader : 0, db, c.stage);
        }
        if (c.sweep_len > 0 && c.sweep_t < c.sweep_len) {
            pitch += c.sweep * (c.sweep_len - c.sweep_t) / c.sweep_len;
            ++c.sweep_t;
        }
        pan = std::min(std::max(pan, 0), 127);
        const float amp = db <= kSilentDb ? 0.0f : static_cast<float>(std::pow(10.0, db / 200.0));
        c.gain_l = amp * (128 - pan) / 128.0f;
        c.gain_r = amp * pan / 128.0f;
        c.peak = std::max(c.peak, amp);
        if (c.type == 1) {
            c.step = timer_rate(c.base_rate, pitch) / kRate;
            // Tiny-Huge Island (Enhanced): the giant island's things sound big -- slower, deeper --
            // the tiny one's light and quick; player one keeps his own voice
            if (g_quality > 0 && g_world_pitch != 1.0f && positioned(c.player) && g_place[c.player].kind != 1) c.step *= g_world_pitch;
        }
        else {
            const double hz = 440.0 * std::pow(2.0, (c.key - 69) / 12.0 + (pitch - (c.key - c.orig_key) * 64) / 768.0);
            c.step = (c.type == 2 ? hz * 8.0 : hz * 32.0) / kRate;   // 8 steps per PSG period
        }
    }
    publish_status();
}

// ---- the mixer ----------------------------------------------------------------------------------
const int kAdpcmIndex[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
const int16_t kAdpcmStep[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
    4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
    22385, 24623, 27086, 29794, 32767};

int16_t adpcm_next(Channel &c) {
    if (c.adpcm_at == c.loop_start && c.loop && !c.adpcm_loop_saved) {
        c.adpcm_loop_pred = c.adpcm_pred;
        c.adpcm_loop_index = c.adpcm_index;
        c.adpcm_loop_saved = true;
    }
    const uint8_t b = rd8(c.data + 4 + c.adpcm_at / 2);
    const int nib = (c.adpcm_at & 1) ? (b >> 4) : (b & 0xF);
    const int step = kAdpcmStep[c.adpcm_index];
    int diff = step >> 3;
    if (nib & 1) diff += step >> 2;
    if (nib & 2) diff += step >> 1;
    if (nib & 4) diff += step;
    c.adpcm_pred += (nib & 8) ? -diff : diff;
    c.adpcm_pred = std::min(std::max(c.adpcm_pred, -32767), 32767);
    c.adpcm_index = std::min(std::max(c.adpcm_index + kAdpcmIndex[nib & 7], 0), 88);
    ++c.adpcm_at;
    return static_cast<int16_t>(c.adpcm_pred);
}

// ---- the enhanced voices: band-limited playback --------------------------------------------------
// A Kaiser-windowed sinc, 8 zero crossings each side, tabled at 1/512; read with its cutoff at the
// voice's own Nyquist or the mix's, whichever is lower (a sample pitched up is filtered before it is
// thinned out, so it doesn't alias), at most 32 taps each side.
constexpr int kZ = 8, kKRes = 512;
const float *sinc_table() {
    static float t[kZ * kKRes + 2];
    static bool made = false;
    if (!made) {
        auto i0 = [](double x) {   // the modified Bessel function of the first kind, order 0
            double s = 1, term = 1;
            for (int k = 1; k < 30; ++k) { term *= (x / (2 * k)) * (x / (2 * k)); s += term; }
            return s;
        };
        const double beta = 8.0, norm = i0(beta);
        for (int i = 0; i <= kZ * kKRes + 1; ++i) {
            const double x = static_cast<double>(i) / kKRes;
            const double sinc = x == 0 ? 1.0 : std::sin(M_PI * x) / (M_PI * x);
            const double r = x / kZ;
            t[i] = r >= 1 ? 0.0f : static_cast<float>(sinc * i0(beta * std::sqrt(1 - r * r)) / norm);
        }
        made = true;
    }
    return t;
}
inline float kernel(const float *t, float x) {
    x = std::fabs(x) * kKRes;
    const int i = static_cast<int>(x);
    if (i >= kZ * kKRes) return 0.0f;
    const float f = x - i;
    return t[i] + (t[i + 1] - t[i]) * f;
}
// A voice's wave whole, once (Enhanced): decoded (ADPCM: the loop comes out the same every time
// round -- the decoder takes up the state it had at the loop's start; PCM8 as 16-bit), so a voice can
// read it anywhere, and -- for the game's instruments, not the ARM9's own rings -- restored, gently:
// the samples are lo-fi on purpose and stay so; only two faults are mended where a wave has them:
//  - a loop whose end does not run on into its start (a click every time round, a buzz on a held
//    note): its last few samples crossfaded into the ones before the loop's start, so the end runs
//    on smoothly (only where the jump stands well out of the wave's own movement)
//  - a wave that starts hard away from silence (a click at every note): its first 4 samples eased in
// Keyed by where the wave is, its kind and a hash of its bytes (the heap is reused for other waves).
struct Decoded { uint64_t hash; std::shared_ptr<const std::vector<int16_t>> s; };
std::unordered_map<uint64_t, Decoded> g_decoded;
size_t g_decoded_bytes;
uint32_t g_seams_mended, g_starts_eased, g_hiss_cleaned;   // (SM64DS_RESTORE_TRACE)
// An 8-bit wave's hiss lowered: its quantisation noise has a known level (a step of 1/128 full
// scale, white), so a short-time spectrum (256 points, Hann, hop 64) is turned down only where a
// bin holds little more than that noise -- a Wiener-style gain, never below -20 dB, eased across
// frames (no "musical" twitter) -- and put back together. The body of a sound stands far above the
// noise and passes unchanged; what is lowered is the hiss in quiet tails and fades. A looping wave
// is read on past its end into its loop, so the loop's end stays smooth.
void fft256(float *re, float *im, bool inverse) {
    constexpr int n = 256;
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
    }
    for (int len = 2; len <= n; len <<= 1) {
        const double ang = 2 * M_PI / len * (inverse ? 1 : -1);
        const float wr = static_cast<float>(std::cos(ang)), wi = static_cast<float>(std::sin(ang));
        for (int i = 0; i < n; i += len) {
            float cr = 1, ci = 0;
            for (int k = 0; k < len / 2; ++k) {
                const int a = i + k, b = a + len / 2;
                const float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr; im[a] += ti;
                const float nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
}
// noise_var: each sample's quantisation noise (variance, 16-bit units): an 8-bit wave's is fixed,
// an ADPCM wave's follows the decoder's step (its codes are odd eighths of the step, a quarter-step
// apart: the error uniform over that, (step/4)^2/12); over: how hard (ADPCM's noise follows the
// signal, so it is treated more gently)
void dehiss(std::vector<int16_t> &x, const std::vector<float> &noise_var, uint32_t ls, uint32_t end, bool loop, float over) {
    static const bool off = std::getenv("SM64DS_NO_DEHISS") != nullptr;   // debugging
    if (off || end < 256) return;
    constexpr int N = 256, hop = 64, bins = N / 2 + 1;
    float win[N];
    double wsum2 = 0;
    for (int i = 0; i < N; ++i) { win[i] = 0.5f - 0.5f * static_cast<float>(std::cos(2 * M_PI * i / N)); wsum2 += win[i] * win[i]; }
    auto noise_at = [&](int64_t i) -> float {   // (as in_at: on into the loop)
        if (i < 0) return noise_var[0];
        if (i >= static_cast<int64_t>(end)) {
            if (!loop || end <= ls) return noise_var[end - 1];
            i = ls + (i - end) % (end - ls);
        }
        return noise_var[i];
    };
    const int64_t total = end, padded = total + N;
    auto in_at = [&](int64_t i) -> float {   // the wave as it plays: on into the loop past its end
        if (i < 0) return 0;
        if (i >= total) {
            if (!loop || end <= ls) return 0;
            i = ls + (i - total) % (end - ls);
        }
        return x[i];
    };
    std::vector<float> out(padded + N, 0.0f), norm(padded + N, 0.0f);
    std::vector<float> gain_prev(bins, 1.0f);
    float re[N], im[N];
    for (int64_t f = -N; f < padded; f += hop) {
        double nv = 0;
        for (int i = 0; i < N; i += 8) nv += noise_at(f + i);
        const float noise = static_cast<float>(nv / (N / 8) * wsum2);   // the frame's noise in a bin
        for (int i = 0; i < N; ++i) { re[i] = in_at(f + i) * win[i]; im[i] = 0; }
        fft256(re, im, false);
        for (int k = 0; k < bins; ++k) {
            const float p = re[k] * re[k] + im[k] * im[k];
            float g = p > 0 ? std::max(0.1f, 1.0f - over * noise / p) : 0.1f;
            g = std::max(g, gain_prev[k] * 0.6f);   // (eased: a gain may fall only so fast a frame)
            gain_prev[k] = g;
            re[k] *= g; im[k] *= g;
            if (k > 0 && k < N / 2) { re[N - k] = re[k]; im[N - k] = -im[k]; }
        }
        fft256(re, im, true);
        for (int i = 0; i < N; ++i) {
            const int64_t at = f + i;
            if (at < 0 || at >= padded) continue;
            out[at] += re[i] / N * win[i];
            norm[at] += win[i] * win[i];
        }
    }
    for (int64_t i = 0; i < total; ++i)
        if (norm[i] > 1e-6f) x[i] = static_cast<int16_t>(std::clamp(std::lround(out[i] / norm[i]), -32768L, 32767L));
    ++g_hiss_cleaned;
}
void restore_wave(std::vector<int16_t> &x, uint32_t ls, uint32_t end, bool loop) {
    static const bool off = std::getenv("SM64DS_NO_RESTORE") != nullptr;   // debugging
    if (off || end < 8) return;
    if (std::abs(x[0]) > 3277) {
        for (int j = 0; j < 4; ++j) x[j] = static_cast<int16_t>(x[j] * (j + 1) / 5);
        ++g_starts_eased;
    }
    if (!loop || end - ls < 16) return;
    const uint32_t K = std::min<uint32_t>(std::min<uint32_t>(64, ls), (end - ls) / 4);
    if (K < 4) return;
    double typical = 0;
    int nt = 0;
    for (uint32_t i = ls + 1; i < end; i += std::max<uint32_t>(1, (end - ls) / 256)) { typical += std::abs(x[i] - x[i - 1]); ++nt; }
    typical /= std::max(nt, 1);
    const int pred = 2 * x[end - 1] - x[end - 2];
    const double jump = std::abs(x[ls] - pred);
    if (jump <= 4 * typical + 1 || jump <= 328) return;
    for (uint32_t j = 0; j < K; ++j) {
        const float w = static_cast<float>(j + 1) / K;
        x[end - K + j] = static_cast<int16_t>(std::lround(x[end - K + j] * (1 - w) + x[ls - K + j] * w));
    }
    ++g_seams_mended;
}
const int16_t *wave_prepared(Channel &c) {
    if (c.decoded) return c.decoded->data();
    const bool restore = !c.raw;
    uint64_t h = 1469598103934665603ull ^ (static_cast<uint64_t>(c.format) << 40) ^ (static_cast<uint64_t>(c.loop_start) << 8) ^ (c.loop ? 1u : 0u) ^ (restore ? 2u : 0u);
    const uint32_t bytes = c.format == 0 ? c.end : c.format == 1 ? c.end * 2 : 4 + c.end / 2;
    const uint32_t nbytes = std::min<uint32_t>(bytes, 4096);
    for (uint32_t i = 0; i < nbytes; ++i) h = (h ^ rd8(c.data + i)) * 1099511628211ull;
    const uint64_t key = (static_cast<uint64_t>(c.data) << 32 | c.end) ^ (static_cast<uint64_t>(c.format) << 62) ^ (restore ? 1ull << 61 : 0);
    auto it = g_decoded.find(key);
    if (it != g_decoded.end() && it->second.hash == h) { c.decoded = it->second.s; return c.decoded->data(); }
    if (g_decoded_bytes > (48u << 20)) { g_decoded.clear(); g_decoded_bytes = 0; }   // (playing voices keep theirs)
    auto buf = std::make_shared<std::vector<int16_t>>(c.end + 1);
    std::vector<float> nvar;   // each sample's quantisation noise (the hiss cleaner's floor)
    if (restore) nvar.assign(c.end + 1, c.format == 0 ? 256.0f * 256.0f / 12.0f : 0.0f);
    if (c.format == 0) {
        for (uint32_t at = 0; at < c.end; ++at) (*buf)[at] = static_cast<int16_t>(static_cast<int8_t>(rd8(c.data + at)) * 256);
    } else if (c.format == 1) {
        for (uint32_t at = 0; at < c.end; ++at) (*buf)[at] = static_cast<int16_t>(rd16(c.data + at * 2));
    } else {
        int pred = static_cast<int16_t>(rd16(c.data)), index = std::min<int>(rd8(c.data + 2), 88);
        for (uint32_t at = 0; at < c.end; ++at) {
            const uint8_t b = rd8(c.data + 4 + at / 2);
            const int nib = (at & 1) ? (b >> 4) : (b & 0xF);
            const int step = kAdpcmStep[index];
            int diff = step >> 3;
            if (nib & 1) diff += step >> 2;
            if (nib & 2) diff += step >> 1;
            if (nib & 4) diff += step;
            pred += (nib & 8) ? -diff : diff;
            pred = std::min(std::max(pred, -32767), 32767);
            if (restore) nvar[at] = (step / 4.0f) * (step / 4.0f) / 12.0f;
            index = std::min(std::max(index + kAdpcmIndex[nib & 7], 0), 88);
            (*buf)[at] = static_cast<int16_t>(pred);
        }
    }
    if (restore && c.format != 1 && c.end >= 256) dehiss(*buf, nvar, c.loop_start, c.end, c.loop, c.format == 0 ? 2.0f : 1.2f);
    if (restore) restore_wave(*buf, c.loop_start, c.end, c.loop);
    static const bool trace = std::getenv("SM64DS_RESTORE_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "snd7 wave %08x fmt %d len %u loop %d@%u: seams mended %u, starts eased %u, 8-bit waves cleaned %u (all waves so far)\n",
                            c.data, c.format, c.end, c.loop ? 1 : 0, c.loop_start, g_seams_mended, g_starts_eased, g_hiss_cleaned);
    g_decoded_bytes += buf->size() * 2;
    g_decoded[key] = Decoded{h, buf};
    c.decoded = buf;
    return c.decoded->data();
}
// a PSG square's edges smoothed (PolyBLEP): the correction for a unit step at phase t (0..1), dt a sample
inline float blep(float t, float dt) {
    if (t < dt) { const float x = t / dt; return x + x - x * x - 1; }
    if (t > 1 - dt) { const float x = (t - 1) / dt; return x * x + x + x + 1; }
    return 0;
}

float sample(Channel &c) {
    if (c.type == 2) {                                         // PSG square, duty (n+1)/8
        const int s = static_cast<int>(c.phase) & 7;
        const float t = static_cast<float>(c.phase / 8), dt = static_cast<float>(c.step / 8);
        c.phase += c.step;
        if (c.phase >= 8) c.phase -= 8 * std::floor(c.phase / 8);
        float v = s <= c.duty ? 0.5f : -0.5f;
        if (g_quality > 0 && c.duty < 7 && dt < 0.5f) {      // rising at 0, falling at (duty+1)/8
            const float fall = t - (c.duty + 1) / 8.0f;
            v += 0.5f * blep(t, dt) - 0.5f * blep(fall < 0 ? fall + 1 : fall, dt);
        }
        return v;
    }
    if (c.type == 3) {                                         // noise: the 15-bit LFSR
        c.phase += c.step;
        while (c.phase >= 1) {
            c.phase -= 1;
            const bool out = c.lfsr & 1;
            c.lfsr >>= 1;
            if (out) c.lfsr ^= 0x6000;
        }
        return (c.lfsr & 1) ? -0.5f : 0.5f;
    }
    // PCM: advance whole samples, nearest-neighbour as the hardware does
    const uint32_t ip = static_cast<uint32_t>(c.pos);
    if (ip >= c.end) {
        if (!c.loop || c.end <= c.loop_start) { kill(c); return 0; }
        const double over = c.pos - c.end;
        c.pos = c.loop_start + std::fmod(over, static_cast<double>(c.end - c.loop_start));
        c.wrapped = true;
        if (c.format == 2) {
            c.adpcm_at = c.loop_start;
            if (c.adpcm_loop_saved) { c.adpcm_pred = c.adpcm_loop_pred; c.adpcm_index = c.adpcm_loop_index; }
        }
        return sample(c);
    }
    float v;
    if (g_quality > 0) {                                       // band-limited
        // (the ARM9's own rings -- the capture effect's playback -- change as they play: read live)
        const int16_t *dec = !c.raw || c.format == 2 ? wave_prepared(c) : nullptr;
        const int64_t end = c.end, ls = c.loop_start, len = end - ls;
        const bool looped = c.loop && len > 0;
        auto at = [&](int64_t i) -> float {
            if (i >= end) {
                if (!looped) return 0.0f;
                i = ls + (i - end) % len;
            } else if (i < ls && c.wrapped && looped) {        // behind the loop's start, once round: its end
                i = end - 1 - (ls - 1 - i) % len;
            } else if (i < 0) {
                return 0.0f;
            }
            if (dec) return dec[i] / 32768.0f;
            return c.format == 0 ? static_cast<int8_t>(rd8(c.data + static_cast<uint32_t>(i))) / 128.0f
                                 : static_cast<int16_t>(rd16(c.data + static_cast<uint32_t>(i) * 2)) / 32768.0f;
        };
        static const float *kt = sinc_table();
        const float fr = static_cast<float>(c.pos - ip);
        const float fc = std::max(0.25f, c.step > 1 ? static_cast<float>(1.0 / c.step) : 1.0f);
        const int half = static_cast<int>(std::ceil(kZ / fc));
        float acc = 0;
        for (int k = 1 - half; k <= half; ++k) acc += at(static_cast<int64_t>(ip) + k) * kernel(kt, (k - fr) * fc);
        v = acc * fc;
    } else if (c.format == 2) {                                // ADPCM: decoded in order, one ahead
        while (c.adpcm_at < ip + 2 && c.adpcm_at < c.end) { c.prev = c.cur; c.cur = adpcm_next(c); }
        const bool ahead = c.adpcm_at >= ip + 2;               // prev = sample ip, cur = ip + 1
        const float s0 = ahead ? c.prev : c.cur, s1 = c.cur;
        const float f = g_nearest ? 0.0f : static_cast<float>(c.pos - ip);
        v = (s0 + (s1 - s0) * f) / 32768.0f;
    } else {
        auto at = [&](int64_t i) -> float {                    // sample i, wrapping into the loop
            if (i < 0) i = 0;
            if (i >= static_cast<int64_t>(c.end)) {
                if (!c.loop || c.end <= c.loop_start) return 0.0f;
                i = c.loop_start + (i - c.end) % (c.end - c.loop_start);
            }
            return c.format == 0 ? static_cast<int8_t>(rd8(c.data + static_cast<uint32_t>(i))) / 128.0f
                                 : static_cast<int16_t>(rd16(c.data + static_cast<uint32_t>(i) * 2)) / 32768.0f;
        };
        if (g_nearest) v = at(ip);
        else {                                                 // Catmull-Rom between ip and ip+1
            const float t = static_cast<float>(c.pos - ip);
            const float p0 = at(static_cast<int64_t>(ip) - 1), p1 = at(ip), p2 = at(ip + 1), p3 = at(ip + 2);
            v = p1 + 0.5f * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
        }
    }
    c.pos += c.step;
    return v;
}

double g_tick_acc;
int16_t g_out[2 * 4096];
float g_outf[10 * 4096];  // the enhanced mix: per frame the music's four buses (left, right), then the effects
float g_outp[kPlayers][4096];   // the positioned effects, one mono stream a player (zeroed by take_positioned)
uint16_t g_pactive;             // the players with a positioned voice since the last take
// the enhanced mixer's own per-voice state (kept apart: a voice's Channel is reset each note)
// bus: the music's by instrument kind (0 lead, 1 pad, 2 bass, 3 percussion), 4 the effects
// The top end a low-rate sample never had, given back a little (the music's PCM voices, Enhanced):
// a note whose wave, at its pitch, stops below ~15 kHz gets a faint octave of its own top band
// above where it stops -- its top band high-passed, rectified (an octave up), high-passed again at
// the wave's own limit so only new content is added -- a few dB under the band it comes from.
struct Hp2 {   // an RBJ high-pass, Q 0.707
    float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void set(float hz) {
        const float w = 6.2831853f * std::min(hz, 15000.0f) / kRate, c = std::cos(w), al = std::sin(w) / (2 * 0.7071f), a0 = 1 + al;
        b0 = (1 + c) / 2 / a0; b1 = -(1 + c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    float run(float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
};
struct Voice {
    uint32_t serial = 0; float gl = 0, gr = 0, last_l = 0, last_r = 0; int bus = 4;
    float ext_step = 0;   // the step the top-end filters were set for (0: none)
    float soft = 0;       // a sound effect's softness (the DS's held-sample dulling)
    Hp2 ext_a, ext_b;
};
constexpr int kBuses = 5;
Voice g_voice[kChannels];
float g_tail[5][2];       // voices cut off, fading out, by bus
constexpr float kEase = 0.03f;      // a volume change eased over ~1 ms (32768 Hz)
constexpr float kTailFade = 0.97f;  // a cut-off voice gone in ~1 ms
uint32_t g_out_n;   // stereo frames waiting for the host

}  // namespace

// ---- the command interface -----------------------------------------------------------------------
void command(int32_t id, const uint32_t *arg) {
    static const bool trace = std::getenv("GAME_SOUND_TRACE") != nullptr;   // debugging: every command
    if (trace) std::fprintf(stderr, "snd7 %.2fs cmd %02x %08x %08x %08x %08x\n", g_now / kRate, id, arg[0], arg[1], arg[2], arg[3]);
    switch (id) {
    case 0x00: {                                               // START_SEQ: player, base, offset, bank
        const int pi = static_cast<int>(arg[0] & 15);
        stop_player(pi, true);
        Player &p = g_pl[pi];
        p = Player();
        g_place[pi].start = g_frame_no;
        for (int &t : p.tracks) t = -1;
        p.on = true;
        p.bank = arg[3];
        uint32_t pc = arg[1] + arg[2];
        uint32_t base = arg[1];
        if (g_swap_n && std::count(g_swap_fp, g_swap_fp + g_swap_n, song_fingerprint(pc))) {   // a new song in this one's place (set_song_swap)
            base = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_swap_seq)) + (g_swap_seq[0x18] | g_swap_seq[0x19] << 8);
            pc = base;
            p.bank = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_swap_bank));
            if (std::getenv("GAME_SOUND_TRACE")) std::fprintf(stderr, "snd7: song swapped on player %d\n", pi);
        }
        if (std::getenv("GAME_SOUND_STATS")) {   // debugging: the sequence's first bytes (0xFE: the track mask)
            std::fprintf(stderr, "snd7 start player %d at %08x:", pi, pc);
            for (int k = 0; k < 48; ++k) std::fprintf(stderr, " %02x", rd8(pc + k));
            std::fprintf(stderr, "\n");
        }
        if (rd8(pc) == 0xFE) pc += 3;                          // the track-allocation header
        start_track(p, pi, 0, base, pc);
        publish_status();
        break;
    }
    case 0x01: stop_player(static_cast<int>(arg[0] & 15), false); publish_status(); break;   // STOP_SEQ
    case 0x02: g_pl[arg[0] & 15].paused = arg[1] != 0; break;                                // PAUSE_SEQ
    case 0x03: {                                               // PLAYER_PARAM: player, offset, data, size
        Player &p = g_pl[arg[0] & 15];
        if (std::getenv("GAME_SOUND_PTRACE")) std::fprintf(stderr, "snd7 playerparam player %u off %02x data %08x size %u\n", arg[0] & 15, arg[1], arg[2], arg[3]);
        if (arg[1] == 0x04) p.prio = static_cast<int>(arg[2] & 0xFF);
        else if (arg[1] == 0x06) p.ext_fader = static_cast<int16_t>(arg[2]);
        else if (arg[1] == 0x1a) p.tempo_ratio = static_cast<int>(arg[2] & 0xFFFF);
        break;
    }
    case 0x04: {                                               // TRACK_PARAM: player|size<<24, mask, offset, data
        Player &p = g_pl[arg[0] & 15];
        if (std::getenv("GAME_SOUND_PTRACE")) std::fprintf(stderr, "snd7 trackparam player %u size %u mask %04x off %02x data %08x\n", arg[0] & 15, arg[0] >> 24, arg[1], arg[2], arg[3]);
        for (int k = 0; k < p.ntracks; ++k) {
            if (!(arg[1] & (1u << k)) || p.tracks[k] < 0) continue;
            Track &t = g_tr[p.tracks[k]];
            switch (arg[2]) {
            case 0x09: t.ext_pan = static_cast<int8_t>(arg[3]); break;
            case 0x0a: t.ext_fader = static_cast<int16_t>(arg[3]); break;
            case 0x0c: t.ext_pitch = static_cast<int16_t>(arg[3]); break;
            case 0x19: t.mod_speed = static_cast<int>(arg[3] & 0xFF); break;
            case 0x1a: t.mod_depth = static_cast<int>(arg[3] & 0xFF); break;
            }
        }
        break;
    }
    case 0x05: {                                               // MUTE_TRACK: player, mask, flag
        Player &p = g_pl[arg[0] & 15];
        for (int k = 0; k < p.ntracks; ++k)
            if ((arg[1] & (1u << k)) && p.tracks[k] >= 0) g_tr[p.tracks[k]].muted = arg[2] != 0;
        break;
    }
    case 0x0b: {                                               // SETUP_CHANNEL_PCM
        Channel &c = g_ch[arg[0] & 15];
        kill(c);
        c = Channel();
        const uint32_t timer = arg[0] >> 16, len = arg[2] & 0x3FFFFF, ls = arg[3] & 0xFFFF;
        c.raw = true;
        c.running = false;
        c.type = 1;
        c.format = (arg[3] >> 24) & 3;
        c.loop = ((arg[3] >> 26) & 3) == 1;
        c.raw_pan = (arg[3] >> 16) & 127;
        c.raw_vol = (arg[2] >> 24) & 127;
        c.raw_shift = (arg[2] >> 22) & 3;
        c.data = arg[1];
        const uint32_t per_word = c.format == 0 ? 4 : c.format == 1 ? 2 : 8;
        c.loop_start = ls * per_word;
        c.end = (ls + len) * per_word;
        if (c.format == 2) {                                   // ADPCM: a 4-byte header first
            c.adpcm_pred = static_cast<int16_t>(rd16(c.data));
            c.adpcm_index = std::min<int>(rd8(c.data + 2), 88);
            c.loop_start = ls ? (ls * 4 - 4) * 2 : 0;
            c.end = (ls + len) * 4 > 4 ? ((ls + len) * 4 - 4) * 2 : 0;
        }
        c.step = timer ? 16756991.0 / timer / kRate : 1.0;
        c.on = true;
        c.serial = ++g_serial;
        break;
    }
    case 0x0e: {                                               // SETUP_CAPTURE: buffer, words, flags
        Capture &k = g_cap[arg[2] >> 31];
        k = Capture();
        k.set = true;
        k.buf = arg[0];
        k.pcm8 = (arg[2] >> 30) & 1;
        k.len = arg[1] * (k.pcm8 ? 4 : 2);
        k.loop = (arg[2] >> 29) & 1;
        k.from_channel = (arg[2] >> 28) & 1;
        break;
    }
    case 0x0f: {                                               // SETUP_ALARM: no, tick, period, id
        Alarm &a = g_alarm[arg[0] & 7];
        a.set = true;
        a.running = false;
        a.next = arg[1] * kAlarmUnit;                          // relative until started
        a.period = arg[2] * kAlarmUnit;
        a.id = arg[3] & 0xFF;
        break;
    }
    case 0x09: case 0x0a: {                                    // START_TIMER / STOP_TIMER: channels, captures, alarms
        const bool start = id == 0x09;
        for (int i = 0; i < kHwChannels; ++i)
            if (arg[0] & (1u << i)) {
                if (start) { g_ch[i].running = true; g_ch[i].pos = 0; }
                else if (g_ch[i].raw) kill(g_ch[i]);
            }
        for (int i = 0; i < 2; ++i)
            if (arg[1] & (1u << i)) { g_cap[i].running = start && g_cap[i].set; g_cap[i].pos = 0; }
        for (int i = 0; i < 8; ++i)
            if (arg[2] & (1u << i)) {
                Alarm &a = g_alarm[i];
                if (start && a.set && !a.running) { a.running = true; a.next += g_now; }
                else if (!start) a.running = a.set = false;
            }
        break;
    }
    case 0x11: {                                               // CHANNEL_VOLUME: mask, volume, shift
        for (int i = 0; i < kHwChannels; ++i)
            if ((arg[0] & (1u << i)) && g_ch[i].raw) {
                g_ch[i].raw_vol = static_cast<int>(arg[1] & 127);
                g_ch[i].raw_shift = static_cast<int>(arg[2] & 3);
            }
        break;
    }
    case 0x15:                                                 // OUTPUT_SELECTOR: left, right, ch1, ch3
        g_sel_l = static_cast<int>(arg[0] & 3);
        g_sel_r = static_cast<int>(arg[1] & 3);
        g_ch1_unmixed = arg[2] & 1;
        g_ch3_unmixed = arg[3] & 1;
        break;
    case 0x16: g_locked |= static_cast<uint16_t>(arg[0]); break;   // LOCK_CHANNEL
    case 0x17: g_locked &= static_cast<uint16_t>(~arg[0]); break;  // UNLOCK_CHANNEL
    case 0x19: g_shared = arg[0]; publish_status(); break;          // SET_SHARED_WORK
    default: break;   // surround decay, cache invalidation: nothing to do here
    }
}

void set_song_swap(const uint32_t *fingerprints, int n, const uint8_t *seq, const uint8_t *bank) {
    g_swap_n = seq && bank ? std::clamp(n, 0, 16) : 0;
    for (int i = 0; i < g_swap_n; ++i) g_swap_fp[i] = fingerprints[i];
    g_swap_seq = seq;
    g_swap_bank = bank;
}
uint32_t song_fingerprint(uint32_t at) {   // FNV-1a of a sequence's first 64 bytes
    uint32_t h = 0x811c9dc5u;
    for (uint32_t k = 0; k < 64; ++k) h = (h ^ rd8(at + k)) * 0x01000193u;
    return h;
}
void set_shared_work(uint32_t addr) { if (!g_shared) g_shared = addr; }
void set_alarm_sink(void (*sink)(uint32_t)) { g_alarm_sink = sink; }
void set_native(bool on) { g_native = on; }

// One game frame of audio (the DS runs at ~59.83 Hz): driver ticks at their
// own rate, 32768 Hz stereo out.
// ---- the host's mixer (Enhanced with the Mac's sound processing) ------------------------------------
// The voices are mixed by the host, on its own core (port/game/app/core/audio/voice_mix.cpp), from snapshots:
// every voice as it is at the frame's start and after each driver tick (what it plays, its pitch,
// volumes, kind, where its player is placed). The sequencing, the alarms, the channels' status and
// when a wave ends (the sequencer waits on that) stay here: a voice's place in its wave is advanced
// here too, without reading it. (SM64DS_GUEST_MIX=1: mixed here, as before.)
bool offloaded() {
    static const bool guest_mix = std::getenv("SM64DS_GUEST_MIX") != nullptr;
    return g_quality > 0 && g_native && !guest_mix;
}
MixFrame g_mixframe;
bool g_mix_taken = true;
uint16_t g_sounded;   // the players with a voice at any snapshot since the last take (positioned_players)
void snapshot(uint32_t at) {
    // (full -- frames rendered and not yet taken, a load: the last one is kept the newest, so the host
    // never plays on what has stopped)
    const uint32_t k = g_mixframe.nseg < MixFrame::kMaxSeg ? g_mixframe.nseg++ : MixFrame::kMaxSeg - 1;
    if (k == MixFrame::kMaxSeg - 1 && g_mixframe.nseg == MixFrame::kMaxSeg && g_mixframe.seg_at[k] > at) return;
    g_mixframe.seg_at[k] = at;
    uint16_t pm = 0;
    for (int p = 0; p < kPlayers; ++p) if (positioned(p)) pm |= static_cast<uint16_t>(1u << p);
    g_mixframe.positioned[k] = pm;
    for (int i = 0; i < kChannels; ++i) {
        const Channel &c = g_ch[i];
        if (c.on && c.player >= 0) g_sounded |= static_cast<uint16_t>(1u << (c.player & 15));
        VoiceSnap &v = g_mixframe.v[k][i];
        v.serial = c.serial; v.data = c.data; v.loop_start = c.loop_start; v.end = c.end;
        const bool muted = g_solo_on && (c.player < 0 || !((g_solo_mask >> (c.player & 15)) & 1));
        v.gain_l = c.gain_l; v.gain_r = c.gain_r; v.step = c.step;
        v.on = c.on && !muted; v.type = static_cast<uint8_t>(c.type); v.format = static_cast<uint8_t>(c.format); v.loop = c.loop;
        v.raw = c.raw; v.running = c.running; v.duty = static_cast<uint8_t>(c.duty); v.cat = static_cast<uint8_t>(c.cat);
        v.player = static_cast<int8_t>(c.player);
        v.music = c.raw || (c.player >= 0 && ((g_music_mask >> (c.player & 15)) & 1));
    }
}
// a voice's place in its wave, as sample() moves it (an end without a loop kills it, as there)
inline void advance(Channel &c) {
    if (c.type != 1) return;
    const uint32_t ip = static_cast<uint32_t>(c.pos);
    if (ip >= c.end) {
        if (!c.loop || c.end <= c.loop_start) { kill(c); return; }
        const double over = c.pos - c.end;
        c.pos = c.loop_start + std::fmod(over, static_cast<double>(c.end - c.loop_start));
        c.wrapped = true;
    }
    c.pos += c.step;
}
// ... m samples on: the same additions, one after the other, without a look at the wave's end where it is far off
void advance_by(Channel &c, int m) {
    if (c.type != 1) return;
    while (m > 0 && c.on) {
        const double room = c.step > 0 ? (static_cast<double>(c.end) - c.pos) / c.step - 2 : 0;
        int k = room >= m ? m : room > 0 ? static_cast<int>(room) : 0;
        m -= k;
        double pos = c.pos;
        const double step = c.step;
        for (; k > 0; --k) pos += step;
        c.pos = pos;
        for (int near_end = 4; near_end > 0 && m > 0 && c.on; --near_end, --m) advance(c);
    }
}
// m samples on for all that plays while the host mixes: the voices' places, the capture rings' time
void advance_all(int m) {
    bool clocked[kChannels] = {};
    for (int u = 0; u < 2; ++u) {
        Capture &k = g_cap[u];
        if (!k.running || !k.len) continue;
        Channel &clock = g_ch[u == 0 ? 1 : 3];   // (the two sample by sample: the voice may end on the way)
        clocked[u == 0 ? 1 : 3] = true;
        for (int i = 0; i < m; ++i) {
            if (clock.on && !(clock.raw && !clock.running)) advance(clock);
            if (!k.running) continue;
            k.pos += clock.raw && clock.step > 0 ? clock.step : 1.0;
            if (k.pos >= k.len) { if (k.loop) k.pos -= k.len; else k.running = false; }
        }
    }
    for (int k = 0; k < kChannels; ++k) {
        Channel &c = g_ch[k];
        if (!c.on || (c.raw && !c.running) || clocked[k]) continue;
        advance_by(c, m);
    }
    for (; m > 0 && g_out_n < 4096; --m) { g_out[g_out_n * 2] = g_out[g_out_n * 2 + 1] = 0; ++g_out_n; ++g_mixframe.frames; }
}

void render_frame() {
    ++g_frame_no;
    if (static const bool tr = std::getenv("SM64DS_PLAYER_TRACE") != nullptr; tr) {   // debugging: each player's voices
        int on[kPlayers] = {}, fx[kPlayers] = {};
        for (int k = 0; k < kChannels; ++k)
            if (g_ch[k].on && g_ch[k].player >= 0) { ++on[g_ch[k].player & 15]; if (!((g_music_mask >> (g_ch[k].player & 15)) & 1)) ++fx[g_ch[k].player & 15]; }
        std::fprintf(stderr, "players %d:", g_frame_no);
        for (int i = 0; i < kPlayers; ++i)
            if (on[i] || g_place[i].frame >= g_frame_no - 2)
                std::fprintf(stderr, " [%d on%d fx%d placed@%d start@%d kind%d pos%d]", i, on[i], fx[i], g_place[i].frame, g_place[i].start, g_place[i].kind, positioned(i) ? 1 : 0);
        std::fprintf(stderr, " native %d\n", g_native ? 1 : 0);
    }
    static double frac;
    frac += kRate / 59.8261;
    int n = static_cast<int>(frac);
    frac -= n;
    const double tick_every = kRate / kDriverHz;
    const bool off = offloaded();
    // (the snapshots gather until the host takes them, placed by the output's sample since its last take)
    if (off) { if (g_mix_taken) { g_mixframe.nseg = 0; g_mixframe.frames = 0; g_mix_taken = false; } snapshot(g_out_n); }
    int moved = 0;   // (mixed by the host: the samples up to here are behind the voices -- moved on together, before anything looks at them)
    double alarm_at = 0;
    bool looked = false;
    for (int i = 0; i < n; ++i) {
        g_tick_acc += 1.0;
        const bool tick = g_tick_acc >= tick_every;
        if (off && looked && !tick && g_now + 1.0 < alarm_at) { g_now += 1.0; continue; }
        if (off) { advance_all(i - moved); moved = i; }
        if (tick) { g_tick_acc -= tick_every; driver_tick(); if (off) snapshot(g_out_n); }
        g_now += 1.0;
        for (int a = 0; a < 8; ++a) {                          // alarms: wake the ARM9's handler
            Alarm &al = g_alarm[a];
            if (al.running && g_now >= al.next) {
                if (g_alarm_sink) g_alarm_sink(static_cast<uint32_t>(a) | (al.id << 8));
                al.next += al.period > 0 ? al.period : 1e18;
            }
        }
        if (off) {   // mixed by the host: only the places in the waves move here, and until the next tick or alarm together
            alarm_at = 1e300;
            for (const Alarm &al : g_alarm) if (al.running) alarm_at = std::min(alarm_at, al.next);
            looked = true;
            continue;
        }
        float l = 0, r = 0, c1l = 0, c1r = 0, c3l = 0, c3r = 0;
        float stem[5][2] = {};                                 // by bus (left, right)
        if (g_quality == 0) {
        for (int k = 0; k < kChannels; ++k) {
            Channel &c = g_ch[k];
            if (!c.on || (c.raw && !c.running) || (c.gain_l == 0 && c.gain_r == 0 && c.type != 1)) continue;
            const float s = sample(c);   // (a voice soloed out still plays on, unheard: it must reach its end)
            if (g_solo_on && (c.player < 0 || !((g_solo_mask >> (c.player & 15)) & 1))) continue;
            const float sl = s * c.gain_l, sr = s * c.gain_r;
            if (k == 1) { c1l = sl; c1r = sr; if (g_ch1_unmixed) continue; }
            if (k == 3) { c3l = sl; c3r = sr; if (g_ch3_unmixed) continue; }
            if (c.raw) { l += sl / 0.6f; r += sr / 0.6f; }      // already at mix level
            else { l += sl; r += sr; }
        }
        } else {
        for (int k = 0; k < kChannels; ++k) {
            Channel &c = g_ch[k];
            Voice &vs = g_voice[k];
            // a voice gone or replaced: what it last put out fades away (no click)
            if ((!c.on || c.serial != vs.serial) && (vs.last_l != 0 || vs.last_r != 0)) {
                g_tail[vs.bus][0] += vs.last_l;
                g_tail[vs.bus][1] += vs.last_r;
                vs.last_l = vs.last_r = 0;
            }
            if (!c.on) continue;
            if (g_solo_on && (c.player < 0 || !((g_solo_mask >> (c.player & 15)) & 1))) { sample(c); continue; }   // (unheard, still playing on)
            if (c.serial != vs.serial) {                       // a new voice: its volume eased in from nothing
                vs.serial = c.serial;
                vs.gl = vs.gr = 0;
                vs.ext_step = 0;
                vs.soft = 0;
                const bool music = c.raw || (c.player >= 0 && ((g_music_mask >> (c.player & 15)) & 1));
                vs.bus = !music ? 4 : c.raw ? 0 : c.cat;
            }
            if ((c.raw && !c.running) || (c.gain_l == 0 && c.gain_r == 0 && c.type != 1 && vs.gl == 0 && vs.gr == 0)) continue;
            float s = sample(c);
            static const bool no_ext = std::getenv("SM64DS_NO_TOPEND") != nullptr;   // debugging
            if (!no_ext && vs.bus <= 3 && vs.bus != 2 && c.type == 1 && !c.raw && c.step > 0.05 && c.step < 0.9) {
                if (std::fabs(c.step - vs.ext_step) > vs.ext_step * 0.02) {   // (a bend: the filters follow)
                    const float limit = static_cast<float>(c.step * kRate / 2);   // where the wave's content stops
                    if (vs.ext_step == 0) { vs.ext_a = Hp2(); vs.ext_b = Hp2(); }
                    vs.ext_a.set(limit * 0.55f);
                    vs.ext_b.set(limit * 1.05f);
                    vs.ext_step = static_cast<float>(c.step);
                }
                const float band = vs.ext_a.run(s);
                s += vs.ext_b.run(std::fabs(band)) * (g_quality == 2 ? 2.0f : 1.2f);
            }
            // a sound effect keeps the DS's softness: its nearest-sample playback dulled a wave's own top
            // end (a held sample's sinc response, ~-4 dB at its Nyquist); played flat, short clicks --
            // footsteps -- came out brighter and louder than the game's. A one-pole low-pass at the
            // wave's Nyquist (at its pitch) gives that back; the music keeps its clean top
            static const bool no_soft = std::getenv("SM64DS_NO_FX_SOFTNESS") != nullptr;   // debugging
            if (!no_soft && vs.bus == 4 && c.type == 1) {
                const float fc = std::min(static_cast<float>(c.step) * 16384.0f, 15000.0f);
                vs.soft += (s - vs.soft) * (1.0f - std::exp(-6.2831853f * fc / 32768.0f));
                s = vs.soft;
            }
            const float scale = c.raw ? 1 / 0.6f : 1.0f;       // (a raw channel is at mix level already)
            vs.gl += (c.gain_l * scale - vs.gl) * kEase;
            vs.gr += (c.gain_r * scale - vs.gr) * kEase;
            if (std::fabs(vs.gl) < 1e-6f && c.gain_l == 0) vs.gl = 0;
            if (std::fabs(vs.gr) < 1e-6f && c.gain_r == 0) vs.gr = 0;
            const float sl = s * vs.gl, sr = s * vs.gr;
            vs.last_l = c.on ? sl : 0;
            vs.last_r = c.on ? sr : 0;
            if (k == 1) { c1l = sl / scale; c1r = sr / scale; if (g_ch1_unmixed) continue; }
            if (k == 3) { c3l = sl / scale; c3r = sr / scale; if (g_ch3_unmixed) continue; }
            if (g_native && vs.bus == 4 && !c.raw && positioned(c.player)) {   // a positioned effect: its own stream, mono
                if (g_out_n < 4096) g_outp[c.player][g_out_n] += s * (vs.gl + vs.gr) * 0.7071f * 0.6f;
                g_pactive |= static_cast<uint16_t>(1u << c.player);
                continue;
            }
            stem[vs.bus][0] += sl;
            stem[vs.bus][1] += sr;
        }
        l = r = 0;
        for (int m = 0; m < kBuses; ++m) {
            for (int e = 0; e < 2; ++e) {
                stem[m][e] += g_tail[m][e];
                g_tail[m][e] *= kTailFade;
                if (std::fabs(g_tail[m][e]) < 1e-6f) g_tail[m][e] = 0;
            }
            l += stem[m][0];
            r += stem[m][1];
        }
        }
        l = std::max(-1.0f, std::min(1.0f, l * 0.6f));
        r = std::max(-1.0f, std::min(1.0f, r * 0.6f));
        for (int u = 0; u < 2; ++u) {                          // capture the mix into main RAM
            Capture &k = g_cap[u];
            if (!k.running || !k.len) continue;
            const uint32_t at = static_cast<uint32_t>(k.pos);
            const float v = u == 0 ? l : r;
            if (k.pcm8) *reinterpret_cast<int8_t *>(static_cast<uintptr_t>(k.buf + at)) = static_cast<int8_t>(v * 127);
            else *reinterpret_cast<int16_t *>(static_cast<uintptr_t>(k.buf + at * 2)) = static_cast<int16_t>(v * 32767);
            const Channel &clock = g_ch[u == 0 ? 1 : 3];
            k.pos += clock.raw && clock.step > 0 ? clock.step : 1.0;
            if (k.pos >= k.len) {
                if (k.loop) k.pos -= k.len;
                else k.running = false;
            }
        }
        auto pick = [](int sel, float mix, float a, float b) {
            return sel == 0 ? mix : sel == 1 ? a : sel == 2 ? b : a + b;
        };
        if (!g_native) {
            l = std::max(-1.0f, std::min(1.0f, pick(g_sel_l, l, c1l, c3l)));
            r = std::max(-1.0f, std::min(1.0f, pick(g_sel_r, r, c1r, c3r)));
        }
        if (g_out_n < 4096) {
            g_out[g_out_n * 2] = static_cast<int16_t>(l * 32767);
            g_out[g_out_n * 2 + 1] = static_cast<int16_t>(r * 32767);
            float *o = g_outf + g_out_n * 10;
            if (g_quality == 0 || (!g_native && (g_sel_l || g_sel_r))) {   // Original, or the DS's own effect: one mix
                std::memset(o, 0, 10 * sizeof(float));
                o[0] = l; o[1] = r;
            } else {
                for (int m = 0; m < kBuses; ++m) { o[m * 2] = stem[m][0] * 0.6f; o[m * 2 + 1] = stem[m][1] * 0.6f; }   // unclipped
            }
            ++g_out_n;
        }
    }
    if (off) advance_all(n - moved);
}

const int16_t *take(uint32_t *frames) {
    *frames = g_out_n;
    g_out_n = 0;
    return g_out;
}
const float *take_float() { return g_outf; }
const MixFrame *take_mixframe() {
    if (!offloaded() || g_mix_taken) return nullptr;
    g_mix_taken = true;
    return &g_mixframe;
}
uint16_t positioned_players() {   // (placed, and sounding at some time since the last take: a player stays placed after its sound ends)
    uint16_t sounding = g_sounded;
    g_sounded = 0;
    for (int k = 0; k < kChannels; ++k)
        if (g_ch[k].on && g_ch[k].player >= 0) sounding |= static_cast<uint16_t>(1u << (g_ch[k].player & 15));
    uint16_t m = 0;
    for (int p = 0; p < kPlayers; ++p) if (((sounding >> p) & 1) && positioned(p)) m |= static_cast<uint16_t>(1u << p);
    return m;
}
const float *take_positioned(uint16_t *active, float pos[16][3], int kind[16]) {
    *active = g_pactive;
    for (int i = 0; i < kPlayers; ++i) { pos[i][0] = g_place[i].x; pos[i][1] = g_place[i].y; pos[i][2] = g_place[i].z; kind[i] = g_place[i].kind; }
    return &g_outp[0][0];
}
void clear_positioned() {   // after the host has copied this frame's streams
    for (int i = 0; i < kPlayers; ++i)
        if ((g_pactive >> i) & 1) std::memset(g_outp[i], 0, sizeof g_outp[i]);
    g_pactive = 0;
}
void set_player_pos(int player, float x, float y, float z, int kind) {
    if (player < 0 || player >= kPlayers) return;
    Place &pl = g_place[player];
    pl.frame = g_frame_no;
    pl.x = x; pl.y = y; pl.z = z;
    pl.kind = kind;
}
void set_world_pitch(float k) { g_world_pitch = k; }
void set_quality(int q) {
    g_quality = std::min(std::max(q, 0), 2);
    g_nearest = g_quality == 0 || std::getenv("SM64DS_AUDIO_DS") != nullptr;
}
int quality() { return g_quality; }
void set_music_players(uint16_t mask) { g_music_mask = mask; }
void set_solo_players(uint16_t mask, bool on) { g_solo_mask = mask; g_solo_on = on; }

}  // namespace snd7

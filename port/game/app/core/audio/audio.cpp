// The app's own sound: the ring the game's
// sound goes through to the output, the stage's reverb choice, the ambient sound and bed, the room's reverb, the
// footsteps, the continuation, distance falloff, the per-instrument shelves, and each frame's mix (audio_frame, on
// the game's thread; audio_process, on the sound's own queue). Portable C++: the machine's side is plat:: (the
// output graph, sound files, folders, the FFT, threads). What the rest of the app uses: audio.h.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "core/audio/audio.h"
#include "core/game/guest.h"
#include "core/ds.h"
#include "core/app/options.h"
#include "core/audio/wav.h"
#include "platform/platform.h"
#include "core/game/game_calls.h"
#include "core/settings/settings.h"
#include "core/pack/addons.h"
#include "core/util/json.h"
#include "core/audio/voice_mix.h"
#include "core/audio/acoustics.h"

namespace sound {

// a sound's pan (0 left .. 1 right, as its own screen hears it) into its player's screen's share of the stereo
static inline float split_screen_pan(float pn, const float lo, const float hi) { return lo + std::clamp(pn, 0.0f, 1.0f) * (hi - lo); }

// ---- audio -------------------------------------------------------------------------
// The game's sound driver (game/snd7.cpp) renders each frame's audio at the
// DS's 32768 Hz; it goes into a ring the output callback drains on the audio
// thread (AVAudioEngine resamples to the device). Too much queued (the game
// running ahead of the device) drops the oldest; too little plays silence.
// A Kaiser-windowed sinc, 8 zero crossings each side, for reading the ring between its samples
// (the straight line between neighbours it used dulled the top end by up to ~5 dB, varying)
struct RingKernel {
    static constexpr int kZ = 8, kRes = 512;
    float t[kZ * kRes + 2];
    RingKernel() {
        auto i0 = [](double x) { double s = 1, term = 1; for (int k = 1; k < 30; ++k) { term *= (x / (2 * k)) * (x / (2 * k)); s += term; } return s; };
        const double beta = 8.0, norm = i0(beta);
        for (int i = 0; i <= kZ * kRes + 1; ++i) {
            const double x = (double)i / kRes, r = x / kZ;
            t[i] = r >= 1 ? 0.0f : (float)((x == 0 ? 1.0 : std::sin(M_PI * x) / (M_PI * x)) * i0(beta * std::sqrt(1 - r * r)) / norm);
        }
    }
    float at(float x) const {
        x = std::fabs(x) * kRes;
        const int i = (int)x;
        if (i >= kZ * kRes) return 0.0f;
        return t[i] + (t[i + 1] - t[i]) * (x - i);
    }
};
const RingKernel g_ring_kernel;
// The ring carries kCh channels a frame: the mix (left, right), then the 16 positioned effects'
// mono streams (one a DS sound player; silent when it has none)
struct AudioRing {
    static constexpr uint32_t kSize = 1 << 15;   // frames
    static constexpr int kCh = 24;   // (the mix, 16 placed effects, the ambient bed's 6)
    static constexpr int kMono = kCh - 2;
    float buf[kSize * kCh];
    std::atomic<uint32_t> head{0}, tail{0};      // head: written; tail: read
    std::atomic<uint32_t> live{0};               // the positioned streams with sound in the ring (bits; a ring's worth)
    uint32_t live_until[kMono] = {};
    // stereo: n frames L R; pos: 16 streams of `stride` floats (only those in `active`), or null
    void push(const float *stereo, const float *pos, uint32_t stride, uint32_t active, uint32_t n) {
        uint32_t h = head.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < n; ++i, ++h) {
            float *f = &buf[(h % kSize) * kCh];
            f[0] = stereo[i * 2];
            f[1] = stereo[i * 2 + 1];
            for (int c = 0; c < kMono; ++c) f[2 + c] = pos && ((active >> c) & 1) ? pos[c * stride + i] : 0.0f;
        }
        uint32_t lv = 0;
        for (int c = 0; c < kMono; ++c) {
            if ((active >> c) & 1) live_until[c] = h + 64;   // (and the kernel's reach past its last sample)
            if ((int32_t)(live_until[c] - (h - n)) > 0) lv |= 1u << c;
        }
        live.store(lv, std::memory_order_relaxed);
        head.store(h, std::memory_order_release);
        const uint32_t t = tail.load(std::memory_order_acquire);
        if (h - t > 6000) { tail.store(h - 2400, std::memory_order_release); ++overflows; }   // > ~180 ms: catch up
    }
    // Adaptive rate: the game makes 32768 Hz by the Mac's clock in per-frame
    // bursts, the device plays by its own; reading a little faster or slower
    // (at most 0.5%, steered by how full the ring is) keeps ~60 ms queued with
    // no drift and no clicks from dropped or doubled blocks.
    double frac = 0;
    std::atomic<uint32_t> underruns{0}, overflows{0};   // for the meter
    // n frames into out[c] (kCh arrays); the frames read
    uint32_t pull(float *const *out, uint32_t n) {
        uint32_t t = tail.load(std::memory_order_relaxed);
        const uint32_t h = head.load(std::memory_order_acquire);
        const uint32_t lv = live.load(std::memory_order_relaxed);
        const double fill = static_cast<double>(h - t);
        const double ratio = 1.0 + std::max(-0.005, std::min(0.005, (fill - 2000.0) / 2000.0 * 0.005));
        uint32_t i = 0;
        constexpr int Z = RingKernel::kZ;
        for (; i < n && h - t >= (uint32_t)Z + 1; ++i) {
            const float f = static_cast<float>(frac);
            float acc[kCh] = {};
            for (int k = 1 - Z; k <= Z; ++k) {   // (the samples before the tail are still in the ring)
                const float *fr = &buf[((t + (uint32_t)k) % kSize) * kCh];
                const float w = g_ring_kernel.at(k - f);
                acc[0] += fr[0] * w;
                acc[1] += fr[1] * w;
                if (lv)
                    for (int c = 0; c < kMono; ++c)
                        if ((lv >> c) & 1) acc[2 + c] += fr[2 + c] * w;
            }
            for (int c = 0; c < kCh; ++c) out[c][i] = acc[c];
            frac += ratio;
            const uint32_t whole = static_cast<uint32_t>(frac);
            t += whole;
            frac -= whole;
        }
        tail.store(t, std::memory_order_release);
        for (int c = 0; c < kCh; ++c)
            for (uint32_t k = i; k < n; ++k) out[c][k] = 0;
        if (i < n && i > 0) ++underruns;
        return i;
    }
};

// Every source node (the mix's, the virtual speakers, the positioned effects) draws from one pull
// per render cycle: whichever renders first fills the stage for that timestamp.
struct Stage {
    float ch[AudioRing::kCh][4096];
    double time = -1;
    uint32_t got = 0;
    void fill(bool has_time, bool time_valid, double sample_time, uint32_t n);   // (the device's time stamp, if any)
};
AudioRing g_ring;
Stage g_stage;
void Stage::fill(bool has_time, bool time_valid, double sample_time, uint32_t n) {
    n = std::min<uint32_t>(n, 4096);
    if (has_time && time_valid && sample_time == time && got >= n) return;
    float *out[AudioRing::kCh];
    for (int c = 0; c < AudioRing::kCh; ++c) out[c] = ch[c];
    g_ring.pull(out, n);
    got = n;
    time = has_time ? sample_time : -1;
}
bool g_audio_offline;          // SM64DS_AUDIO_RENDER=<file.wav> (batch): the whole output graph rendered offline
std::vector<int16_t> g_render; // its 48 kHz stereo
float g_underwater = 0;        // 0 dry .. 1 under water (eased; audio_frame)

// ---- the output graph ---------------------------------------------------------------
// plat::AudioOut (platform/apple/audio_out.mm: AVAudioEngine): the mix and the placed sounds from the ring
// (g_stage, through g_feed), then the stage's reverb, an EQ, a peak limiter. Spatial: the game's left and
// right as two virtual speakers in front (headphones: the HRTF; the listener turns with the head where the
// headphones report it). K switches spatial off and on; --spatial 0/1.
std::unique_ptr<plat::AudioOut> g_out;   // (null: no sound out)
bool g_reverb_on = true;      // V / --reverb 0/1
int g_spatial_pref = -1;      // -1 follow the game's sound option, 0 stereo, 1 spatial
int g_game_mode = 0;          // the game's option: 0 Surround, 1 Headphones, 2 Stereo
int g_game_stage = -1;

// what the output plays: the stage, filled from the ring once a render cycle
struct StageFeed final : plat::AudioFeed {
    void fill(bool has_time, bool time_valid, double sample_time, uint32_t n) override { g_stage.fill(has_time, time_valid, sample_time, n); }
    const float *channel(int c) override { return g_stage.ch[c]; }
    void meter(double rms, bool spatial) override {
        std::fprintf(stderr, "sm64ds: audio out rms %.4f (%s), queued %u, underruns %u, overflows %u\n",
                     rms, spatial ? "spatial" : "stereo",
                     g_ring.head.load() - g_ring.tail.load(), g_ring.underruns.load(), g_ring.overflows.load());
    }
};
StageFeed g_feed;

// Reverb by stage (gCurrentSublevel, the 52 stages of STAGE_DEBUG_NAMES) --
// the DS has none; the N64 original echoed in the castle and the caves.
// Outdoors stays dry. {preset, wet %}.
struct StageReverb { plat::ReverbPreset preset; float wet; };
StageReverb stage_reverb(int stage) {
    using P = plat::ReverbPreset;
    const StageReverb dry{P::small_room, 0};
    const StageReverb hall{P::large_hall, 14}, room{P::medium_room, 12},
        chamber{P::large_chamber, 20}, cathedral{P::cathedral, 18},
        plate{P::plate, 12}, mhall{P::medium_hall, 12};
    switch (stage) {
    case 2: case 5: return hall;                       // Castle 1F, 2F
    case 4: case 50: return mhall;                     // Castle B1, Play Room
    case 12: return cathedral;                         // Teresa House (Big Boo's Haunt)
    case 13: case 32: case 33: return chamber;         // Cave (Hazy Maze), Horisoko, Metal Switch
    case 15: case 17: return chamber;                  // Fire Mt (the volcano), Desert Py (the pyramid)
    case 27: return chamber;                           // Clock Tower
    case 9: case 20: case 26: case 44: case 45: case 46: case 47: case 48: case 49: return room;   // ship, igloo, rooms
    case 18: case 30: return plate;                    // Water Land (docks), Suisou (aquarium)
    case 11: case 23: case 29: return mhall;           // the slides
    case 36: case 38: case 40: return mhall;           // Bowser's arenas
    default: return dry;                               // outdoors
    }
}

bool spatial_wanted() { return g_spatial_pref >= 0 ? g_spatial_pref == 1 : g_game_mode != 2; }

void audio_set_spatial(bool on) {
    if (!g_out) return;
    g_out->set_spatial(on, g_game_mode == 1);
    std::fprintf(stderr, "sm64ds: spatial audio %s\n", on ? "on" : "off");
}

// The EQ by audio quality (Original flat, Enhanced, Cinematic): the platform's
void audio_apply_quality() {
    if (g_out) g_out->set_quality(g_set.audio_quality);
}

// The voice pack (core/pack/addons.h): its clips read whole (their own rate, 48 kHz) and handed to the host's mixer
// (voice_mix), which plays one in place of the DS wave it was made from (by the hash of that wave's bytes).
// At the first frame of sound, before any voice plays (a test run's sound repeats); after a change in the menu, on a
// queue of its own.
static std::shared_ptr<const vmix::HdVoices> load_voice_pack(const std::string &dir) {
    if (dir.empty()) return nullptr;
    json::Value j;
    if (!json::parse_file(dir + "/voices.json", j) || !j.is_object() || !j["voices"].is_array()) {
        std::fprintf(stderr, "sm64ds: voice pack %s: no voices.json\n", dir.c_str());
        return nullptr;
    }
    auto v = std::make_shared<vmix::HdVoices>();
    const double t0 = plat::now();
    for (const json::Value &e : j["voices"].arr) {
        if (!e["hash"].is_string() || !e["file"].is_string() || e["samples"].num <= 0) continue;
        std::vector<float> m;
        uint32_t rate = 0;
        if (!read_wav(dir + "/" + e["file"].str, m, rate) || m.empty()) continue;   // (as it is: no resampling, no trimming)
        auto c = std::make_shared<vmix::HdClip>();
        c->ratio = static_cast<double>(m.size()) / e["samples"].num;
        c->s = std::move(m);
        const uint32_t samples = static_cast<uint32_t>(e["samples"].num), len = 4 + samples / 2;
        v->by_hash[std::strtoull(e["hash"].str.c_str(), nullptr, 16)] = c;
        if (std::find(v->lengths.begin(), v->lengths.end(), len) == v->lengths.end()) v->lengths.push_back(len);
    }
    std::fprintf(stderr, "sm64ds: voice pack %s: %zu clips (%.0f ms)\n", dir.c_str(), v->by_hash.size(), (plat::now() - t0) * 1e3);
    return v->by_hash.empty() ? nullptr : v;
}
void audio_load_voices(bool now) {
    if (now) { vmix::set_hd_voices(load_voice_pack(addon_voices_dir())); return; }
    static std::unique_ptr<plat::Queue> q = plat::tasks().serial("sm64ds.voices", plat::Priority::utility);
    const std::string dir = addon_voices_dir();
    q->post([dir] { vmix::set_hd_voices(load_voice_pack(dir)); });
}

void audio_start(int spatial_pref) {
    if (g_out) return;
    g_spatial_pref = spatial_pref;
    g_out = plat::start_audio_out(g_feed, g_audio_offline, spatial_wanted(), g_game_mode == 1, g_set.audio_quality);
}

// ---- ambient sound ---------------------------------------------------------------
// (Ambience, the ambient sound's generator: core/audio/audio.h)
Ambience g_amb;

// The rain's recording: the first sound file in sounds/rain (SM64DS_RAIN_DIR overrides), decoded,
// resampled to 32768 Hz, its end crossfaded into its start (a seamless loop) and levelled to sit
// well under the game's own sound (a gentle shower: RMS about 0.025)
// (decoded and resampled by the platform: plat::decode_sound)
// Thunder claps as recorded (sounds/thunder, every file): each levelled to the same peak, played
// at random as the lightning strikes
void load_thunder_recordings() {
    const std::string dir = app_sounds_dir() + "/thunder";
    for (const std::string &nm : plat::list_dir(dir)) {
        if (nm[0] == '.') continue;
        std::vector<float> o[2];
        if (!plat::decode_sound(dir + "/" + nm, 32768.0, o)) continue;
        float pk = 1e-6f;
        for (int ch = 0; ch < 2; ++ch) for (float x : o[ch]) pk = std::max(pk, std::fabs(x));
        // the clap with the flash: any silence at its start trimmed (to 10 ms before it begins)
        size_t start = 0;
        while (start < o[0].size() && std::fabs(o[0][start]) < 0.03f * pk && std::fabs(o[1][start]) < 0.03f * pk) ++start;
        start = start > 328 ? start - 328 : 0;
        for (int ch = 0; ch < 2; ++ch) o[ch].erase(o[ch].begin(), o[ch].begin() + (long)start);
        for (int ch = 0; ch < 2; ++ch) for (float &x : o[ch]) x *= 0.6f / pk;
        g_amb.thunder_rec.push_back({std::move(o[0]), std::move(o[1])});
        std::fprintf(stderr, "sm64ds: thunder recording %s (%.2f s of silence trimmed)\n", nm.c_str(), start / 32768.0);
    }
}
void load_rain_recording() {
    const char *dir_e = std::getenv("SM64DS_RAIN_DIR");
    const std::string dir = dir_e ? std::string(dir_e) : app_sounds_dir() + "/rain";
    for (const std::string &nm : plat::list_dir(dir)) {
        if (nm[0] == '.') continue;
        std::vector<float> o[2];
        if (!plat::decode_sound(dir + "/" + nm, 32768.0, o)) continue;
        const double out_sr = 32768.0;
        const size_t n_out = o[0].size();
        if (n_out < 32768 * 3) continue;
        const size_t xf = 32768;   // a second's crossfade: the end blended into the start, the end dropped
        for (int ch = 0; ch < 2; ++ch) {
            for (size_t i = 0; i < xf; ++i) {
                const float w = (float)i / xf;
                o[ch][i] = o[ch][i] * std::sqrt(w) + o[ch][n_out - xf + i] * std::sqrt(1 - w);
            }
            o[ch].resize(n_out - xf);
        }
        double ss = 0;
        for (int ch = 0; ch < 2; ++ch) for (float x : o[ch]) ss += (double)x * x;
        const float rms = (float)std::sqrt(ss / (2.0 * o[0].size()) + 1e-12);
        static const float target = std::getenv("SM64DS_RAIN_LEVEL") ? (float)std::atof(std::getenv("SM64DS_RAIN_LEVEL")) : 0.015f;   // further back
        for (int ch = 0; ch < 2; ++ch) for (float &x : o[ch]) x *= target / rms;
        g_amb.rec[0] = std::move(o[0]); g_amb.rec[1] = std::move(o[1]);
        std::fprintf(stderr, "sm64ds: rain recording %s, %.1f s looped (levelled from RMS %.3f)\n", nm.c_str(), g_amb.rec[0].size() / out_sr, rms);
        return;
    }
}
// a strike's light d seconds after it starts: a bright flash, then a weaker one
float storm_flash(double d) {
    if (d < 0.12) return (float)(1.0 - d / 0.12);
    if (d > 0.22 && d < 0.5) return (float)(0.55 * (1.0 - (d - 0.22) / 0.28));
    return 0.0f;
}
// Big Boo's Haunt's lightning: the start of the latest strike at or before tt (s), every 8 to 20 s
double storm_last_strike(double tt) {
    double start = 0, at = 0;
    for (int k = 0; k < 4096 && at <= tt; ++k) {
        start = at;
        const uint32_t hsh = (uint32_t)(k * 2654435761u) ^ 0x5bd1e995u;
        at += 8.0 + 12.0 * ((hsh >> 8) & 0xFFFF) / 65535.0;
    }
    return start;
}

// ---- the room's reverb (Enhanced / Cinematic) ---------------------------------------------------
// In place of Apple's fixed presets: early reflections from the walls around the camera (the game's
// 12 collision rays, SpaceProbe: each a tap delayed by the way there and back, panned by its
// direction, quieter the farther), then a feedback delay network (8 lines, a Householder matrix,
// the top end damped in the loop) for the tail, its length from the stage's character and the
// space measured. All of it eased, so walking from a corridor into a hall opens up smoothly.
// (AmbientScene, the ambient bed's world: core/audio/audio.h)
std::mutex g_ambient_mu;
AmbientScene g_ambient_scene;   // (the last whole frame's; under g_ambient_mu)
// the point of a triangle nearest the origin (camera space): for how far its sound is, and from where
void tri_nearest_origin(const float a[3], const float b[3], const float c[3], float out[3]) {
    // (Ericson, Real-Time Collision Detection 5.1.5, with p the origin)
    const float ab[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ac[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]}, ap[3] = {-a[0], -a[1], -a[2]};
    auto dot = [](const float *u, const float *v) { return u[0] * v[0] + u[1] * v[1] + u[2] * v[2]; };
    auto set = [&](const float *base, float s1, const float *d1, float s2, const float *d2) {
        for (int k = 0; k < 3; ++k) out[k] = base[k] + s1 * d1[k] + s2 * d2[k];
    };
    const float z[3] = {0, 0, 0};
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) { set(a, 0, z, 0, z); return; }
    const float bp[3] = {-b[0], -b[1], -b[2]};
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) { set(b, 0, z, 0, z); return; }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) { set(a, d1 / (d1 - d3), ab, 0, z); return; }
    const float cp[3] = {-c[0], -c[1], -c[2]};
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) { set(c, 0, z, 0, z); return; }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) { set(a, 0, z, d2 / (d2 - d6), ac); return; }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        const float bc[3] = {c[0] - b[0], c[1] - b[1], c[2] - b[2]};
        set(b, w, bc, 0, z);
        return;
    }
    const float den = 1.0f / (va + vb + vc);
    set(a, vb * den, ab, vc * den, ac);
}

// The tail by convolution (Enhanced / Cinematic): a stereo impulse response made for the space --
// decorrelated noise, the treble dying away faster than the bass, as a real room absorbs -- run
// through a uniformly partitioned overlap-save convolution (512-sample blocks, plat::Fft: Accelerate's on the Mac).
// A new space makes a new response, crossfaded in over a quarter of a second.
struct Convolver {
    static constexpr int B = 512, N = 1024, H = N / 2;
    int P = 0, head = 0;
    std::vector<float> hr[2], hi[2], xr, xi;   // the response's partitions; the input's (frequency-domain delay line)
    float prev[B] = {};
    std::shared_ptr<plat::Fft> fft = plat::make_fft(10);
    void spectrum(const float *time_n, float *re, float *im) { fft->forward(time_n, re, im); }   // N real samples -> packed half spectrum
    void load(const std::vector<float> ir[2]) {
        P = std::max<int>(1, (int)((ir[0].size() + B - 1) / B));
        float t[N];
        for (int c = 0; c < 2; ++c) {
            hr[c].assign((size_t)P * H, 0); hi[c].assign((size_t)P * H, 0);
            for (int p = 0; p < P; ++p) {
                std::fill(t, t + N, 0.0f);
                for (int k = 0; k < B && (size_t)(p * B + k) < ir[c].size(); ++k) t[k] = ir[c][(size_t)p * B + k];
                spectrum(t, &hr[c][(size_t)p * H], &hi[c][(size_t)p * H]);
            }
        }
        xr.assign((size_t)P * H, 0); xi.assign((size_t)P * H, 0);
        head = 0;
        std::fill(prev, prev + B, 0.0f);
    }
    void process(const float *in, float *out_l, float *out_r) {   // B samples in, B out (each side)
        if (!P) { std::fill(out_l, out_l + B, 0.0f); std::fill(out_r, out_r + B, 0.0f); return; }
        float t[N];
        std::copy(prev, prev + B, t);
        std::copy(in, in + B, t + B);
        std::copy(in, in + B, prev);
        head = (head + 1) % P;
        spectrum(t, &xr[(size_t)head * H], &xi[(size_t)head * H]);
        float yr[H], yi[H];
        for (int c = 0; c < 2; ++c) {
            std::fill(yr, yr + H, 0.0f); std::fill(yi, yi + H, 0.0f);
            float dc = 0, ny = 0;   // (bin 0 packs the DC and Nyquist terms, both real)
            for (int p = 0; p < P; ++p) {
                const int s = (head - p + P) % P;
                const float *x_r = &xr[(size_t)s * H], *x_i = &xi[(size_t)s * H], *h_r = &hr[c][(size_t)p * H], *h_i = &hi[c][(size_t)p * H];
                dc += x_r[0] * h_r[0];
                ny += x_i[0] * h_i[0];
                fft->mul_add(x_r, x_i, h_r, h_i, yr, yi, H);
            }
            yr[0] = dc; yi[0] = ny;
            fft->inverse(yr, yi, t);
            const float scale = 1.0f / (4.0f * N);
            float *o = c ? out_r : out_l;
            for (int k = 0; k < B; ++k) o[k] = t[B + k] * scale;
        }
    }
};
// a response for a tail of rt seconds (the treble's dying faster: damped; under water much faster)
void make_response(std::vector<float> ir[2], float rt, bool underwater, uint32_t seed) {
    const float len_s = std::clamp(rt * 1.1f, 0.3f, 3.2f);
    const size_t n = (size_t)(len_s * 32768.0f);
    const float rt_lo = rt * 1.15f, rt_mid = rt, rt_hi = rt * (underwater ? 0.15f : 0.35f);
    for (int c = 0; c < 2; ++c) {
        ir[c].assign(n, 0);
        uint32_t r = seed * 2654435761u + (uint32_t)c * 40503u + 1u;
        float lo = 0, hi_lp = 0;
        double e = 0;
        for (size_t i = 0; i < n; ++i) {
            r ^= r << 13; r ^= r >> 17; r ^= r << 5;
            const float x = (r >> 8) / 8388608.0f - 1.0f;
            lo += (x - lo) * 0.092f;          // ~500 Hz
            hi_lp += (x - hi_lp) * 0.537f;    // ~4 kHz
            const float low = lo, high = x - hi_lp, mid = x - low - high;
            const float tt = i / 32768.0f;
            const float y = low * std::exp(-6.9078f * tt / rt_lo) + mid * std::exp(-6.9078f * tt / rt_mid) + high * std::exp(-6.9078f * tt / rt_hi);
            const float onset = std::min(1.0f, tt / 0.008f);   // (the early reflections come first, apart)
            ir[c][i] = y * onset;
            e += (double)ir[c][i] * ir[c][i];
        }
        const float g = (float)(1.0 / std::sqrt(std::max(e, 1e-12)));
        for (float &v : ir[c]) v *= g;
    }
}
struct ConvTail {
    Convolver cv[2];
    int active = 0;
    float fade = 1;              // the new one's share, 0..1 (crossfading while < 1)
    float rt_made = -1;
    bool uw_made = false;
    double last_make = -10;
    uint32_t seed = 1;
    float in[Convolver::B] = {}, ol[2][Convolver::B] = {}, orr[2][Convolver::B] = {};
    int k = 0;
    void want(float rt, bool underwater, double now) {   // once a frame: a new response when the space has changed enough
        const bool changed = rt_made < 0 || std::fabs(rt - rt_made) / std::max(rt_made, 0.1f) > 0.15f || underwater != uw_made;
        if (!changed || now - last_make < 1.0 || fade < 1) return;
        std::vector<float> ir[2];
        make_response(ir, rt, underwater, ++seed);
        const int next = rt_made < 0 ? active : 1 - active;
        cv[next].load(ir);
        if (next != active) { active = next; fade = 0; }
        rt_made = rt; uw_made = underwater; last_make = now;
    }
    void run(float x, float &l, float &r) {   // one sample (a block's latency)
        in[k] = x;
        const float f = fade;
        l = ol[active][k] * f + ol[1 - active][k] * (1 - f);
        r = orr[active][k] * f + orr[1 - active][k] * (1 - f);
        if (++k == Convolver::B) {
            k = 0;
            cv[active].process(in, ol[active], orr[active]);
            if (fade < 1) {
                cv[1 - active].process(in, ol[1 - active], orr[1 - active]);
                fade = std::min(1.0f, fade + 1.0f / 16);
            }
        }
    }
};

struct RoomReverb {
    static constexpr int kN = 8;
    static constexpr int kLen[kN] = {1031, 1327, 1523, 1789, 2053, 2311, 2593, 2879};   // (31-88 ms)
    std::vector<float> line[kN];
    uint32_t lp_w = 0;
    float damp[kN] = {};
    float er[32768] = {};   // the send's last second: the reflections and the pre-delay read it
    uint32_t w = 0;
    // targets (set each frame) and the eased values the samples use
    float t_rt = 0.8f, t_wet = 0, t_pre = 600, t_damp = 0.55f;
    float rt = 0.8f, wet = 0, pre = 600, dk = 0.55f, g[kN] = {};
    float tap_d[12] = {}, tap_l[12] = {}, tap_r[12] = {}, t_tap_d[12] = {}, t_tap_l[12] = {}, t_tap_r[12] = {};
    ConvTail conv;
    float t_far_g = 0, far_g = 0;   // a far echo (the desert's), 0.55 s
    static constexpr float kConvGain = 1.15f;   // (calibrated against the delay network's level)
    RoomReverb() { for (int i = 0; i < kN; ++i) line[i].assign(4096, 0.0f); }
    void ease_params() {   // once a frame (~60 Hz): toward the targets over about half a second
        const float k = 0.035f;
        rt += (t_rt - rt) * k; wet += (t_wet - wet) * k; pre += (t_pre - pre) * k; dk += (t_damp - dk) * k;
        for (int i = 0; i < kN; ++i) g[i] = std::pow(10.0f, -3.0f * kLen[i] / (std::max(rt, 0.1f) * 32768.0f));
        for (int t = 0; t < 12; ++t) { tap_l[t] += (t_tap_l[t] - tap_l[t]) * 0.08f; tap_r[t] += (t_tap_r[t] - tap_r[t]) * 0.08f; }
    }
    float read(float d) const {   // the send d samples ago (fractional)
        const float pos = (float)w - d;
        const int i = (int)std::floor(pos);
        const float f = pos - i;
        const float a = er[(uint32_t)i & 32767], b = er[(uint32_t)(i + 1) & 32767];
        return a + (b - a) * f;
    }
    void run(float in, float &out_l, float &out_r) {
        er[w & 32767] = in;
        float el = 0, erv = 0;
        for (int t = 0; t < 12; ++t) {
            tap_d[t] += std::clamp(t_tap_d[t] - tap_d[t], -0.05f, 0.05f);   // (a moving wall: a slow slide, no click)
            if (tap_l[t] + tap_r[t] < 1e-5f) continue;
            const float x = read(tap_d[t]);
            el += x * tap_l[t];
            erv += x * tap_r[t];
        }
        far_g += (t_far_g - far_g) * 0.00002f;
        if (far_g > 1e-4f) { const float fe = read(18000) * far_g; el += fe * 0.8f; erv += fe; }
        static const bool fdn = std::getenv("SM64DS_FDN_REVERB") != nullptr;   // debugging: the delay network's tail instead
        if (!fdn) {
            float tl, tr;
            conv.run(read(std::max(pre - (float)Convolver::B, 1.0f)), tl, tr);   // (the block's latency taken off the pre-delay)
            ++w;
            out_l = (el + tl * kConvGain) * wet;
            out_r = (erv + tr * kConvGain) * wet;
            return;
        }
        const float x = read(pre);
        float y[kN], sum = 0;
        for (int i = 0; i < kN; ++i) {
            const float v = line[i][(lp_w - kLen[i]) & 4095];
            damp[i] += (v - damp[i]) * dk;
            y[i] = damp[i] * g[i];
            sum += y[i];
        }
        sum *= 2.0f / kN;
        float tl = 0, tr = 0;
        for (int i = 0; i < kN; ++i) {
            line[i][lp_w & 4095] = x + y[i] - sum;
            (i & 1 ? tr : tl) += y[i];
        }
        ++lp_w;
        ++w;
        out_l = (el + tl * 0.5f) * wet;
        out_r = (erv + tr * 0.5f) * wet;
    }
};
RoomReverb g_room;
float g_path_gain[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};   // a placed sound's way round: its loss (eased)
int g_level_stage = -1;     // this frame's sublevel (the per-level sound)
float g_water_level = 0.5f; // Wet-Dry World: the water's height between the lowest and highest seen (0..1)
float g_room_encl = 0;      // how enclosed the camera's space is (the reverb's rays), 0..1

// ---- Tick Tock Clock: the clockwork, synced to the clock's setting ----------------------------------
// A tick and a tock (two metallic clicks a little apart in pitch), the gears' low whirr between them,
// and on every other beat the pendulum's ring. Slow, fast, random (irregular beats, sudden halts) or
// stopped -- then nothing but what the room still holds of it.
struct Clockwork {
    struct Bp { float b0 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void set(float hz, float qf) { const float w = 6.2831853f * hz / 32768.0f, al = std::sin(w) / (2 * qf), a0 = 1 + al;
            b0 = al / a0; b2 = -al / a0; a1 = -2 * std::cos(w) / a0; a2 = (1 - al) / a0; }
        float run(float x) { const float y = b0 * x + z1; z1 = -a1 * y + z2; z2 = b2 * x - a2 * y; return y; } };
    Bp click_a, click_b, whirr;
    float t_beat = 0, beat_len = 1.2f, tick_env = 0, ring_env = 0, ring_ph = 0, whirr_lvl = 0, halt = 0;
    bool tock = false, made = false;
    uint32_t rng = 0x2545f491u;
    float uni() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng >> 8) / 16777216.0f; }
    void run(uint32_t mode, float level, float &l, float &r) {
        if (!made) { click_a.set(2300, 4); click_b.set(5200, 5); whirr.set(170, 2); made = true; }
        const float dt = 1.0f / 32768.0f;
        const bool stopped = mode == 3;
        const float len = mode == 1 ? 0.42f : 1.15f;   // fast / slow (random: about the slow, uneven)
        t_beat += dt;
        if (halt > 0) halt -= dt;
        if (!stopped && halt <= 0 && t_beat >= beat_len) {
            t_beat = 0;
            beat_len = mode == 2 ? 0.35f + 1.1f * uni() : len;
            if (mode == 2 && uni() < 0.12f) halt = 0.8f + 1.5f * uni();   // random: a sudden halt
            tock = !tock;
            tick_env = 1.0f;
            if (!tock) { ring_env = 1.0f; ring_ph = 0; }
        }
        const float target_whirr = stopped || halt > 0 ? 0.0f : (mode == 1 ? 1.0f : 0.55f);
        whirr_lvl += (target_whirr - whirr_lvl) * (target_whirr < whirr_lvl ? 0.004f : 0.0003f);   // (stops dead, starts slowly)
        const float noise = uni() * 2 - 1;
        float y = (tock ? click_b : click_a).run(noise) * tick_env * 3.0f;
        tick_env *= 0.9965f;   // (~9 ms)
        ring_ph += 6.2831853f * 820.0f * dt;
        y += std::sin(ring_ph) * ring_env * 0.12f + std::sin(ring_ph * 2.76f) * ring_env * 0.05f;
        ring_env *= 0.99993f;  // (~1 s)
        const float teeth = 0.6f + 0.4f * std::sin(6.2831853f * (mode == 1 ? 38.0f : 16.0f) * t_beat);
        y += whirr.run(noise) * whirr_lvl * teeth * 0.5f;
        l += y * level;
        r += y * level;
    }
};
Clockwork g_clockwork;

// ---- Shifting Sand Land: the open desert's blown sand, by how exposed the camera is ------------------
struct SandWind {
    float g = 0, gt = 0, t = 0, lp1 = 0, lp2 = 0, hp = 0;
    uint32_t rng = 0x68e31da4u;
    float uni() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng >> 8) / 16777216.0f; }
    void run(float exposure, float level, float &l, float &r) {
        t += 1.0f / 32768.0f;
        if (t > 0.7f) { t = 0; gt = 0.25f + 0.75f * uni() * uni(); }   // a new gust's strength, now and then
        g += (gt - g) * 0.00004f;
        const float x = uni() * 2 - 1;
        lp1 += (x - lp1) * 0.6f;               // (the grains: the top end, softened)
        hp += (lp1 - hp) * 0.25f;
        const float hiss = lp1 - hp;           // a band ~2-7 kHz
        const float y = hiss * g * g * exposure * level;
        lp2 += (y - lp2) * 0.5f;
        l += y; r += lp2;                      // (a hint of width)
    }
};
SandWind g_sandwind;

// ---- the ambient bed (Enhanced / Cinematic; Audio -> Ambient sound) ----------------------------------
// The world sounding where it is: water lapping at the nearest shore (the sea's slower, bigger swells on
// the beaches), a waterfall's roar, lava rumbling and bubbling, flames crackling, birdsong from the trees
// in the open, creaks about the ship -- each a 3D source at its place (AmbientScene: the renderer's
// nearest points), quieter and duller farther off -- and wind rising with height and openness.
struct AmbientBed {
    enum { kWater, kFall, kLava, kFire, kBirds, kCreak, kN };
    uint32_t rng = 0x1d872b41u;
    float uni() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng >> 8) / 16777216.0f; }
    float noise() { return uni() * 2 - 1; }
    struct Bp { float b0 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void set(float hz, float qf) { const float w = 6.2831853f * std::min(hz, 15000.0f) / 32768.0f, al = std::sin(w) / (2 * qf), a0 = 1 + al;
            b0 = al / a0; b2 = -al / a0; a1 = -2 * std::cos(w) / a0; a2 = (1 - al) / a0; }
        float run(float x) { const float y = b0 * x + z1; z1 = -a1 * y + z2; z2 = b2 * x - a2 * y; return y; } };
    // per source: its gain (eased), where it is (metres, camera space), the air's low-pass
    float gain[kN] = {}, place[kN][3] = {}, air[kN] = {}, air_k[kN] = {};
    // water
    Bp lap_lo, lap_hi; float swell_ph = 0, swell_rate = 0.25f, plop_t = 0, plop_f = 0, plop_e = 0;
    // waterfall
    float fall_lp[3] = {}; Bp fall_bp;
    // lava
    float lava_lp = 0, bub_t = 0, bub_f = 0, bub_e = 0, bub_ph = 0;
    // fire
    Bp fire_bp; float fire_lp = 0, crack = 0;
    // birds: a phrase of chirps from one tree
    float bird_wait = 2, chirp_t = -1, chirp_len = 0, chirp_f0 = 0, chirp_sw = 0, chirp_ph = 0; int chirps_left = 0; float chirp_gap = 0;
    // creaks
    float creak_wait = 4, creak_t = -1, creak_len = 0, creak_f = 0; Bp creak_bp; float creak_pulse = 0;
    // wind
    float wind_g = 0, wind_gt = 0.5f, wind_t = 0, wind_lp[2] = {}, lo_y = 1e9f; int lo_stage = -999;
    bool made = false;
    // fills out[k] (kN mono streams of `stride`), wind (stereo, added); active: the streams with sound
    void run(const AmbientScene &sc, int stage, float exposure, float cam_y, float level, float under, uint32_t n,
             float *out, uint32_t stride, float *wind_lr, uint32_t &active) {
        if (!made) { lap_lo.set(450, 0.7f); lap_hi.set(2600, 1.1f); fall_bp.set(1400, 0.6f); fire_bp.set(3200, 1.0f); made = true; }
        const bool sea = stage == 8 || stage == 18 || stage == 24 || stage == 25 || stage == 26;
        const bool birds = (stage == 1 || stage == 3 || stage == 6 || stage == 7 || stage == 24 || stage == 25 || stage == 22) && under < 0.5f;
        const bool ship = stage == 9 || stage == 28;
        swell_rate = sea ? 0.11f : 0.24f;
        // where each is, and how loud (by its distance: metres; and how much of it lies near)
        auto place_src = [&](int k, const AmbientScene::Src &s, float ref_m, float max_m, float amount_full) {
            const float km = 8.0f / 100.0f;   // camera units -> metres
            const float d = s.d * km;
            float g = 0;
            if (s.has && d < max_m) {
                const float amt = std::min(1.0f, std::sqrt(s.amount / amount_full));
                g = amt / (1.0f + d / ref_m) * std::clamp((max_m - d) / (max_m * 0.25f), 0.0f, 1.0f);
                for (int c = 0; c < 3; ++c) place[k][c] = std::clamp(s.p[c] * km, -200.0f, 200.0f);
                air_k[k] = 1.0f - std::exp(-6.2831853f * std::clamp(16000.0f * std::exp(-d / 60.0f), 2000.0f, 16000.0f) / 32768.0f);
            }
            return g;
        };
        float target[kN] = {};
        target[kWater] = place_src(kWater, sc.water, sea ? 8.0f : 4.0f, sea ? 70.0f : 35.0f, 400.0f);
        target[kFall] = place_src(kFall, sc.fall, 12.0f, 90.0f, 300.0f);
        target[kLava] = place_src(kLava, sc.lava, 6.0f, 50.0f, 400.0f);
        target[kFire] = place_src(kFire, sc.fire, 2.5f, 20.0f, 30.0f);
        const float lvl[kN] = {sea ? 0.16f : 0.1f, 0.11f, 0.10f, 0.09f, 0.07f, 0.05f};
        // wind: how high above the lowest this visit, and how open
        if (lo_stage != stage) { lo_y = 1e9f; lo_stage = stage; }
        lo_y = std::min(lo_y, cam_y);
        const float h = std::clamp((cam_y - lo_y) / 2500.0f, 0.0f, 1.0f);
        const bool windy = stage == 22 || stage == 28 || stage == 7 || stage == 19 || stage == 10 || stage == 40;
        const float wind_target = under > 0.5f ? 0.0f : (0.15f + 0.85f * h * h) * (0.3f + 0.7f * exposure) * (windy ? 1.3f : 0.7f) * 0.03f;
        if (static const bool tr = std::getenv("SM64DS_BED_TRACE") != nullptr; tr) {   // debugging
            static uint32_t fr;
            if ((fr++ % 60) == 0)
                std::fprintf(stderr, "bed: stage %d water %.2f@%.0fm fall %.2f@%.0fm lava %.2f@%.0fm fire %.2f@%.0fm trees %d wind %.4f exposure %.2f height %.0f\n", stage,
                             target[kWater], sc.water.d * 0.08f, target[kFall], sc.fall.d * 0.08f, target[kLava], sc.lava.d * 0.08f, target[kFire], sc.fire.d * 0.08f,
                             sc.ntrees, wind_target, exposure, cam_y - lo_y);
        }
        const float dt = 1.0f / 32768.0f;
        for (uint32_t i = 0; i < n; ++i) {
            for (int k = 0; k < kN; ++k) gain[k] += (target[k] * level * lvl[k] - gain[k]) * 0.0002f;
            float y[kN] = {};
            if (gain[kWater] > 1e-5f) {   // lapping: swells, a lighter wash on top, and now and then a little plop
                swell_ph += 6.2831853f * swell_rate * dt * (0.8f + 0.4f * std::sin(swell_ph * 0.37f));
                const float sw = 0.5f + 0.5f * std::sin(swell_ph);
                const float x = noise();
                y[kWater] = lap_lo.run(x) * (0.35f + 0.65f * sw * sw) * (sea ? 1.6f : 1.0f) + lap_hi.run(x) * 0.35f * sw * sw * sw;
                if (plop_e < 0.001f && uni() < (sea ? 0.00002f : 0.00005f)) { plop_e = 1; plop_f = 700 + 700 * uni(); plop_t = 0; }
                if (plop_e > 0.001f) { plop_t += 6.2831853f * plop_f * dt; plop_f *= 0.9997f; y[kWater] += std::sin(plop_t) * plop_e * 0.25f; plop_e *= 0.9985f; }
            }
            if (gain[kFall] > 1e-5f) {   // falling water: a broad roar, darker under than over
                const float x = noise();
                fall_lp[0] += (x - fall_lp[0]) * 0.05f; fall_lp[1] += (x - fall_lp[1]) * 0.2f; fall_lp[2] += (x - fall_lp[2]) * 0.6f;
                y[kFall] = fall_lp[0] * 1.4f + fall_lp[1] * 0.6f + fall_bp.run(x) * 0.5f + (x - fall_lp[2]) * 0.08f;
            }
            if (gain[kLava] > 1e-5f) {   // lava: a deep rumble, a bubble rising and bursting now and then
                const float x = noise();
                lava_lp += (x - lava_lp) * 0.025f;
                y[kLava] = lava_lp * 2.2f;
                if (bub_e < 0.001f && uni() < 0.00007f) { bub_e = 1; bub_f = 60 + 120 * uni(); }
                if (bub_e > 0.001f) { bub_ph += 6.2831853f * bub_f * dt; bub_f *= 1.00004f; y[kLava] += std::sin(bub_ph) * bub_e * 0.6f; bub_e *= 0.99965f; }
            }
            if (gain[kFire] > 1e-5f) {   // flames: crackle over a soft roar
                const float x = noise();
                fire_lp += (x - fire_lp) * 0.07f;
                if (uni() < 0.002f) crack = noise() * 2.0f;
                y[kFire] = fire_bp.run(crack) * 1.5f + fire_lp * 0.5f;
                crack *= 0.92f;
            }
            if (birds && sc.ntrees + 0 >= 0 && exposure > 0.25f) {   // birdsong: a phrase of chirps from one tree, now and then
                if (chirps_left == 0) {
                    bird_wait -= dt;
                    if (bird_wait <= 0) {
                        bird_wait = 1.5f + 4.5f * uni();
                        chirps_left = 2 + (int)(uni() * 5);
                        chirp_f0 = 2600 + 1800 * uni(); chirp_sw = (uni() - 0.4f) * 2400; chirp_len = 0.05f + 0.07f * uni();
                        chirp_t = 0; chirp_gap = 0;
                        if (sc.ntrees > 0) {   // a tree near (camera space), a little above its top
                            const int tq = std::min(sc.ntrees - 1, (int)(uni() * sc.ntrees));
                            const float km = 8.0f / 100.0f;
                            place[kBirds][0] = sc.trees[tq][0] * km; place[kBirds][1] = sc.trees[tq][1] * km + 1.0f; place[kBirds][2] = sc.trees[tq][2] * km;
                        } else {   // the open: somewhere about, up high
                            const float a = uni() * 6.2831853f;
                            place[kBirds][0] = std::sin(a) * 15; place[kBirds][1] = 6 + 6 * uni(); place[kBirds][2] = -std::cos(a) * 15;
                        }
                        const float d = std::sqrt(place[kBirds][0] * place[kBirds][0] + place[kBirds][1] * place[kBirds][1] + place[kBirds][2] * place[kBirds][2]);
                        target[kBirds] = 1.0f / (1.0f + d / 8.0f);
                        gain[kBirds] = target[kBirds] * level * lvl[kBirds];
                        air_k[kBirds] = 1.0f - std::exp(-6.2831853f * std::clamp(16000.0f * std::exp(-d / 60.0f), 2000.0f, 16000.0f) / 32768.0f);
                    }
                } else if (chirp_gap > 0) {
                    chirp_gap -= dt;
                } else {
                    chirp_t += dt;
                    const float u = chirp_t / chirp_len;
                    if (u >= 1) { --chirps_left; chirp_t = 0; chirp_gap = 0.04f + 0.08f * uni(); chirp_f0 *= 0.94f + 0.12f * uni(); }
                    else {
                        const float f = chirp_f0 + chirp_sw * u + 120 * std::sin(6.2831853f * 32 * chirp_t);
                        chirp_ph += 6.2831853f * f * dt;
                        y[kBirds] = std::sin(chirp_ph) * std::sin(3.1415927f * u) * 0.8f;
                    }
                }
            }
            if (ship) {   // timbers creaking about the ship: a slow, pitched groan, stick-slip
                if (creak_t < 0) {
                    creak_wait -= dt;
                    if (creak_wait <= 0) {
                        creak_wait = 3 + 5 * uni(); creak_t = 0; creak_len = 0.3f + 0.6f * uni(); creak_f = 170 + 180 * uni();
                        const float a = uni() * 6.2831853f;
                        place[kCreak][0] = std::sin(a) * (2 + 3 * uni()); place[kCreak][1] = -1.0f - uni(); place[kCreak][2] = -std::cos(a) * (2 + 3 * uni());
                        target[kCreak] = 0.8f; gain[kCreak] = 0.8f * level * lvl[kCreak];
                        air_k[kCreak] = 0.9f;
                    }
                } else {
                    creak_t += dt;
                    const float u = creak_t / creak_len;
                    if (u >= 1) creak_t = -1;
                    else {
                        creak_bp.set(creak_f * (1.0f + 0.25f * u), 9.0f);
                        creak_pulse += (40 + 40 * u) * dt;
                        const float slip = creak_pulse - std::floor(creak_pulse) < 0.15f ? noise() * 3.0f : noise() * 0.2f;
                        y[kCreak] = creak_bp.run(slip) * std::sin(3.1415927f * u);
                    }
                }
            }
            for (int k = 0; k < kN; ++k) {
                air[k] += (y[k] - air[k]) * (air_k[k] > 0 ? air_k[k] : 1.0f);
                const float v = air[k] * gain[k];
                out[k * stride + i] = v;
                if (v != 0) active |= 1u << k;
            }
            // wind: two sides of slowly gusting, darkly filtered air
            wind_t += dt;
            if (wind_t > 1.3f) { wind_t = 0; wind_gt = 0.25f + 0.75f * uni(); }
            wind_g += (wind_gt * wind_target * level - wind_g) * 0.00006f;
            if (wind_g > 1e-6f) {
                const float k1 = 0.02f + 0.03f * wind_gt;
                wind_lp[0] += (noise() - wind_lp[0]) * k1;
                wind_lp[1] += (noise() - wind_lp[1]) * k1;
                wind_lr[i * 2] += wind_lp[0] * wind_g * 4.0f;
                wind_lr[i * 2 + 1] += wind_lp[1] * wind_g * 4.0f;
            }
        }
    }
};
AmbientBed g_bed;
uint64_t g_audio_clock;   // samples through audio_frame (the convolution's pacing: by the game's time, not the wall clock)

// ---- footsteps by surface ----------------------------------------------------------------------
// On each of Mario's footsteps (the game's step sound picks the ground; game_audio out[9]) a short,
// quiet layer of its own under it: grass a swish, dirt a scuff, a hard floor a heel's click and a
// low knock, snow a granular crunch, sand a soft hiss. Into the effects (so the room's reverb).
struct StepLayer {
    struct Bp {   // an RBJ band-pass (0 dB at the centre)
        float b0 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void set(float hz, float qf) {
            const float w = 6.2831853f * hz / 32768.0f, al = std::sin(w) / (2 * qf), a0 = 1 + al;
            b0 = al / a0; b2 = -al / a0; a1 = -2 * std::cos(w) / a0; a2 = (1 - al) / a0;
        }
        float run(float x) { const float y = b0 * x + z1; z1 = -a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    };
    struct Voice { int kind; float t, len, amp, pan; Bp bp, bp2; float ph, lp; };
    std::vector<Voice> v;
    uint32_t rng = 0x9e3779b9u;
    float side = 1;
    float weight = 1;   // > 1 heavier (lower, louder): Mario a giant on the tiny island
    float white() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng >> 8) / 8388608.0f - 1.0f; }
    void step(uint32_t id, float level) {
        const int kind = (int)(id - 32) / 2;   // 0 dirt, 1 grass, 2 hard floor, 3 snow, 4 sand
        if (kind < 0 || kind > 4 || v.size() > 8) return;
        Voice x{kind, 0, 0, level * std::sqrt(weight) * (0.8f + 0.4f * (white() * 0.5f + 0.5f)), 0.5f + 0.12f * side, {}, {}, 0, 0};
        side = -side;
        switch (kind) {
        case 0: x.len = 0.07f; x.bp.set(900, 0.7f); break;
        case 1: x.len = 0.10f; x.bp.set(3800, 0.8f); x.bp2.set(7000, 1.0f); break;
        case 2: x.len = 0.07f; x.bp.set(4500, 1.2f); break;
        case 3: x.len = 0.16f; x.bp.set(2600, 1.0f); break;
        case 4: x.len = 0.13f; x.bp.set(1900, 0.7f); break;
        }
        v.push_back(x);
    }
    void run(float &l, float &r) { run_into(&l, &r); }
    float run_mono() { float m = 0; run_into(&m, nullptr); return m; }   // (unpanned: placed in 3D by its stream)
    bool busy() const { return !v.empty(); }
    void run_into(float *l, float *r) {
        for (size_t k = 0; k < v.size();) {
            Voice &x = v[k];
            const float t = x.t, dt = 1.0f / 32768.0f;
            float y = 0;
            switch (x.kind) {
            case 0: y = x.bp.run(white()) * std::min(t / 0.002f, 1.0f) * std::exp(-t / 0.015f) * 1.6f; break;
            case 1: y = (x.bp.run(white()) * 1.4f + x.bp2.run(white()) * 0.6f) * std::min(t / 0.008f, 1.0f) * std::exp(-t / 0.025f); break;
            case 2: {
                const float click = x.bp.run(white()) * std::exp(-t / 0.003f) * 1.5f;
                x.ph += 6.2831853f * 140.0f / weight * dt;
                const float knock = std::sin(x.ph) * std::exp(-t / (0.022f * weight)) * 0.6f * weight;
                y = click + knock;
                break;
            }
            case 3: {   // sparse grains, each a tick through the band
                const float grain = white() * 0.5f + 0.5f < 0.08f ? white() * 2.0f : 0.0f;
                y = x.bp.run(grain) * 2.5f * std::min(t / 0.01f, 1.0f) * std::exp(-t / 0.045f);
                break;
            }
            case 4: y = x.bp.run(white()) * 1.3f * std::min(t / 0.015f, 1.0f) * std::exp(-t / 0.04f); break;
            }
            y *= x.amp;
            if (!r) *l += y;
            else {
                *l += y * std::cos(x.pan * 1.5707963f);
                *r += y * std::sin(x.pan * 1.5707963f);
            }
            x.t += dt;
            if (x.t > x.len) { v[k] = v.back(); v.pop_back(); } else ++k;
        }
    }
};
StepLayer g_steps_layer;

// ---- the continuation: a nearby thing asleep off screen keeps its last sounds going -----------------
// An actor that sleeps off screen plays nothing (as on the DS): a Goomba walking beside Mario went
// silent the moment the camera turned from it. Each actor's own placed sounds are kept as they play
// (the last 4 s, its rhythm: when each sound began); when it falls asleep near player one while it
// was sounding, its last few sounds go on at its place, in time, for two seconds, then fade over four.
// Sound only: the game is not touched (game_rt.cpp's ContInfo: whose each sound is, who sleeps where).
struct ContInfoH {
    uint32_t owner[16]; uint32_t n; struct Sleeper { uint32_t uid; float wx, wy, wz, x, y, z; uint32_t occluded; } s[6];
    uint32_t nstep; struct { uint32_t slot, kind; } step[8];   // other characters' footsteps (OtherSteps)
    uint32_t have_player; float player[3];   // player one's camera-space place (camera units)
    uint32_t near_range, far_range;          // the game's sound range (full volume inside near, none past far)
    // the game's own volume for a camera-space place (func_02048d80: its distance with y counted twice)
    float game_volume(float x, float y, float z) const {
        const float d = std::sqrt(x * x + 4 * y * y + z * z);
        if (far_range <= near_range || d >= (float)far_range) return 0.0f;
        return d < (float)near_range ? 1.0f : ((float)far_range - d) / (float)(far_range - near_range);
    }
};
// ---- other characters' footsteps by surface ------------------------------------------------------
// The same layer as Mario's (StepLayer) under the other playable characters' steps and the walking
// enemies' and characters' own (game_rt.cpp kFootsteps): the ground under each read by the game.
// Mixed into the stream of the SND player playing the step, so it is placed in 3D with it (distance,
// walls, Doppler, the room); as loud against that step as Mario's layer is against his.
struct OtherSteps {
    StepLayer layer[16];
    int8_t pending[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}, wait[16] = {};
    static constexpr float kMarioStep = 0.012f;   // Mario's step's peak in his own stream, the camera behind him (0.007-0.02: SM64DS_STEP_TRACE)
    void run(const ContInfoH &ci, uint8_t *pinfo, float *streams, uint32_t n, float level, float weight, uint32_t mario_steps) {
        struct PI { uint32_t active; float x, y, z; uint32_t occluded, kind; float wx, wy, wz; };
        PI *pi = reinterpret_cast<PI *>(pinfo);
        static const bool trace = std::getenv("SM64DS_STEP_TRACE") != nullptr;
        if (trace && mario_steps)   // (the calibration: Mario's step's peak in his stream)
            for (int c = 0; c < 16; ++c)
                if (pi[c].active && pi[c].kind == 1) {
                    float pk = 0;
                    for (uint32_t i = 0; i < n; ++i) pk = std::max(pk, std::fabs(streams[c * 4096 + i]));
                    std::fprintf(stderr, "mario step: player %d peak %.4f at %.0f m\n", c, pk, std::sqrt(pi[c].x * pi[c].x + pi[c].y * pi[c].y + pi[c].z * pi[c].z) * 0.08f);
                }
        // (a step's voices start on the driver's next tick: its player sounds a frame or two later)
        for (uint32_t k = 0; k < std::min<uint32_t>(ci.nstep, 8); ++k) {
            const uint32_t c = ci.step[k].slot & 15;
            pending[c] = static_cast<int8_t>(ci.step[k].kind);
            wait[c] = 4;
        }
        for (int c = 0; c < 16; ++c) {
            if (pending[c] < 0) continue;
            float pk = 0;
            if (pi[c].active) for (uint32_t i = 0; i < n; ++i) pk = std::max(pk, std::fabs(streams[c * 4096 + i]));
            if (pk <= 1e-5f) { if (--wait[c] <= 0) pending[c] = -1; continue; }
            layer[c].weight = weight;
            layer[c].step(32 + static_cast<uint32_t>(pending[c]) * 2, level * std::min(pk / kMarioStep, 1.5f));
            if (trace) std::fprintf(stderr, "other step: player %d kind %d peak %.4f -> %.4f\n", c, pending[c], pk, level * std::min(pk / kMarioStep, 1.5f));
            pending[c] = -1;
        }
        for (int c = 0; c < 16; ++c) {
            if (!layer[c].busy()) continue;
            if (!pi[c].active) { layer[c].v.clear(); continue; }   // (its step over: the rest with it)
            for (uint32_t i = 0; i < n; ++i) streams[c * 4096 + i] += layer[c].run_mono();
        }
    }
};
OtherSteps g_other_steps;
struct Continuation {
    static constexpr uint64_t kRing = 1 << 17;   // 4 s at 32768 Hz
    static constexpr uint64_t kSec = 32768;
    struct Rec {
        std::vector<float> ring = std::vector<float>(kRing, 0.0f);
        uint64_t wr = 0;              // written up to (the audio clock)
        uint64_t heard = 0;           // its last sound (the clock at the frame's end)
        float rms_prev = 0, vol = 1;  // last frame's loudness; the game's volume for it then (by its distance)
        std::vector<uint64_t> onsets; // when each sound began
        bool playing = false, spent = false;
        float dg = -1;                // the distance gain last frame (eased across each frame)
        uint64_t from = 0, len = 0, started = 0;
        int slot = -1;
    };
    std::unordered_map<uint32_t, Rec> rec;
    void zero(Rec &r, uint64_t to) {   // the ring silent from what was written up to `to`
        if (r.wr >= to) return;
        for (uint64_t t = std::max(r.wr, to > kRing ? to - kRing : 0); t < to; ++t) r.ring[t % kRing] = 0;
        r.wr = to;
    }
    // pinfo: the 16 placed players (the host's PosInfo, 36 bytes each); streams: their 16 x 4096
    void run(const ContInfoH &ci, uint8_t *pinfo, float *streams, uint32_t n, uint64_t clock) {
        struct PI { uint32_t active; float x, y, z; uint32_t occluded, kind; float wx, wy, wz; };
        PI *pi = reinterpret_cast<PI *>(pinfo);
        static const bool trace = std::getenv("SM64DS_CONT_TRACE") != nullptr;   // debugging
        if (trace) {
            static uint32_t tn;
            if ((tn++ % 15) == 0) {
                std::fprintf(stderr, "cont: %u asleep near:", ci.n);
                for (uint32_t k = 0; k < std::min<uint32_t>(ci.n, 6); ++k) std::fprintf(stderr, " %u (%.0f m)", ci.s[k].uid, std::sqrt(ci.s[k].x * ci.s[k].x + ci.s[k].y * ci.s[k].y + ci.s[k].z * ci.s[k].z) * 0.08f);
                std::fprintf(stderr, " | sounding:");
                for (int c = 0; c < 16; ++c) if (pi[c].active) std::fprintf(stderr, " %d=%u", c, ci.owner[c]);
                std::fprintf(stderr, " | kept %zu\n", rec.size());
            }
        }
        auto asleep = [&](uint32_t uid) { for (uint32_t k = 0; k < std::min<uint32_t>(ci.n, 6); ++k) if (ci.s[k].uid == uid) return true; return false; };
        // keep what the awake ones play
        uint32_t owners[16];
        int no = 0;
        for (int c = 0; c < 16; ++c) {
            const uint32_t u = ci.owner[c];
            if (!pi[c].active || !u || pi[c].kind != 0 || asleep(u)) continue;
            Rec &r = rec[u];
            if (r.wr < clock + n) {
                zero(r, clock + n);
                bool dup = false;
                for (int k = 0; k < no; ++k) dup |= owners[k] == u;
                if (!dup) owners[no++] = u;
            }
            for (uint32_t i = 0; i < n; ++i) r.ring[(clock + i) % kRing] += streams[c * 4096 + i];
            r.vol = std::max(0.05f, ci.game_volume(pi[c].x, pi[c].y, pi[c].z));
        }
        for (int k = 0; k < no; ++k) {
            Rec &r = rec[owners[k]];
            float e = 0, pk = 0;
            for (uint32_t i = 0; i < n; ++i) { const float x = r.ring[(clock + i) % kRing]; e += x * x; pk = std::max(pk, std::fabs(x)); }
            const float rms = std::sqrt(e / std::max<uint32_t>(n, 1));
            if (rms > 2e-5f) {   // (the placed streams are quiet: a Goomba's step at 5 m peaks near 0.005)
                r.heard = clock + n;
                r.spent = false;
                r.playing = false;   // (awake and sounding: its own sound again)
                if (rms > 1e-4f && rms > 2.5f * r.rms_prev) {
                    uint32_t i = 0;
                    while (i < n && std::fabs(r.ring[(clock + i) % kRing]) < 0.3f * pk) ++i;
                    if (r.onsets.empty() || clock + i - r.onsets.back() > kSec / 12) r.onsets.push_back(clock + i);
                }
            }
            r.rms_prev = rms;
            while (!r.onsets.empty() && r.onsets.front() + 3 * kSec < clock) r.onsets.erase(r.onsets.begin());
        }
        // the sleepers near: go on with what they were playing
        uint32_t used = 0;
        for (int c = 0; c < 16; ++c) if (pi[c].active) used |= 1u << c;
        for (auto &kv : rec) {
            const uint32_t uid = kv.first;
            Rec &r = kv.second;
            const bool sl = asleep(uid);
            if (!r.playing) {
                if (!sl || r.spent || r.heard + kSec * 3 / 4 < clock) continue;
                std::vector<uint64_t> on;
                for (uint64_t o : r.onsets) if (o + 3 * kSec >= clock) on.push_back(o);
                if (on.size() < 2) continue;
                const uint64_t g = (on.back() - on.front()) / (on.size() - 1);
                if (g < kSec / 10 || g > kSec * 3 / 2) continue;
                r.from = on.front() > 64 ? on.front() - 64 : 0;
                r.len = g * on.size();
                zero(r, std::min(r.from + r.len, r.from + kRing - 1));
                r.playing = true;
                r.started = clock;
                r.dg = -1;
                if (trace) std::fprintf(stderr, "cont: actor %u asleep -- going on: %zu sounds every %.2f s\n", uid, on.size(), g / 32768.0);
            }
            const ContInfoH::Sleeper *s = [&]() -> const ContInfoH::Sleeper * { for (uint32_t k = 0; k < std::min<uint32_t>(ci.n, 6); ++k) if (ci.s[k].uid == uid) return &ci.s[k]; return nullptr; }();
            const float age = (float)(clock - r.started) / kSec;
            if (!s || age > 6.0f) {   // awake (its own sound), gone, or faded out
                if (trace) std::fprintf(stderr, "cont: actor %u %s\n", uid, s ? "faded out" : "awake or gone");
                r.playing = false;
                r.spent = true;
                continue;
            }
            int c = r.slot >= 0 && !((used >> r.slot) & 1) ? r.slot : -1;
            for (int k = 0; k < 16 && c < 0; ++k) if (!((used >> k) & 1)) c = k;
            if (c < 0) continue;   // (every player busy: this frame skipped)
            used |= 1u << c;
            r.slot = c;
            // as loud as the game would play it where it is now, from where the camera is now (what it
            // was kept at: the game's volume then)
            const float dg = std::min(ci.game_volume(s->x, s->y, s->z) / r.vol, 2.0f);
            float *out = streams + c * 4096;
            if (r.dg < 0) r.dg = dg;
            for (uint32_t i = 0; i < n; ++i) {
                const uint64_t t = clock + i;
                const float a = (float)(t - r.started) / kSec;
                const float env = std::min(a / 0.1f, 1.0f) * (a < 2.0f ? 1.0f : std::max(0.0f, 1.0f - (a - 2.0f) / 4.0f));
                const float g = r.dg + (dg - r.dg) * (float)(i + 1) / (float)n;
                out[i] = r.ring[(r.from + (t - r.from) % r.len) % kRing] * env * g;
            }
            r.dg = dg;
            PI &o = pi[c];
            o.active = 1; o.x = s->x; o.y = s->y; o.z = s->z; o.occluded = s->occluded; o.kind = 0;
            o.wx = s->wx; o.wy = s->wy; o.wz = s->wz;
        }
        for (auto it = rec.begin(); it != rec.end();)   // the long quiet forgotten
            if (!it->second.playing && it->second.heard + 10 * kSec < clock) it = rec.erase(it); else ++it;
    }
};
Continuation g_cont;

// ---- things heard by their distance from the player ------------------------------------------------
// The game plays every placed sound at full volume within its near range of the camera (7 m in most
// levels) and fades it linearly beyond: two Bob-ombs beside Mario, one a metre off and one six, were
// as loud as each other. A third-person game's ear is the character: each thing's sound (not player
// one's own) falls off with its distance from player one past 3 m -- to half by 6 m, a third by 9 --
// then the game's own fade takes it on. Its direction stays the camera's (placed in 3D from there).
struct NearFalloff {
    float g[16] = {};
    bool was[16] = {};
    void run(const ContInfoH &ci, uint8_t *pinfo, float *streams, uint32_t n, int q) {
        struct PI { uint32_t active; float x, y, z; uint32_t occluded, kind; float wx, wy, wz; };
        PI *pi = reinterpret_cast<PI *>(pinfo);
        static const bool trace = std::getenv("SM64DS_FALLOFF_TRACE") != nullptr;   // debugging
        const float ref = q == 2 ? 2.5f : 3.0f, floor_g = q == 2 ? 0.25f : 0.33f;
        for (int c = 0; c < 16; ++c) {
            if (!pi[c].active || pi[c].kind != 0 || !ci.have_player || std::fabs(pi[c].x) > 1e5f) { was[c] = false; continue; }
            const float dx = pi[c].x - ci.player[0], dy = pi[c].y - ci.player[1], dz = pi[c].z - ci.player[2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz) * 0.08f;   // (camera units -> metres)
            const float want = std::clamp(ref / std::max(d, 0.1f), floor_g, 1.0f);
            const float from = was[c] ? g[c] : want;
            for (uint32_t i = 0; i < n; ++i) streams[c * 4096 + i] *= from + (want - from) * (float)(i + 1) / (float)n;
            g[c] = want;
            was[c] = true;
            if (trace) std::fprintf(stderr, "falloff %d: %.1f m from the player -> %.2f\n", c, d, want);
        }
    }
};
NearFalloff g_near_falloff;

// ---- per instrument (the music's buses, snd7: lead, pad, bass, percussion) ------------------------
struct Shelf {   // an RBJ shelving filter, stereo
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z[2][2] = {};
    void set(bool low, float hz, float db) {
        const float A = std::pow(10.0f, db / 40.0f), w = 6.2831853f * hz / 32768.0f, c = std::cos(w), sn = std::sin(w);
        const float al = sn / 2 * std::sqrt(2.0f), sq = 2 * std::sqrt(A) * al;
        float B0, B1, B2, A0, A1, A2;
        if (low) {
            B0 = A * ((A + 1) - (A - 1) * c + sq); B1 = 2 * A * ((A - 1) - (A + 1) * c); B2 = A * ((A + 1) - (A - 1) * c - sq);
            A0 = (A + 1) + (A - 1) * c + sq; A1 = -2 * ((A - 1) + (A + 1) * c); A2 = (A + 1) + (A - 1) * c - sq;
        } else {
            B0 = A * ((A + 1) + (A - 1) * c + sq); B1 = -2 * A * ((A - 1) + (A + 1) * c); B2 = A * ((A + 1) + (A - 1) * c - sq);
            A0 = (A + 1) - (A - 1) * c + sq; A1 = 2 * ((A - 1) - (A + 1) * c); A2 = (A + 1) - (A - 1) * c - sq;
        }
        b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
    }
    float run(int ch, float x) {
        const float y = b0 * x + z[ch][0];
        z[ch][0] = b1 * x - a1 * y + z[ch][1];
        z[ch][1] = b2 * x - a2 * y;
        return y;
    }
};
struct Chorus {   // two voices a few milliseconds behind, each swaying slowly its own way (left, right)
    float buf[2][2048] = {};
    uint32_t w = 0;
    float ph = 0;
    void run(float &l, float &r, float mix) {
        buf[0][w & 2047] = l;
        buf[1][w & 2047] = r;
        ph += 6.2831853f * 0.33f / 32768.0f;
        if (ph > 6.2831853f) ph -= 6.2831853f;
        float out[2];
        for (int c = 0; c < 2; ++c) {
            const float d = (18.0f + 2.5f * std::sin(ph + c * 2.1f)) * 32.768f;   // 15.5-20.5 ms
            const float pos = (float)w - d;
            const int i = (int)std::floor(pos);
            const float f = pos - i;
            const float a = buf[c][(uint32_t)i & 2047], b = buf[c][(uint32_t)(i + 1) & 2047];
            out[c] = a + (b - a) * f;
        }
        ++w;
        l = l * (1 - 0.4f * mix) + out[1] * mix;   // (each side the other's chorus voice: wider)
        r = r * (1 - 0.4f * mix) + out[0] * mix;
    }
};

void audio_frame_body();
void audio_frame();
void audio_frame() {   // (SM64DS_AUDIO_TIME: how long the app's own sound processing takes a frame)
    static const bool timed = std::getenv("SM64DS_AUDIO_TIME") != nullptr;
    const double t0 = timed ? plat::now() : 0;
    audio_frame_body();
    if (timed) {
        static double sum, mx; static uint32_t n;
        const double dt = (plat::now() - t0) * 1e3;
        sum += dt; mx = std::max(mx, dt);
        if (++n == 600) { std::fprintf(stderr, "audio_frame (game thread): mean %.3f ms, max %.3f ms\n", sum / n, mx); sum = mx = 0; n = 0; }
    }
}
// One frame of the game's sound, copied out of its memory on the game's thread (the game moves on to
// its next frame at once), then mixed and processed on the sound's own thread (audio_process, a serial
// queue: in order). With the host mixing (snd7's MixFrame), the voices are played here too (voice_mix).
struct AudioJob {
    uint32_t hdr[13] = {};
    uint32_t n = 0;
    std::vector<int16_t> s0;
    std::vector<float> f0, pstreams;              // the game's own mix's buses and placed streams (not mixed here)
    std::unique_ptr<snd7::MixFrame> mf;           // the voices, to mix here
    vmix::WaveCopies waves;                       // the new voices' waves, copied now
    uint8_t pinfo[16 * 36] = {}, level[72] = {}, probe[52] = {};
    uint32_t steps[9] = {};
    ContInfoH cont = {};                          // the continuation's facts (game_audio out[12])
    SplitSoundMap split;                          // split screen's parts this frame (the session's, taken here)
};
void audio_process(AudioJob &job);
std::unique_ptr<plat::Queue> g_audio_q;
void audio_drain() { if (g_audio_q) g_audio_q->wait(); }   // (everything queued, processed)
void audio_frame_body() {
    static const bool voices_loaded = (audio_load_voices(true), true);
    (void)voices_loaded;
    uint32_t a = 0;
    static const bool tt = std::getenv("SM64DS_AUDIO_TIME") != nullptr;
    const double tg0 = tt ? plat::now() : 0;
    if (g_trapped || !ok(game_call_audio(&g_game, &a), "game_audio")) return;
    if (tt) {   // (the game's own part: game_audio)
        static double sum; static uint32_t k;
        sum += (plat::now() - tg0) * 1e3;
        if (++k == 600) { std::fprintf(stderr, "game_audio (in the game): mean %.3f ms\n", sum / k); sum = 0; k = 0; }
    }
    const uint8_t *mem = game_memory(&g_game);
    const uint32_t *hdr = reinterpret_cast<const uint32_t *>(mem + a);
    auto job = std::make_shared<AudioJob>();
    std::memcpy(job->hdr, hdr, sizeof job->hdr);
    const uint32_t n = std::min<uint32_t>(hdr[1], 4096);
    job->n = n;
    const int16_t *s0 = reinterpret_cast<const int16_t *>(mem + hdr[0]);
    job->s0.assign(s0, s0 + n * 2);
    if (hdr[11]) {
        job->mf = std::make_unique<snd7::MixFrame>();
        std::memcpy(job->mf.get(), mem + hdr[11], sizeof(snd7::MixFrame));
        vmix::wave_copies(mem, *job->mf, job->waves);
    } else {
        const float *f0 = reinterpret_cast<const float *>(mem + hdr[4]);
        job->f0.assign(f0, f0 + n * 10);
        const float *ps = reinterpret_cast<const float *>(mem + hdr[6]);
        job->pstreams.assign(ps, ps + 16 * 4096);
    }
    std::memcpy(job->pinfo, mem + hdr[7], sizeof job->pinfo);
    std::memcpy(job->level, mem + hdr[10], sizeof job->level);
    std::memcpy(job->probe, mem + hdr[8], sizeof job->probe);
    std::memcpy(job->steps, mem + hdr[9], sizeof job->steps);
    if (hdr[12]) std::memcpy(&job->cont, mem + hdr[12], sizeof job->cont);
    split_sound_map(job->split);
    // the options menu's Sound setting (re-places the virtual speakers: the output graph, so here)
    if (g_out && static_cast<int>(hdr[2]) != g_game_mode) {
        g_game_mode = static_cast<int>(hdr[2]);
        audio_set_spatial(spatial_wanted());
    }
    if (static const bool tt = std::getenv("SM64DS_AUDIO_TIME") != nullptr; tt) {   // debugging: what the copy held
        static uint32_t k, off, waves, segs;
        off += hdr[11] != 0; waves += (uint32_t)job->waves.size(); segs += job->mf ? job->mf->nseg : 0;
        if (++k == 600) { std::fprintf(stderr, "audio copy: %u of 600 frames mixed here, %u waves copied, %u snapshots\n", off, waves, segs); k = off = waves = segs = 0; }
    }
    static const bool sync = std::getenv("SM64DS_AUDIO_SYNC") != nullptr;   // debugging: on the game's thread
    if (!g_audio_q) {
        g_audio_q = plat::tasks().serial("sm64ds.audio", plat::Priority::interactive);
        // at exit, the last frame's sound finished before the globals it uses are torn down (registered
        // after them, so run first); a request it makes then finds the acoustics stopped
        std::atexit([] { audio_drain(); });
    }
    if (sync || g_audio_offline) audio_process(*job);
    else g_audio_q->post([job] { audio_process(*job); });
}
void audio_process_body(AudioJob &job);
void audio_process(AudioJob &job) {   // (SM64DS_AUDIO_TIME: the sound thread's share too)
    static const bool timed = std::getenv("SM64DS_AUDIO_TIME") != nullptr;
    const double t0 = timed ? plat::now() : 0;
    audio_process_body(job);
    if (timed) {
        static double sum, mx; static uint32_t n;
        const double dt = (plat::now() - t0) * 1e3;
        sum += dt; mx = std::max(mx, dt);
        if (++n == 600) { std::fprintf(stderr, "audio_process (sound thread): mean %.3f ms, max %.3f ms\n", sum / n, mx); sum = mx = 0; n = 0; }
    }
}
void audio_process_body(AudioJob &job) {
    const uint32_t *hdr = job.hdr;
    const int16_t *s0 = job.s0.data();
    const uint32_t n = job.n;
    // the voices, mixed here (the game's driver kept the sequencing: snd7 MixFrame)
    static std::vector<float> host_buses(4096 * 10), host_pos(16 * 4096);
    if (job.mf) {
        uint16_t act = 0;
        vmix::mix(game_memory(&g_game), *job.mf, job.waves, g_set.audio_quality, host_buses.data(), host_pos.data(), act);
        struct PI { uint32_t active; float x, y, z; uint32_t occluded, kind; float wx, wy, wz; };
        PI *pi = reinterpret_cast<PI *>(job.pinfo);
        for (int c = 0; c < 16; ++c) pi[c].active = pi[c].active && ((act >> c) & 1);
    }
    const float *f0 = job.mf ? host_buses.data() : job.f0.data();
    static std::vector<float> mixed;
    static float pos_buf[22 * 4096];   // the placed effects' 16 streams, then the ambient bed's 6
    static float pos_occl[16];   // each placed sound's occlusion, eased (set below each frame)
    static float bed_place[6][3];   // the ambient bed's sources, metres (camera space)
    uint32_t pos_active = 0;
    mixed.resize((size_t)n * 2);
    const int q = g_set.audio_quality;
    if (q == 0) {   // Original: the DS's own mix, as it is
        for (uint32_t i = 0; i < n * 2; ++i) mixed[i] = s0[i] / 32768.0f;
    } else {
        // Enhanced / Cinematic: the music and the effects, each muffled its own way under water --
        // the music a little (heard through the water), the effects more -- easing in and out
        // over a quarter of a second as the player goes under and comes up
        static const bool force_uw = std::getenv("SM64DS_AUDIO_UNDERWATER") != nullptr;   // debugging: always under
        struct LevelState { int32_t stage; uint32_t ttc_mode; uint32_t water_valid; float cam_depth, surface_y, cam_y; float view[12]; };
        const LevelState &lv = *reinterpret_cast<const LevelState *>(job.level);
        g_level_stage = lv.stage;
        if (static const bool lt = std::getenv("SM64DS_LEVEL_TRACE") != nullptr; lt) {   // debugging
            struct PI { uint32_t active; float x, y, z; uint32_t occluded, kind; float wx, wy, wz; };
            const PI *pi = reinterpret_cast<const PI *>(job.pinfo);
            int mario = 0, ghosts = 0, things = 0;
            for (int c = 0; c < 16; ++c) if (pi[c].active) (pi[c].kind == 1 ? mario : pi[c].kind == 2 ? ghosts : things)++;
            static uint32_t ln;
            if ((ln++ % 15) == 0 || ghosts)
                std::fprintf(stderr, "level: stage %d ttc %u water %u depth %.0f surface %.0f | placed: mario %d ghosts %d things %d | underwater %.2f level %.2f\n",
                             lv.stage, lv.ttc_mode, lv.water_valid, lv.cam_depth, lv.surface_y, mario, ghosts, things, g_underwater, g_water_level);
        }
        // under water: by the camera's depth under the surface when it is known (the listener is the
        // camera: a hand's breadth under, a little; a metre and a half, fully), else player one's
        float want = (hdr[5] || force_uw) ? 1.0f : 0.0f;
        if (lv.water_valid && !force_uw) {
            const float d = std::clamp((lv.cam_depth + 20.0f) / 160.0f, 0.0f, 1.0f);
            want = d * d * (3 - 2 * d);
            // Wet-Dry World: where the water stands between the lowest and highest seen this visit
            static float lo = 1e9f, hi = -1e9f;
            static int lo_stage = -1;
            if (lo_stage != lv.stage) { lo = 1e9f; hi = -1e9f; lo_stage = lv.stage; }
            lo = std::min(lo, lv.surface_y); hi = std::max(hi, lv.surface_y);
            g_water_level = hi - lo > 300.0f ? (lv.surface_y - lo) / (hi - lo) : 0.5f;
        }
        struct Lp {   // a 2-pole low-pass (RBJ, Q 0.707) at 32768 Hz
            float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z[2][2] = {};
            void set(float hz) {
                const float w = 6.2831853f * hz / 32768.0f, c = std::cos(w), al = std::sin(w) / (2 * 0.7071f), a0 = 1 + al;
                b0 = (1 - c) / 2 / a0; b1 = (1 - c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
            }
            float run(int ch, float x) {
                const float y = b0 * x + z[ch][0];
                z[ch][0] = b1 * x - a1 * y + z[ch][1];
                z[ch][1] = b2 * x - a2 * y;
                return y;
            }
        };
        static Lp lp_music, lp_fx, lp_pos[16];
        static int lp_q = -1;
        if (lp_q != q) {
            lp_music.set(q == 2 ? 1500.0f : 2400.0f);
            lp_fx.set(q == 2 ? 650.0f : 900.0f);
            for (Lp &l : lp_pos) l.set(q == 2 ? 650.0f : 900.0f);
            lp_q = q;
        }
        // the positioned effects (hdr[6]: 16 mono streams of 4096; hdr[7]: their places), muffled
        // under water as the other effects
        struct PosInfo { uint32_t active; float x, y, z; uint32_t occluded, kind; float wx, wy, wz; };   // kind: 0 a thing, 1 player one, 2 a ghost
        static const bool no_other_steps = std::getenv("SM64DS_NO_STEP_LAYER") != nullptr;   // debugging
        if (!no_other_steps)
            g_other_steps.run(job.cont, job.pinfo, job.mf ? host_pos.data() : job.pstreams.data(), n, q == 2 ? 0.07f : 0.045f, g_steps_layer.weight, job.steps[0]);
        static const bool no_cont = std::getenv("SM64DS_NO_CONTINUATION") != nullptr;   // debugging
        if (!no_cont) g_cont.run(job.cont, job.pinfo, job.mf ? host_pos.data() : job.pstreams.data(), n, g_audio_clock);
        static const bool no_falloff = std::getenv("SM64DS_NO_FALLOFF") != nullptr;   // debugging
        if (!no_falloff) g_near_falloff.run(job.cont, job.pinfo, job.mf ? host_pos.data() : job.pstreams.data(), n, q);
        const PosInfo *pinfo = reinterpret_cast<const PosInfo *>(job.pinfo);
        const float *pstreams = (job.mf ? host_pos.data() : job.pstreams.data());
        pos_active = 0;
        // Each placed sound's distance does two more things to it:
        //  - air: the far ones lose their top end (a low-pass from ~16 kHz near to ~2.5 kHz far off)
        //  - Doppler: coming closer, a little higher; going away, lower. Read from a short buffer
        //    at the rate c / (c + v), v how fast the distance changes (Cinematic twice as much);
        //    the buffer's lag kept near 15 ms (at most ~120), so the sound stays with the picture.
        //    A sound that jumps (a new one on the same player) starts over at rate 1.
        struct PosVoice {
            float fifo[8192] = {};
            uint32_t w = 0;
            double r = 0;            // read position
            float d = -1, v = 0;     // distance (m), the source's own speed toward / away from the camera (m/s, eased)
            float wp[3] = {0, 0, 0};  // where it was last frame, in the world (view units)
            float air = 0, air_k = 1;
            float swell = 0, wob = 0;   // a ghost's: the swell into the room as it appears, the waver's phase
        };
        static PosVoice pv[16];
        float pos_send[22] = {};
        static const bool no_doppler = std::getenv("SM64DS_NO_DOPPLER") != nullptr;   // debugging
        static const bool dtrace = std::getenv("SM64DS_DOPPLER_TRACE") != nullptr;   // debugging
        for (int c = 0; c < 16; ++c) {
            if (!pinfo[c].active) { pv[c].d = -1; continue; }
            pos_active |= 1u << c;
            PosVoice &V = pv[c];
            const float k = 8.0f / 100.0f;
            const float dist = std::sqrt(pinfo[c].x * pinfo[c].x + pinfo[c].y * pinfo[c].y + pinfo[c].z * pinfo[c].z) * k;
            const bool fresh = V.d < 0 || std::fabs(dist - V.d) > 3.0f;   // (a new sound, or not placed before)
            // The source's own motion only, in the world: the camera swinging round, closing in on a wall or
            // jumping back out moved every sound's distance fast, and all of them bent in pitch -- up to five
            // semitones on a far one, the player's own voice warbling (character voices are weird).
            // eye -> world: (dot(w0, e - t), dot(w1, ...), dot(w2, ...)), the view's rows
            // (the world place from the game, with its own matrix of the same frame: rebuilt here from the
            // level's view, a frame out of step, a still source drifted as the camera turned)
            const float wpos[3] = {pinfo[c].wx, pinfo[c].wy, pinfo[c].wz};
            float wcam[3];
            {
                const float *VW = lv.view;   // (only the direction to the camera: a frame's lag is nothing)
                const double a = VW[0], b = VW[3], c2 = VW[6], d = VW[1], e = VW[4], f = VW[7], g = VW[2], h = VW[5], ii = VW[8];
                const double det = a * (e * ii - f * h) - b * (d * ii - f * g) + c2 * (d * h - e * g);
                const double inv[9] = {(e * ii - f * h) / det, (c2 * h - b * ii) / det, (b * f - c2 * e) / det,
                                       (f * g - d * ii) / det, (a * ii - c2 * g) / det, (c2 * d - a * f) / det,
                                       (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det};
                const float c3[3] = {-VW[9], -VW[10], -VW[11]};
                for (int r = 0; r < 3; ++r) wcam[r] = 8.0f * (float)(inv[r * 3] * c3[0] + inv[r * 3 + 1] * c3[1] + inv[r * 3 + 2] * c3[2]);
            }
            if (fresh) { V.v = 0; V.r = (double)V.w - 512.0; V.swell = pinfo[c].kind == 2 ? 1.0f : 0.0f; }
            else {
                const float to[3] = {wpos[0] - wcam[0], wpos[1] - wcam[1], wpos[2] - wcam[2]};
                const float tl = std::max(1e-3f, std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]));
                const float mv = ((wpos[0] - V.wp[0]) * to[0] + (wpos[1] - V.wp[1]) * to[1] + (wpos[2] - V.wp[2]) * to[2]) / tl;   // receding: +
                // a jump in place is a new sound on this channel, not a speed (the channel's sounds come and go:
                // two at much the same distance passed for one moving 500 units a frame); a slow drift -- an
                // actor bobbing as it animates -- is no Doppler anyone hears (3 m/s: 1%)
                const float jump = std::sqrt((wpos[0] - V.wp[0]) * (wpos[0] - V.wp[0]) + (wpos[1] - V.wp[1]) * (wpos[1] - V.wp[1]) + (wpos[2] - V.wp[2]) * (wpos[2] - V.wp[2]));
                float vs = jump > 60.0f ? 0.0f : std::clamp(mv / 100.0f * 59.8261f, -25.0f, 25.0f);   // (world units: 1 cm)
                if (jump > 60.0f) V.v = 0;
                // and only as fast as it moves relative to the camera too: a sound that travels with the camera
                // (a constant distance from it) is not shifted, whatever it does in the world
                const float vrel = std::clamp((dist - V.d) * 59.8261f, -25.0f, 25.0f);
                vs = vs * vrel <= 0 ? 0.0f : std::copysign(std::min(std::fabs(vs), std::fabs(vrel)), vs);
                vs = std::fabs(vs) < 3.0f ? 0.0f : vs - std::copysign(3.0f, vs);
                V.v += ((pinfo[c].kind == 1 ? 0.0f : vs) - V.v) * 0.3f;   // (the player's own voice: none)
                if (dtrace && std::fabs(vs) > 1.0f)
                    std::fprintf(stderr, "dopraw %d: moved %.1f %.1f %.1f (along %.1f) -> %.1f m/s, frame n %u\n", c, wpos[0] - V.wp[0], wpos[1] - V.wp[1], wpos[2] - V.wp[2], mv, vs, n);
            }
            for (int r = 0; r < 3; ++r) V.wp[r] = wpos[r];
            V.d = dist;
            pos_send[c] = 0.7f * (1.0f + 1.5f * pos_occl[c] + std::min(dist / 40.0f, 1.0f));
            // a ghost (a Boo): three times the room, more as it appears (it swells into the room), a waver
            if (pinfo[c].kind == 2) { pos_send[c] *= 3.0f * (1.0f + 3.0f * V.swell); V.swell *= 0.75f; }
            const float hz = std::clamp(16000.0f * std::exp(-dist / 60.0f), 2500.0f, 16000.0f);
            V.air_k = 1.0f - std::exp(-6.2831853f * hz / 32768.0f);
            float rate = 1.0f;
            if (!no_doppler) rate = 343.0f / (343.0f + std::clamp(V.v * (q == 2 ? 2.0f : 1.0f), -150.0f, 150.0f));
            const float u = g_underwater, ue = u * u * (3 - 2 * u);
            for (uint32_t i = 0; i < n; ++i) {
                V.fifo[V.w++ & 8191] = pstreams[c * 4096 + i];
                // the lag steered back toward 512 samples, gently (a 0.2% change is not heard)
                const double lag = (double)V.w - V.r;
                const double steer = std::clamp((lag - 512.0) * 0.000004, -0.002, 0.002);
                double step = rate + steer;
                if (pinfo[c].kind == 2) { V.wob += 6.2831853f * 4.5f / 32768.0f; step *= 1.0 + 0.006 * std::sin(V.wob); }
                if (lag > 3900) step = 1.5;            // (bounds: never behind by more than ~120 ms,
                else if (lag < 64) step = 0.5;         //  never past what is written)
                V.r += step;
                // (a stream's first sound starts before its first sample, below 0: down to the sample before, never
                // towards 0 -- its first 512 samples were read hundreds of samples off the curve, a burst of noise)
                const double below = std::floor(V.r);
                const uint32_t a = (uint32_t)(int64_t)below;
                const float f = (float)(V.r - below);
                // cubic between the four around the read point
                const float p0 = V.fifo[(a - 1) & 8191], p1 = V.fifo[a & 8191], p2 = V.fifo[(a + 1) & 8191], p3 = V.fifo[(a + 2) & 8191];
                float x = p1 + 0.5f * f * (p2 - p0 + f * (2 * p0 - 5 * p1 + 4 * p2 - p3 + f * (3 * (p1 - p2) + p3 - p0)));
                V.air += (x - V.air) * V.air_k;
                x = V.air * g_path_gain[c];
                pos_buf[c * 4096 + i] = x + (lp_pos[c].run(0, x) - x) * ue;
            }

            if (dtrace && std::fabs(rate - 1.0f) > 0.004f)
                std::fprintf(stderr, "doppler %d: %.1f m, %.1f m/s, rate %.4f, air %.0f Hz world %.0f %.0f %.0f kind %u\n", c, dist, V.v, rate, hz, V.wp[0], V.wp[1], V.wp[2], pinfo[c].kind);
        }
        {   // the room: the stage's character and the space the rays found around the camera
            struct SpaceProbe { uint32_t valid; float dist[12]; };
            const SpaceProbe *sp = reinterpret_cast<const SpaceProbe *>(job.probe);
            static const char *force_st = std::getenv("SM64DS_FORCE_STAGE");
            const StageReverb sr = stage_reverb(force_st ? std::atoi(force_st) : (int)(int32_t)hdr[3]);
            float base_rt = 0;   // the stage's own (0: outdoors)
            switch (sr.preset) {
            case plat::ReverbPreset::large_hall: base_rt = 2.2f; break;
            case plat::ReverbPreset::medium_hall: base_rt = 1.6f; break;
            case plat::ReverbPreset::medium_room: base_rt = 0.8f; break;
            case plat::ReverbPreset::large_chamber: base_rt = 1.5f; break;
            case plat::ReverbPreset::cathedral: base_rt = 3.2f; break;
            case plat::ReverbPreset::plate: base_rt = 1.3f; break;
            default: base_rt = sr.wet > 0 ? 1.0f : 0.0f; break;
            }
            int hits = 0;
            float sum_m = 0;
            if (sp->valid)
                for (int r = 0; r < 12; ++r)
                    if (sp->dist[r] > 0) { ++hits; sum_m += sp->dist[r] / 100.0f; }
            const float encl = sp->valid ? hits / 12.0f : (base_rt > 0 ? 0.8f : 0.2f);
            // what is over the camera (the probe's up and up-and-out rays, 8-11): out under the open sky
            // the level rays still meet hills, trees and the castle a dozen metres off, and those were
            // taken for a room's walls -- Yoshi's voice on the castle grounds came back as a half-second
            // tail and a slapback at ~75 ms (too echoey ... even outside)
            int over = 0;
            if (sp->valid) for (int r = 8; r < 12; ++r) over += sp->dist[r] > 0;
            const float roof = sp->valid ? over / 4.0f : (base_rt > 0 ? 1.0f : 0.0f);
            const float size_m = hits ? sum_m / hits : 30.0f;
            const float geom_rt = std::clamp(0.25f + size_m * 0.07f, 0.3f, 3.5f) * (0.4f + 0.6f * encl);
            // outdoors: a short slap off what is near, no long tail
            float rt = base_rt > 0 ? 0.5f * base_rt + 0.5f * geom_rt : std::min(geom_rt * 0.5f, 0.6f) * (0.5f + 0.5f * roof);
            float wet = base_rt > 0 ? (sr.wet / 100.0f * 3.0f) * (0.45f + 0.55f * encl) : 0.02f + 0.15f * encl * encl * (0.2f + 0.8f * roof);
            // per level: the giant island bigger, the tiny one smaller; the pyramid deep stone; under
            // water a long dark wash; Wet-Dry World's air shrinking as the water rises
            if (g_level_stage == 25) { rt *= 1.35f; wet *= 1.2f; }
            else if (g_level_stage == 24) { rt *= 0.7f; wet *= 0.85f; }
            else if (g_level_stage == 17) { rt = std::max(rt, 1.6f) * 1.5f; wet *= 1.3f; }
            if (g_level_stage == 21 && g_underwater < 0.5f) rt *= 1.0f - 0.45f * g_water_level;
            if (g_underwater > 0.5f) { rt = std::max(rt, g_level_stage == 21 ? 2.2f : 1.6f); wet = std::max(wet, 0.25f); }
            if (q == 2) { rt *= 1.25f; wet *= 1.4f; }
            if (!g_set.reverb) wet = 0;
            g_room_encl = encl;
            // the desert: one far, dry echo off the dunes and the pyramid, the more open the louder
            g_room.t_far_g = g_level_stage == 16 ? 0.16f * (1.0f - encl) : 0.0f;
            g_room.t_rt = rt;
            g_room.t_wet = wet;
            g_room.t_pre = std::clamp(size_m * 2 / 343.0f * 32768.0f * 0.5f, 100.0f, 2400.0f);   // (a bigger room, a later tail)
            g_room.t_damp = g_underwater > 0.5f ? 0.25f : g_level_stage == 17 ? 0.42f : 0.6f;   // (the loop's low-pass: ~5 kHz; under water ~1.5 kHz; the pyramid darker)
            static const float dirs_x[12] = {0, 0.7071f, 1, 0.7071f, 0, -0.7071f, -1, -0.7071f, 0, 0.6f, -0.6f, 0};
            for (int r = 0; r < 12; ++r) {
                const bool hit = sp->valid && sp->dist[r] > 0;
                const float d_m = hit ? sp->dist[r] / 100.0f : 0;
                if (hit) g_room.t_tap_d[r] = std::clamp(2 * d_m / 343.0f * 32768.0f, 20.0f, 30000.0f);
                float gain = hit ? 0.55f / (1.0f + d_m / 3.0f) / std::max(1, hits) * 4.0f : 0.0f;
                if (base_rt <= 0) gain *= 0.3f + 0.7f * roof;   // (outdoors under the sky: the slaps quieter)
                const float pn = dirs_x[r] * 0.5f + 0.5f;
                g_room.t_tap_l[r] = gain * std::cos(pn * 1.5707963f);
                g_room.t_tap_r[r] = gain * std::sin(pn * 1.5707963f);
            }
            g_room.ease_params();
            g_room.conv.want(g_room.t_rt, g_underwater > 0.5f, (double)g_audio_clock / 32768.0);
            static const bool rtrace = std::getenv("SM64DS_REVERB_TRACE") != nullptr;   // debugging
            static uint32_t rtn;
            if (rtrace && (rtn++ % 30) == 0)
                std::fprintf(stderr, "reverb: stage %d enclosure %.2f roof %.2f size %.1f m -> rt %.2f s wet %.2f\n", (int)(int32_t)hdr[3], encl, roof, size_m, g_room.rt, g_room.wet);
        }
        {   // Mario's footsteps this frame: a layer each, by the ground
            const uint32_t *st = job.steps;
            static const bool no_steps = std::getenv("SM64DS_NO_STEP_LAYER") != nullptr;   // debugging
            static const bool trace_steps = std::getenv("SM64DS_STEP_TRACE") != nullptr;
            for (uint32_t k = 0; k < std::min<uint32_t>(st[0], 8); ++k) {
                if (trace_steps) std::fprintf(stderr, "step: id %u\n", st[1 + k]);
                if (!no_steps) g_steps_layer.step(st[1 + k], q == 2 ? 0.07f : 0.045f);
            }
        }
        // the ambient bed: its six sources into the placed streams after the effects' 16, the wind
        static float bed_wind[4096 * 2];
        std::fill(bed_wind, bed_wind + n * 2, 0.0f);
        if (g_set.ambient_sound > 0) {
            AmbientScene sc;
            { std::lock_guard<std::mutex> lock(g_ambient_mu); sc = g_ambient_scene; }
            uint32_t bed_active = 0;
            g_bed.run(sc, lv.stage, 1.0f - g_room_encl, lv.cam_y, g_set.ambient_sound == 1 ? 0.5f : 1.0f, g_underwater, n,
                      pos_buf + 16 * 4096, 4096, bed_wind, bed_active);
            for (int k = 0; k < AmbientBed::kN; ++k)
                if ((bed_active >> k) & 1) {
                    pos_active |= 1u << (16 + k);
                    pos_send[16 + k] = 0.3f;
                    for (int c = 0; c < 3; ++c) bed_place[k][c] = g_bed.place[k][c];
                    if (g_out) g_out->place(16 + k, g_bed.place[k][0], g_bed.place[k][1], g_bed.place[k][2]);
                    const float u = g_underwater, ue = u * u * (3 - 2 * u);   // (under water, muffled with the rest)
                    if (ue > 0.001f) {
                        static float uw_lp[AmbientBed::kN];
                        for (uint32_t i = 0; i < n; ++i) {
                            float &x = pos_buf[(16 + k) * 4096 + i];
                            uw_lp[k] += (x - uw_lp[k]) * 0.15f;
                            x += (uw_lp[k] - x) * ue;
                        }
                    }
                }
        }
        const float ease = 1.0f / (0.25f * 32768.0f);
        const float width = q == 2 ? 1.2f : 1.0f;   // Cinematic: the music a little wider
        for (uint32_t i = 0; i < n; ++i) {
            g_underwater += std::clamp(want - g_underwater, -ease, ease);
            const float u = g_underwater * g_underwater * (3 - 2 * g_underwater);   // (smoothstep)
            const float *o = f0 + (size_t)i * 10;
            // the music by instrument: pads a gentle chorus and wider; bass a lift of the low end,
            // kept to the middle; percussion a touch of presence; each its own share of the room
            static Shelf bass_eq, perc_eq;
            static Chorus pad_chorus;
            static int eq_q = -1;
            if (eq_q != q) { bass_eq.set(true, 110.0f, q == 2 ? 5.0f : 3.0f); perc_eq.set(false, 5000.0f, q == 2 ? 3.0f : 2.0f); eq_q = q; }
            static const bool no_inst = std::getenv("SM64DS_NO_INSTRUMENT_FX") != nullptr;   // debugging
            float pl = o[2], pr = o[3], bl = o[4], br = o[5], cl = o[6], cr = o[7];
            static const bool bus_trace = std::getenv("SM64DS_BUS_TRACE") != nullptr;   // debugging: each bus's level
            if (bus_trace) {
                static double e[5]; static uint32_t cnt;
                for (int b = 0; b < 5; ++b) e[b] += o[b * 2] * o[b * 2] + o[b * 2 + 1] * o[b * 2 + 1];
                if (++cnt == 32768 * 4) {
                    std::fprintf(stderr, "buses: lead %.4f pad %.4f bass %.4f perc %.4f fx %.4f\n", std::sqrt(e[0] / cnt), std::sqrt(e[1] / cnt),
                                 std::sqrt(e[2] / cnt), std::sqrt(e[3] / cnt), std::sqrt(e[4] / cnt));
                    for (double &x : e) x = 0;
                    cnt = 0;
                }
            }
            if (!no_inst) {
                pad_chorus.run(pl, pr, q == 2 ? 0.45f : 0.3f);
                { const float mid = (pl + pr) * 0.5f, side = (pl - pr) * 0.5f * (q == 2 ? 1.6f : 1.35f); pl = mid + side; pr = mid - side; }
                bl = bass_eq.run(0, bl); br = bass_eq.run(1, br);
                { const float mid = (bl + br) * 0.5f, side = (bl - br) * 0.25f; bl = mid + side; br = mid - side; }
                cl = perc_eq.run(0, cl); cr = perc_eq.run(1, cr);
            }
            const float sk = q == 2 ? 1.5f : 1.0f;
            const float music_send = sk * ((o[0] + o[1]) * 0.1f + (pl + pr) * 0.2f + (bl + br) * 0.015f + (cl + cr) * 0.06f);
            float ml = o[0] + pl + bl + cl, mr = o[1] + pr + br + cr, el = o[8], er = o[9];
            g_steps_layer.weight = g_level_stage == 24 ? 1.7f : g_level_stage == 25 ? 0.6f : 1.0f;   // (THI: Mario a giant / tiny)
            g_steps_layer.run(el, er);
            el += bed_wind[i * 2]; er += bed_wind[i * 2 + 1];
            static const bool no_level = std::getenv("SM64DS_NO_LEVEL_SOUND") != nullptr;   // debugging
            if (!no_level && g_level_stage == 27) g_clockwork.run(lv.ttc_mode, q == 2 ? 0.2f : 0.14f, el, er);
            if (!no_level && g_level_stage == 16) g_sandwind.run(1.0f - g_room_encl, q == 2 ? 0.1f : 0.07f, el, er);
            // dynamics: the music glued -- a gentle compressor (above -14 dBFS, 1.6:1, Cinematic 2.5:1,
            // an 8 dB soft knee, 15 ms in, 300 ms out), so the loudest passages sit with the rest; and
            // the effects a little punchier -- each hit's start lifted against its own body
            static const bool no_dyn = std::getenv("SM64DS_NO_DYNAMICS") != nullptr;   // debugging
            if (!no_dyn) {
                static float c_env = 0, f_fast = 0, f_slow = 0;
                const float lvl = std::max(std::fabs(ml), std::fabs(mr));
                c_env += (lvl - c_env) * (lvl > c_env ? 0.002f : 0.0001f);
                // (only the loudest peaks: below -14 dBFS the music keeps its level against the effects -- at
                // -20 a loud score, HMC's pads, sank 2.4 dB under the game's own balance)
                const float db = 20.0f * std::log10(std::max(c_env, 1e-6f)), th = -14.0f, knee = 8.0f;
                const float ratio = q == 2 ? 2.5f : 1.6f;
                float over = db - th, gr = 0;
                if (over > knee / 2) gr = over * (1 - 1 / ratio);
                else if (over > -knee / 2) gr = (1 - 1 / ratio) * (over + knee / 2) * (over + knee / 2) / (2 * knee);
                const float cg = std::pow(10.0f, -gr / 20.0f);
                ml *= cg; mr *= cg;
                const float fl = std::fabs(el) + std::fabs(er);
                f_fast += (fl - f_fast) * (fl > f_fast ? 0.03f : 0.0015f);
                f_slow += (fl - f_slow) * 0.0006f;
                // (only a real hit: small, often-repeated ticks -- footsteps -- are not lifted)
                const float loud = std::clamp((f_fast - 0.08f) / 0.12f, 0.0f, 1.0f);
                const float punch = (q == 2 ? 0.35f : 0.15f) * loud * std::clamp(f_fast / std::max(f_slow, 1e-4f) - 1.0f, 0.0f, 1.5f);
                el *= 1.0f + punch; er *= 1.0f + punch;
            }
            static const char *stem_only = std::getenv("SM64DS_AUDIO_STEM");   // debugging: "music", "fx" (with the positioned) or "pos" alone
            if (stem_only) { if (stem_only[0] == 'm') el = er = 0; else if (stem_only[0] == 'p') ml = mr = el = er = 0; else ml = mr = 0; }
            if (width != 1.0f) { const float mid = (ml + mr) * 0.5f, side = (ml - mr) * 0.5f * width; ml = mid + side; mr = mid - side; }
            const float uml = lp_music.run(0, ml), umr = lp_music.run(1, mr), uel = lp_fx.run(0, el), uer = lp_fx.run(1, er);
            // ducking: the music dips a little while the effects are loud (the placed ones too), so a
            // voice or a crash cuts through -- quick to dip (10 ms), slow to come back (350 ms)
            float fx_level = std::fabs(el) + std::fabs(er);
            if (pos_active)
                for (int c = 0; c < 16; ++c)
                    if ((pos_active >> c) & 1) fx_level += std::fabs(pos_buf[c * 4096 + i]) * 1.4f;
            // (only for what stands out: the effects' level against their own last few seconds -- steady
            // background, Bob-ombs shuffling about, never ducks; a shout or a crash does)
            static float duck_env = 0, duck_bg = 0;
            duck_env += (fx_level - duck_env) * (fx_level > duck_env ? 0.003f : 0.000087f);
            duck_bg += (fx_level - duck_bg) * 0.000015f;   // (~2 s)
            static const float duck_depth = std::getenv("SM64DS_NO_DUCK") ? 0.0f : 1.0f;   // debugging
            const float over = duck_env - std::max(0.06f, duck_bg * 2.0f);
            const float duck = duck_depth * (q == 2 ? 0.44f : 0.29f) * std::clamp(over / 0.1f, 0.0f, 1.0f);
            static float duck_s = 0;
            duck_s += (duck - duck_s) * 0.002f;
            const float mg = (1.0f - 0.2f * u) * (1.0f - duck_s);   // (the music a touch quieter under water too)
            const float o_ml = (ml + (uml - ml) * u) * mg, o_mr = (mr + (umr - mr) * u) * mg;
            const float o_el = el + (uel - el) * u, o_er = er + (uer - er) * u;
            // into the room: the effects, the placed ones more when far or behind a wall, a little music
            float send = (o_el + o_er) * 0.5f + music_send * mg * (1 - u);
            if (pos_active)
                for (int c = 0; c < 22; ++c)
                    if ((pos_active >> c) & 1) send += pos_buf[c * 4096 + i] * pos_send[c];
            float wl = 0, wr = 0;
            g_room.run(send, wl, wr);
            static const bool wet_only = std::getenv("SM64DS_REVERB_ONLY") != nullptr;   // debugging: the reverb alone
            mixed[i * 2] = wet_only ? wl : o_ml + o_el + wl;
            mixed[i * 2 + 1] = wet_only ? wr : o_mr + o_er + wr;
        }
        g_amb.render(mixed.data(), n);   // the ambient sound mixed in
    }
    g_audio_clock += n;
    const float *s = mixed.data();
    // the positioned effects' places: camera space (camera units, 1/8 of the world's) as metres
    // (100 world units a metre), the listener at the camera facing -z; a wall between them and
    // the camera muffles them (eased)
    static float occl[16], occl_db[16] = {18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18};
    static float place[22][3];
    static float bed_place_dummy;
    (void)bed_place_dummy;
    if (q > 0) {
        struct PosInfo { uint32_t active; float x, y, z; uint32_t occluded, kind; float wx, wy, wz; };   // kind: 0 a thing, 1 player one, 2 a ghost
        const PosInfo *pinfo = reinterpret_cast<const PosInfo *>(job.pinfo);
        static const bool no_occl = std::getenv("SM64DS_NO_OCCLUSION") != nullptr;   // debugging
        static const bool no_paths = std::getenv("SM64DS_NO_PATHS") != nullptr;      // debugging: through the wall only
        struct LevelStateV { int32_t stage; uint32_t ttc_mode; uint32_t water_valid; float cam_depth, surface_y, cam_y; float view[12]; };
        const float *V = reinterpret_cast<const LevelStateV *>(job.level)->view;   // the camera (world / 8 -> camera units)
        auto to_world = [&](const float e[3], float w[3]) {   // camera space -> the world: R^T (e - t)
            for (int r = 0; r < 3; ++r) w[r] = (e[0] - V[9]) * V[r * 3] + (e[1] - V[10]) * V[r * 3 + 1] + (e[2] - V[11]) * V[r * 3 + 2];
        };
        auto to_cam = [&](const float w[3], float e[3]) {     // the world -> camera space: R w + t
            for (int c2 = 0; c2 < 3; ++c2) e[c2] = w[0] * V[c2] + w[1] * V[3 + c2] + w[2] * V[6 + c2] + V[9 + c2];
        };
        acoustics::Request reqs[16];
        int nreq = 0;
        const float zero[3] = {0, 0, 0};
        float cam_w[3];
        to_world(zero, cam_w);
        for (int c = 0; c < 16; ++c) {
            if (!pinfo[c].active) continue;
            const float k = 8.0f / 100.0f;
            float e[3] = {pinfo[c].x, pinfo[c].y, pinfo[c].z};
            const bool blocked = pinfo[c].occluded && !no_occl;
            // blocked: a way round, through an opening (acoustics.h), when there is one -- heard from
            // the opening, as far as the way is long, a little duller the sharper it turns
            acoustics::Path way;
            float through_db = q == 2 ? 26.0f : 18.0f;
            float gain_t = 1.0f;
            if (blocked && !no_paths && std::fabs(e[0]) < 1e5f) {
                float src_w[3];
                to_world(e, src_w);
                acoustics::Request &rq = reqs[nreq++];
                rq.id = c;
                for (int j = 0; j < 3; ++j) { rq.cam[j] = cam_w[j]; rq.src[j] = src_w[j]; }
                if (acoustics::path(c, way)) {
                    const float u[3] = {way.bend[0] - cam_w[0], way.bend[1] - cam_w[1], way.bend[2] - cam_w[2]};
                    const float lu = std::max(1e-3f, std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]));
                    const float app_w[3] = {cam_w[0] + u[0] / lu * way.length, cam_w[1] + u[1] / lu * way.length, cam_w[2] + u[2] / lu * way.length};
                    to_cam(app_w, e);
                    through_db = (3.0f + 9.0f * std::min(way.angle / 3.1415927f, 1.0f)) * (q == 2 ? 1.3f : 1.0f);
                    const float direct = std::sqrt(pinfo[c].x * pinfo[c].x + pinfo[c].y * pinfo[c].y + pinfo[c].z * pinfo[c].z);
                    gain_t = std::clamp(direct / std::max(way.length, 1.0f), 0.35f, 1.0f);
                }
            }
            place[c][0] = std::clamp(e[0] * k, -200.0f, 200.0f);
            place[c][1] = std::clamp(e[1] * k, -200.0f, 200.0f);
            place[c][2] = std::clamp(e[2] * k, -200.0f, 200.0f);
            // split screen VS: a player's own sounds from their screen's side (player 1's; in one game everyone's,
            // another player's already placed from their camera: kind 3 | player << 8)
            float pan[3];
            if (split_sound_part(job.split, pinfo[c].kind, pan) >= 0) {   // (the host's: core/audio/audio.h)
                const float d = std::max(0.5f, std::sqrt(place[c][0] * place[c][0] + place[c][1] * place[c][1] + place[c][2] * place[c][2]));
                const float pn = split_screen_pan(std::clamp(std::sin(std::atan2(place[c][0], -place[c][2])), -1.0f, 1.0f) * 0.5f + 0.5f, pan[0], pan[1]);
                const float az = std::asin(std::clamp((pn - 0.5f) * 2.0f, -1.0f, 1.0f)), el = pan[2] * 0.26f;   // (~15 degrees up or down)
                place[c][0] = d * std::sin(az) * std::cos(el);
                place[c][1] = d * std::sin(el);
                place[c][2] = -d * std::cos(az) * std::cos(el);
            }
            occl[c] += ((blocked ? 1.0f : 0.0f) - occl[c]) * 0.2f;
            occl_db[c] += (through_db - occl_db[c]) * 0.2f;
            g_path_gain[c] += (gain_t - g_path_gain[c]) * 0.2f;
            pos_occl[c] = occl[c] * occl_db[c] / (q == 2 ? 26.0f : 18.0f);   // (the room's share: by how muffled)
            if (g_out) {
                g_out->place(c, place[c][0], place[c][1], place[c][2]);
                g_out->occlude(c, -occl[c] * occl_db[c]);
            }
            static const bool ptrace = std::getenv("SM64DS_PATH_TRACE") != nullptr;   // debugging
            if (ptrace && blocked)
                std::fprintf(stderr, "path %d: %s, %.1f m (direct %.1f m), bend %.0f deg, muffle %.1f dB, gain %.2f\n", c, way.found ? "round" : "through the wall",
                             way.length * k, std::sqrt(pinfo[c].x * pinfo[c].x + pinfo[c].y * pinfo[c].y + pinfo[c].z * pinfo[c].z) * k,
                             way.angle * 57.3f, through_db, gain_t);
        }
        if (nreq) acoustics::request(reqs, nreq);
    }
    static std::vector<float> wav_mix;   // the file has no 3D: the positioned effects panned in, by direction
    if (!g_opt.wav.empty()) wav_mix.assign(mixed.begin(), mixed.end());
    if (!g_opt.wav.empty() && pos_active) {
        for (int c = 0; c < 6; ++c) for (int k = 0; k < 3; ++k) place[16 + c][k] = bed_place[c][k];
        for (int c = 0; c < 22; ++c) {
            if (!((pos_active >> c) & 1)) continue;
            const float az = std::atan2(place[c][0], -place[c][2]);   // 0 ahead, + right
            const float pn = std::clamp(std::sin(az), -1.0f, 1.0f) * 0.5f + 0.5f;
            const float gl = std::cos(pn * 1.5707963f), gr = std::sin(pn * 1.5707963f);
            const float og = c < 16 ? 1.0f - 0.6f * occl[c] : 1.0f;
            for (uint32_t i = 0; i < n; ++i) {
                wav_mix[i * 2] += pos_buf[c * 4096 + i] * gl * og;
                wav_mix[i * 2 + 1] += pos_buf[c * 4096 + i] * gr * og;
            }
        }
    }
    if (g_out) {
        g_ring.push(s, pos_buf, 4096, pos_active, n);
        static const char *force = std::getenv("SM64DS_FORCE_STAGE");   // debugging: hear a stage's reverb
        const int stage = force ? std::atoi(force) : static_cast<int>(static_cast<int32_t>(hdr[3]));
        if (stage != g_game_stage) {
            g_game_stage = stage;
            StageReverb rv = stage_reverb(stage);
            if (g_set.audio_quality == 0) rv.wet = 0;                       // Original: the DS had none
            else if (g_set.audio_quality == 2) rv.wet = std::min(rv.wet * 1.5f, 35.0f);   // Cinematic: more of the room
            const bool wet = g_reverb_on && rv.wet > 0;
            const bool bypass = !wet || g_set.audio_quality > 0;   // (Enhanced: the room's own, RoomReverb)
            g_out->set_reverb(rv.preset, wet, wet ? rv.wet : 0, bypass);
            if (std::getenv("SM64DS_AUDIO_METER"))
                std::fprintf(stderr, "sm64ds: stage %d: reverb %s %.0f%%\n", stage, bypass ? "off" : "on", rv.wet);
        }
    }
    if (!g_opt.wav.empty())
        for (uint32_t i = 0; i < n * 2; ++i) g_wav.push_back((int16_t)std::clamp(wav_mix[i] * 32767.0f, -32768.0f, 32767.0f));
}

}  // namespace sound

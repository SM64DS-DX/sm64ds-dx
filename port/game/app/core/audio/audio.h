// The app's own sound (core/audio/audio.cpp): what the rest of the app reads and sets. Portable C++.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>
#include "platform/platform.h"

namespace sound {

// ---- the output ---------------------------------------------------------------------------------------------
extern std::unique_ptr<plat::AudioOut> g_out;   // (null: no sound out)
extern bool g_audio_offline;            // SM64DS_AUDIO_RENDER=<file.wav> (batch): the whole output graph rendered offline
extern std::vector<int16_t> g_render;   // its 48 kHz stereo
extern bool g_reverb_on;                // V / --reverb 0/1
extern int g_spatial_pref;              // -1 follow the game's sound option, 0 stereo, 1 spatial
extern int g_game_stage;                // the stage the reverb was set for (-2: set it again)
bool spatial_wanted();
void audio_set_spatial(bool on);
void audio_apply_quality();             // the EQ by audio quality (Original flat, Enhanced, Cinematic)
void audio_start(int spatial_pref);
void audio_load_voices(bool now);        // the voice pack (addon_voices_dir) to the mixer: now, or on a queue (a menu change)
// one frame of the game's sound, taken on the game's thread and processed on the sound's own queue
void audio_frame();
void audio_drain();                     // (everything queued, processed)

// ---- ambient sound --------------------------------------------------------------------------------------------
// Made here, mixed into the game's own sound before it goes out (so through the same
// reverb, spatial staging, limiter, volume and --wav): thunder after the lightning,
// the storm's rain (muffled indoors), lava bubbling near lava, wind on the snow and in
// the desert, drips in the caves, a rustle running through grass. The renderer sets
// how much of each this frame (Ambience: none when off); all quiet but the thunder.
// The levels and the claps are set on the game's and the renderer's threads and read on the sound thread:
// each level is atomic and render() reads them all once, at the start of its block; claps go through a
// short queue under clap_mu (render takes them at the start of its block, as it found them before).
struct Ambience {
    struct Level {   // one level: stored by the renderer, read by the sound thread
        std::atomic<float> v;
        Level(float x = 0) : v(x) {}
        Level &operator=(float x) { v.store(x, std::memory_order_release); return *this; }
        float get() const { return v.load(std::memory_order_acquire); }
    };
    // set by the renderer, 0..1 (rain is set after the rain's recording is loaded: its release publishes rec)
    Level rain = 0, rain_muffle = 0, thunder_muffle = 0, wind = 0, wind_dry = 0, lava = 0, drips = 0, rustle = 0;
    Level rush = 0;   // a cannon flight's wind rushing past (Graphics -> Cannon flight: core/scene/flight), by its speed
    // lowered with the game's music: while a message is up or the game is paused it lowers its music
    // by about 8 dB (Whomp's Fortress, Lakitu's message: RMS 0.056 -> 0.023), and the ambience with
    // it -- a Toad's words in the castle's basement left the drips at full volume over a hushed tune
    Level duck = 1;
    float duck_s = 1;
    // thunder: claps queued (samples to wait, strength 0..1) -- by the renderer into clap_in (queue_clap), taken
    // into claps (the sound thread's own) at the start of each block
    struct Clap { int64_t wait; float amp; };
    std::vector<Clap> claps;
    std::mutex clap_mu;
    std::vector<Clap> clap_in;   // (under clap_mu)
    std::vector<Clap> clap_take; // (the sound thread's: clap_in swapped out)
    void queue_clap(int64_t wait, float amp) { std::lock_guard<std::mutex> l(clap_mu); clap_in.push_back({wait, amp}); }
    // the synthesis's state
    uint32_t rng = 0x9E3779B9u;
    float rain_lp = 0, rain_hp = 0, rain_mlp = 0, rain_lp2 = 0, rain_r1 = 0, rain_r2 = 0, rain_r3 = 0;
    float drop_env[2] = {0, 0}, drop_sm[2] = {0, 0}, drop_bl[2] = {0, 0}, drop_bh[2] = {0, 0}, wobble = 0, wobble_lp = 0;
    float wash_f[2][4] = {}, pat_f[2][3] = {};   // the rain's steeper low-passes (one-poles in a row)
    double rain_t = 0;
    float wind_a = 0, wind_b = 0, wind_g = 0, brown = 0, lava_lp = 0, rust_lp = 0, rust_hp = 0;
    float rain_s = 0, wind_s = 0, lava_s = 0, rust_s = 0;   // smoothed levels
    float rush_s = 0, rush_a[2] = {}, rush_b[2] = {}, rush_t = 0;
    // the rain as recorded (sounds/rain/), at 32768 Hz, looped seamlessly;
    // when there is one it stands in for the synthesised rain
    std::vector<float> rec[2];
    double rec_pos = 0;
    std::vector<std::array<std::vector<float>, 2>> thunder_rec;   // sounds/thunder: claps as recorded (one at random a strike)
    float clap_hp = 0, clap_lp = 0, boom_lp = 0, boom_lp2 = 0, crackle = 0;
    float rec_mlp[2] = {0, 0}, rec_mlp2[2] = {0, 0};
    double gust_t = 0;
    struct Voice { int kind; double t; float f0, amp, pan, len; };   // 1 lava plop, 2 drip, 3 thunder rumble, 4 thunder crack
    std::vector<Voice> voices;
    float thunder_lp = 0, thunder_lp2 = 0, crack_hp = 0;
    float thunder_m_s = 0, thunder_mlp[2][2] = {};   // indoors: the thunder through the walls (smoothed, its low-passes)
    float noise() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (float)(int32_t)rng / 2147483648.0f; }
    float uni() { return noise() * 0.5f + 0.5f; }
    void render(float *out, uint32_t n) {   // added into out (stereo, interleaved)
        // this block's levels, read once (the renderer may set them as it runs); the names as the members',
        // so the synthesis below reads these
        const float rain = this->rain.get(), rain_muffle = this->rain_muffle.get(), thunder_muffle = this->thunder_muffle.get();
        const float wind = this->wind.get(), wind_dry = this->wind_dry.get(), lava = this->lava.get(), drips = this->drips.get();
        const float rustle = this->rustle.get(), rush = this->rush.get(), duck = this->duck.get();
        {   // the claps queued since the last block (swapped out under the lock, added to claps after it)
            {
                std::lock_guard<std::mutex> l(clap_mu);
                clap_in.swap(clap_take);
            }
            if (!clap_take.empty()) { claps.insert(claps.end(), clap_take.begin(), clap_take.end()); clap_take.clear(); }
        }
        const float sr = 32768.0f, dt = 1.0f / sr;
        auto lp = [&](float &st, float x, float hz) { st += (x - st) * std::min(1.0f, 6.2832f * hz * dt); return st; };
        // new events this block
        const float block = n * dt;
        if (lava > 0.01f && uni() < block * 3.5f * lava) voices.push_back({1, 0, 60 + 90 * uni(), (0.5f + 0.5f * uni()) * lava, noise() * 0.6f, 0.16f});
        if (drips > 0.01f && uni() < block * 0.45f * drips) voices.push_back({2, 0, 1300 + 1300 * uni(), (0.6f + 0.4f * uni()) * drips, noise() * 0.8f, 0.18f});
        for (auto &c : claps) {
            c.wait -= n;
            if (c.wait <= 0 && c.amp > 0) {
                // the lightning's clap, as it strikes: a recording when there are some (sounds/thunder),
                // else a sharp crack, its crackle and a short low boom (no long rumble)
                if (!thunder_rec.empty()) {
                    const int k = (int)(uni() * thunder_rec.size()) % (int)thunder_rec.size();
                    voices.push_back({7, 0, (float)k, c.amp, noise() * 0.3f, (float)(thunder_rec[k][0].size() / 32768.0)});
                } else
                    voices.push_back({6, 0, 0, c.amp, noise() * 0.3f, 1.4f});
                c.amp = 0;
            }
        }
        claps.erase(std::remove_if(claps.begin(), claps.end(), [](const Clap &c) { return c.amp <= 0; }), claps.end());
        // SM64DS_AMB_ONLY=rain|wind|thunder|lava|drips|rustle (debugging): that part of the ambience alone
        static const char *only = std::getenv("SM64DS_AMB_ONLY");
        auto part = [&](const char *nm) { return !only || std::strcmp(only, nm) == 0 ? 1.0f : 0.0f; };
        const float k_rain = part("rain"), k_wind = part("wind"), k_thunder = part("thunder"), k_lava = part("lava"), k_drips = part("drips"), k_rust = part("rustle");
        const float k_rush = part("rush");
        for (uint32_t i = 0; i < n; ++i) {
            rain_s += (rain - rain_s) * 0.0002f; wind_s += (wind - wind_s) * 0.0001f; lava_s += (lava - lava_s) * 0.0002f; rust_s += (rustle - rust_s) * 0.002f;
            float L = 0, R = 0, TL = 0, TR = 0;   // T: the thunder, muffled indoors below
            if (rain_s > 0.001f && !rec[0].empty()) {
                // the recording: outdoors as it is; indoors (the mansion) low and muffled, through the walls
                const size_t len = rec[0].size();
                const size_t k = (size_t)rec_pos % len;
                rec_pos += 1.0;
                for (int ch = 0; ch < 2; ++ch) {
                    const float x = rec[ch][k];
                    const float m = lp(rec_mlp2[ch], lp(rec_mlp[ch], x, 500), 500);
                    const float v = k_rain * rain_s * ((1 - rain_muffle) * x + rain_muffle * 0.75f * m);
                    (ch ? R : L) += v;
                }
            } else if (rain_s > 0.001f) {
                // rain: a soft dark wash (each side its own, swelling and easing over seconds), and
                // a patter of separate drops -- a few hundred a second, each a short tick of its own
                // size and place (in the mansion: the wash alone, low and muffled)
                // noise only (no pitched tones: they chirped like crickets) and no instant onsets
                // (they crackled): the wash, its loudness wandering a little, and each side's
                // patter -- a band of noise swelled softly by every drop that lands
                rain_t += dt;
                const float swell = 0.65f + 0.2f * std::sin((float)rain_t * 0.41f) + 0.15f * std::sin((float)rain_t * 0.97f + 2.1f);
                wobble = lp(wobble_lp, noise(), 6);   // slow random wander
                // the wash: four one-poles at 1.3 kHz in a row (24 dB an octave: no hiss up top)
                const float wl = noise(), wr = noise();
                float washl = wl, washr = wr;
                for (int k = 0; k < 4; ++k) { washl = lp(wash_f[0][k], washl, 1300); washr = lp(wash_f[1][k], washr, 1300); }
                washl -= lp(rain_hp, washl, 150); washr -= lp(rain_r3, washr, 150);
                const float out_g = (1 - rain_muffle) * 0.03f * swell * (1 + 3.0f * wobble), in_g = rain_muffle * 0.04f;
                const float mu = lp(rain_mlp, (wl + wr) * 0.5f, 450);
                float pat[2] = {0, 0};
                if (rain_muffle < 0.5f)
                    for (int ch = 0; ch < 2; ++ch) {
                        if (uni() < 90.0f * swell * dt) drop_env[ch] += 0.4f + 0.6f * uni() * uni();
                        drop_env[ch] *= std::exp(-dt / 0.02f);                       // each drop fades in ~20 ms
                        const float env = lp(drop_sm[ch], drop_env[ch], 120);           // ... and rises softly (~1 ms)
                        float w = noise();
                        for (int k = 0; k < 3; ++k) w = lp(pat_f[ch][k], w, 1500);   // 18 dB an octave over 1.5 kHz
                        const float band = w - lp(drop_bh[ch], w, 400);
                        pat[ch] = band * env * 0.06f;
                    }
                L += rain_s * (washl * out_g + mu * in_g + pat[0]); R += rain_s * (washr * out_g + mu * in_g + pat[1]);
            }
            if (wind_s > 0.001f) {   // wind: band-passed noise swelling in slow gusts
                gust_t += dt;
                const float gust = 0.45f + 0.35f * std::sin((float)gust_t * 0.37f) + 0.2f * std::sin((float)gust_t * 0.91f + 1.3f);
                const float w = noise();
                const float band = lp(wind_a, w, wind_dry > 0.5f ? 1400 : 700) - lp(wind_b, w, 180);
                const float v = k_wind * band * wind_s * gust * gust * 0.16f;
                L += v * (0.8f + 0.2f * std::sin((float)gust_t * 0.23f)); R += v * (0.8f - 0.2f * std::sin((float)gust_t * 0.23f));
            }
            rush_s += (rush - rush_s) * 0.0004f;   // (~80 ms: with the flight, quickly gone on landing)
            if (rush_s > 0.0005f) {   // a cannon flight's wind rushing past the ears: noise in a band that rises with the
                                      // speed, each side its own, a slow flutter -- a whoosh, not a hiss
                rush_t += dt;
                const float hi = 450.0f + 2400.0f * rush_s, lo = 110.0f + 260.0f * rush_s;
                for (int ch = 0; ch < 2; ++ch) {
                    const float w = noise();
                    const float band = lp(rush_a[ch], w, hi) - lp(rush_b[ch], w, lo);
                    const float flutter = 0.82f + 0.18f * std::sin(rush_t * (5.3f + 1.7f * ch) + ch * 1.9f);
                    (ch ? R : L) += k_rush * band * rush_s * flutter * 0.2f;
                }
            }
            if (lava_s > 0.001f) {   // lava: a low rumble under the plops
                brown = brown * 0.998f + noise() * 0.02f;
                const float v = k_lava * lp(lava_lp, brown, 110) * lava_s * 0.04f;
                L += v; R += v;
            }
            if (rust_s > 0.001f) {   // grass parting: a soft swish
                const float w = noise();
                const float v = k_rust * (lp(rust_lp, w, 6000) - lp(rust_hp, w, 1800)) * rust_s * 0.05f;
                L += v; R += v;
            }
            for (auto &v : voices) {
                const float t = (float)v.t;
                float x = 0;
                if (v.kind == 1) {        // a lava plop: a low tone falling, quickly gone
                    const float f = v.f0 * (1 - 0.35f * t / v.len);
                    x = std::sin(6.2832f * f * t) * std::exp(-t * 22) * 0.09f * v.amp;
                } else if (v.kind == 2) { // a drip: a bright tone dropping a little, a ringing tail
                    const float f = v.f0 * (1 - 0.15f * std::min(t / 0.06f, 1.0f));
                    x = std::sin(6.2832f * f * t) * std::exp(-t * 26) * 0.07f * v.amp;
                } else if (v.kind == 3) { // thunder: a low rumble rolling, swelling and fading
                    brown = brown * 0.999f + noise() * 0.03f;
                    const float r = lp(thunder_lp2, lp(thunder_lp, brown, 140), 90);
                    const float env = std::min(t / 0.25f, 1.0f) * std::exp(-t * (1.1f - 0.4f * v.amp)) *
                                      (0.7f + 0.3f * std::sin(t * 7.0f + v.f0) * std::sin(t * 2.3f));
                    x = r * env * 1.6f * v.amp;
                } else if (v.kind == 5) { // a raindrop: a tiny tick, ringing a moment at its own pitch
                    x = std::sin(6.2832f * v.f0 * t) * std::exp(-t * 260) * 0.05f * v.amp + noise() * std::exp(-t * 900) * 0.012f * v.amp;
                } else if (v.kind == 6) { // the lightning's clap
                    const float w = noise();
                    const float hp = w - lp(clap_hp, w, 700);
                    // the crack: a hard broadband snap; then a crackle of sparse, fading snaps
                    float crack = hp * std::exp(-t * 38) * 1.1f;
                    if (t < 0.45f && uni() < 40.0f * dt * (1 - t / 0.45f)) crackle = 0.9f * (1 - t / 0.45f);
                    crackle *= std::exp(-dt * 220);
                    crack += hp * crackle * 0.8f;
                    // the boom: a short low thump under it, gone in about a second
                    brown = brown * 0.995f + noise() * 0.08f;
                    const float b = lp(boom_lp2, lp(boom_lp, brown, 160), 110);
                    const float benv = std::min(t / 0.015f, 1.0f) * std::exp(-t * 3.2f);
                    x = (crack + b * benv * 3.0f) * 0.5f * v.amp;
                } else if (v.kind == 7) { // a recorded clap
                    const auto &r = thunder_rec[(int)v.f0];
                    const size_t k = (size_t)(t * 32768.0);
                    if (k < r[0].size()) { TL += r[0][k] * v.amp * k_thunder; TR += r[1][k] * v.amp * k_thunder; }
                    x = 0;
                } else if (v.kind == 4) { // a near strike's crack
                    const float w = noise();
                    x = (w - lp(crack_hp, w, 900)) * std::exp(-t * 9) * 0.35f * v.amp;
                }
                {   // which part a voice is: 1 lava plop, 2 and 5 drips, 3, 4, 6, 7 thunder
                    const float k = v.kind == 1 ? k_lava : (v.kind == 2 || v.kind == 5) ? k_drips : k_thunder;
                    x *= k;
                }
                const bool th = v.kind == 3 || v.kind == 4 || v.kind == 6;
                (th ? TL : L) += x * (1 - v.pan); (th ? TR : R) += x * (1 + v.pan);
                v.t += dt;
            }
            // Indoors (the mansion) the thunder comes through the walls: a dull, distant thud --
            // low-passed and well down (much quieter inside), eased over a second as
            // Mario goes in or out, a clap already rolling included
            thunder_m_s += (thunder_muffle - thunder_m_s) * (dt / 0.6f);
            for (int ch = 0; ch < 2; ++ch) {
                float &t = ch ? TR : TL;
                const float m = lp(thunder_mlp[ch][1], lp(thunder_mlp[ch][0], t, 220), 220);
                t = (1 - thunder_m_s) * t + thunder_m_s * 0.22f * m;
            }
            L += TL; R += TR;
            duck_s += (duck - duck_s) * (dt / 0.25f);   // eased over about a quarter of a second, as the music's fade
            L *= duck_s; R *= duck_s;
            out[i * 2] += L;
            out[i * 2 + 1] += R;
        }
        voices.erase(std::remove_if(voices.begin(), voices.end(), [](const Voice &v) { return v.t > v.len; }), voices.end());
    }
};
extern Ambience g_amb;
void load_thunder_recordings();         // sounds/thunder
void load_rain_recording();             // sounds/rain
float storm_flash(double d);            // a strike's light d seconds after it starts
double storm_last_strike(double tt);    // Big Boo's Haunt's lightning: the start of the latest strike at or before tt (s)

// ---- the ambient bed's world (the renderer's, each drawn frame; the sound thread's, each sound frame) ----
// What the camera has around it that sounds: the nearest point of flat water, of falling water, of lava
// and of flames (camera space, camera units -- the placed sounds' space -- and how much of each lies
// near), and the trees nearest (for birdsong). Filled by the renderer from the frame's triangles, before
// they are culled (a waterfall behind the camera is heard as well).
struct AmbientScene {
    struct Src { bool has = false; float p[3] = {}, d = 1e9f, amount = 0; };
    Src water, fall, lava, fire;
    float trees[4][3] = {};
    int ntrees = 0;
    float tree_d[4] = {1e9f, 1e9f, 1e9f, 1e9f};
    bool valid = false;
};
extern std::mutex g_ambient_mu;
extern AmbientScene g_ambient_scene;    // (the last whole frame's; under g_ambient_mu)
// the point of a triangle nearest the origin (camera space): for how far its sound is, and from where
void tri_nearest_origin(const float a[3], const float b[3], const float c[3], float out[3]);

}  // namespace sound

// The host's (core/app/session.cpp): split screen's parts as the sounds need them -- taken on the game's thread with
// each frame's sound (AudioJob), so the sound thread reads this copy and never the session's globals
struct SplitSoundMap {
    int split = 0, players = 0, coop_n = 0;     // g_opt.split, local_players(), g_coop_n
    int coop_lead[4] = {}, part_player[4] = {}; // g_coop_lead, g_part_player
    float pans[4][3] = {};                      // g_split_pans
};
void split_sound_map(SplitSoundMap &m);   // now's (the game's thread)
// the part of the window (0-3) a placed sound of this kind comes from (the game's: 1 player one, 3 | player << 8
// another player's), and that part's place for its sounds in pan: across the stereo (0 left .. 1 right, from and to)
// and its row (-1 bottom, 0 the whole height, 1 top); -1: none (one screen)
int split_sound_part(const SplitSoundMap &m, uint32_t kind, float pan[3]);

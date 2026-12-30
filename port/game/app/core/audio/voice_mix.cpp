// The voices mixed by the host, on its own core (Enhanced with the Mac's sound processing): the game's
// sound driver (port/game/snd7.cpp) keeps the sequencing and hands over snapshots of every voice
// (snd7::MixFrame: at each frame's start and after each driver tick); this plays them -- the same
// band-limited playback, prepared waves (decoded, hiss lowered, faults mended), PolyBLEP squares,
// top end, eased volumes, fade-outs, buses and placed streams as the driver's own mixer, whose code
// for each is copied here as it is (port/tools: regenerate with the script in the commit, don't edit
// the copied parts by hand). Reads the waves straight from the guest's memory.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "core/audio/voice_mix.h"

namespace vmix {
namespace {

const uint8_t *g_base;
// the wave being prepared, as the game thread copied it when its voice started (the game moves on;
// its memory may hold another wave by the time this thread reads it)
const uint8_t *g_src;
uint32_t g_src_addr, g_src_len;
inline uint8_t rd8(uint32_t a) {
    const uint32_t i = a - g_src_addr;
    return g_src && i < g_src_len ? g_src[i] : g_base[a];
}
inline uint16_t rd16(uint32_t a) { return static_cast<uint16_t>(rd8(a) | (rd8(a + 1) << 8)); }
constexpr int kRate = 32768;
int g_quality = 1;

// a voice: what the copied code reads, and its playback
struct Channel {
    uint32_t serial = 0, data = 0, loop_start = 0, end = 0;
    int type = 0, format = 0, duty = 0, cat = 0, player = -1;
    bool on = false, loop = false, raw = false, wrapped = false, music = false, ended = false;
    double pos = 0, step = 0, phase = 0;
    uint16_t lfsr = 0x7FFF;
    float gain_l = 0, gain_r = 0;
    std::shared_ptr<const std::vector<int16_t>> decoded;
    std::shared_ptr<const std::vector<uint8_t>> src;   // its wave's bytes (from data), as copied
    std::shared_ptr<const HdClip> hd;                  // the voice pack's clip in its place (Enhanced)
};

const int kAdpcmIndex[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
const int16_t kAdpcmStep[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
    4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
    22385, 24623, 27086, 29794, 32767};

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
    g_src = c.src ? c.src->data() : nullptr;
    g_src_addr = c.data;
    g_src_len = c.src ? static_cast<uint32_t>(c.src->size()) : 0;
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
    const uint32_t ip = static_cast<uint32_t>(c.pos);
    if (c.hd && ip < c.end) {   // the voice pack's clip: read at its own rate, the same band-limited way
        const HdClip &h = *c.hd;
        const double hp = c.pos * h.ratio, hstep = c.step * h.ratio;
        const int64_t hi = static_cast<int64_t>(hp), n = static_cast<int64_t>(h.s.size());
        static const float *kt = sinc_table();
        const float fr = static_cast<float>(hp - hi);
        const float fc = std::max(0.25f, hstep > 1 ? static_cast<float>(1.0 / hstep) : 1.0f);
        const int half = static_cast<int>(std::ceil(kZ / fc));
        float acc = 0;
        for (int k = 1 - half; k <= half; ++k) {
            const int64_t i = hi + k;
            if (i >= 0 && i < n) acc += h.s[static_cast<size_t>(i)] * kernel(kt, (k - fr) * fc);
        }
        c.pos += c.step;
        return acc * fc;
    }
    if (ip >= c.end) {
        if (!c.loop || c.end <= c.loop_start) { c.on = false; c.ended = true; return 0; }
        const double over = c.pos - c.end;
        c.pos = c.loop_start + std::fmod(over, static_cast<double>(c.end - c.loop_start));
        c.wrapped = true;
        return sample(c);
    }
    float v;
    {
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
    }
    c.pos += c.step;
    return v;
}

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
    float ext_step = 0;
    Hp2 ext_a, ext_b;
    float soft = 0;
};
constexpr int kBuses = 5, kVoices = 48;
constexpr float kEase = 0.03f, kTailFade = 0.97f;
Channel g_ch[kVoices];
Voice g_voice[kVoices];
float g_tail[5][2];

// the voice pack (set_hd_voices): taken once a mix, so a change lands between frames
std::mutex g_hd_lock;
std::shared_ptr<const HdVoices> g_hd_set, g_hd;
std::shared_ptr<const HdClip> hd_clip(const Channel &c) {
    if (!g_hd || g_quality == 0 || c.type != 1 || c.format != 2 || c.loop || !c.src) return nullptr;
    const std::vector<uint8_t> &b = *c.src;
    const uint32_t len = 4 + c.end / 2;   // the header and the data, as in the ROM
    if (b.size() < len || std::find(g_hd->lengths.begin(), g_hd->lengths.end(), len) == g_hd->lengths.end()) return nullptr;
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = 0; i < len; ++i) h = (h ^ b[i]) * 1099511628211ull;
    const auto it = g_hd->by_hash.find(h);
    static const bool trace = std::getenv("SM64DS_VOICE_TRACE") != nullptr;   // debugging: each voice pack clip played
    if (trace) std::fprintf(stderr, "vmix: wave %08x (%u bytes, hash %016llx) %s\n", c.data, len, (unsigned long long)h,
                            it == g_hd->by_hash.end() ? "not in the voice pack" : "-> the voice pack's clip");
    return it == g_hd->by_hash.end() ? nullptr : it->second;
}
// a voice as the driver had it at a snapshot: a new one (its serial) starts from its wave's beginning
const WaveCopies *g_waves;
void apply(const snd7::VoiceSnap &s, Channel &c) {
    if (!s.on || s.raw) { c.on = false; return; }   // (the ARM9's own rings -- the capture effect's playback -- are not ours)
    if (s.serial != c.serial) {
        c = Channel();
        c.serial = s.serial; c.data = s.data; c.loop_start = s.loop_start; c.end = s.end;
        c.type = s.type; c.format = s.format; c.duty = s.duty; c.cat = s.cat; c.player = s.player;
        c.loop = s.loop; c.music = s.music; c.on = true;
        if (g_waves) if (auto it = g_waves->find(s.serial); it != g_waves->end()) c.src = it->second;
        c.hd = hd_clip(c);
    }
    if (c.ended) { c.on = false; return; }
    c.gain_l = s.gain_l; c.gain_r = s.gain_r; c.step = s.step;
}

}  // namespace

void set_hd_voices(std::shared_ptr<const HdVoices> v) {
    std::lock_guard<std::mutex> l(g_hd_lock);
    g_hd_set = std::move(v);
}

void mix(const uint8_t *guest, const snd7::MixFrame &mf, const WaveCopies &waves, int quality, float *buses, float *pos, uint16_t &active) {
    { std::lock_guard<std::mutex> l(g_hd_lock); g_hd = g_hd_set; }
    g_base = guest;
    g_waves = &waves;
    g_quality = quality;
    active = 0;
    const uint32_t n = std::min<uint32_t>(mf.frames, 4096);
    std::memset(buses, 0, sizeof(float) * 10 * n);
    for (int p = 0; p < 16; ++p) std::memset(pos + p * 4096, 0, sizeof(float) * n);
    static const bool no_ext = std::getenv("SM64DS_NO_TOPEND") != nullptr;   // debugging
    uint32_t seg = 0;
    if (mf.nseg) for (int k = 0; k < kVoices; ++k) apply(mf.v[0][k], g_ch[k]);
    for (uint32_t i = 0; i < n; ++i) {
        while (seg + 1 < mf.nseg && mf.seg_at[seg + 1] <= i) {
            ++seg;
            for (int k = 0; k < kVoices; ++k) apply(mf.v[seg][k], g_ch[k]);
        }
        const uint16_t placed = mf.nseg ? mf.positioned[seg] : 0;
        float stem[5][2] = {};
        for (int k = 0; k < kVoices; ++k) {
            Channel &c = g_ch[k];
            Voice &vs = g_voice[k];
            if ((!c.on || c.serial != vs.serial) && (vs.last_l != 0 || vs.last_r != 0)) {
                g_tail[vs.bus][0] += vs.last_l;
                g_tail[vs.bus][1] += vs.last_r;
                vs.last_l = vs.last_r = 0;
            }
            if (!c.on) continue;
            if (c.serial != vs.serial) {
                vs.serial = c.serial;
                vs.gl = vs.gr = 0;
                vs.ext_step = 0;
                vs.soft = 0;
                vs.bus = !c.music ? 4 : c.cat;
            }
            if (c.gain_l == 0 && c.gain_r == 0 && c.type != 1 && vs.gl == 0 && vs.gr == 0) continue;
            float s = sample(c);
            if (!no_ext && vs.bus <= 3 && vs.bus != 2 && c.type == 1 && c.step > 0.05 && c.step < 0.9) {
                if (std::fabs(c.step - vs.ext_step) > vs.ext_step * 0.02) {
                    const float limit = static_cast<float>(c.step * kRate / 2);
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
            if (!no_soft && vs.bus == 4 && c.type == 1 && !c.hd) {   // (a voice pack clip has its own top: not dulled)
                const float fc = std::min(static_cast<float>(c.step) * 16384.0f, 15000.0f);
                vs.soft += (s - vs.soft) * (1.0f - std::exp(-6.2831853f * fc / 32768.0f));
                s = vs.soft;
            }
            vs.gl += (c.gain_l - vs.gl) * kEase;
            vs.gr += (c.gain_r - vs.gr) * kEase;
            if (std::fabs(vs.gl) < 1e-6f && c.gain_l == 0) vs.gl = 0;
            if (std::fabs(vs.gr) < 1e-6f && c.gain_r == 0) vs.gr = 0;
            const float sl = s * vs.gl, sr = s * vs.gr;
            vs.last_l = c.on ? sl : 0;
            vs.last_r = c.on ? sr : 0;
            if (vs.bus == 4 && c.player >= 0 && ((placed >> (c.player & 15)) & 1)) {   // a placed effect: its own stream, mono
                pos[(c.player & 15) * 4096 + i] += s * (vs.gl + vs.gr) * 0.7071f * 0.6f;
                active |= static_cast<uint16_t>(1u << (c.player & 15));
                continue;
            }
            stem[vs.bus][0] += sl;
            stem[vs.bus][1] += sr;
        }
        float *o = buses + i * 10;
        for (int m = 0; m < kBuses; ++m) {
            for (int e = 0; e < 2; ++e) {
                stem[m][e] += g_tail[m][e];
                g_tail[m][e] *= kTailFade;
                if (std::fabs(g_tail[m][e]) < 1e-6f) g_tail[m][e] = 0;
            }
            o[m * 2] = stem[m][0] * 0.6f;
            o[m * 2 + 1] = stem[m][1] * 0.6f;
        }
    }
}

void wave_copies(const uint8_t *guest, const snd7::MixFrame &mf, WaveCopies &out) {
    static uint32_t seen[48];   // each channel's last serial handed on
    struct Known { uint64_t sum; std::shared_ptr<const std::vector<uint8_t>> bytes; };
    static std::unordered_map<uint64_t, Known> known;   // by (place, length, kind)
    for (uint32_t g = 0; g < mf.nseg; ++g)
        for (int k = 0; k < 48; ++k) {
            const snd7::VoiceSnap &v = mf.v[g][k];
            if (!v.on || v.raw || v.type != 1 || v.serial == seen[k]) continue;
            seen[k] = v.serial;
            const uint32_t len = v.format == 0 ? v.end : v.format == 1 ? v.end * 2 : 4 + (v.end + 1) / 2;
            if (!len || len > (8u << 20)) continue;
            const uint8_t *b = guest + v.data;
            uint64_t sum = 1469598103934665603ull;   // (its start and its end: a wave replaced in place shows)
            for (uint32_t i = 0; i < std::min<uint32_t>(len, 512); ++i) sum = (sum ^ b[i]) * 1099511628211ull;
            for (uint32_t i = len > 64 ? len - 64 : 0; i < len; ++i) sum = (sum ^ b[i]) * 1099511628211ull;
            const uint64_t key = static_cast<uint64_t>(v.data) << 32 ^ static_cast<uint64_t>(len) << 2 ^ v.format;
            Known &kn = known[key];
            if (!kn.bytes || kn.sum != sum) { kn.bytes = std::make_shared<const std::vector<uint8_t>>(b, b + len); kn.sum = sum; }
            out[v.serial] = kn.bytes;
            if (known.size() > 4096) known.clear();
        }
}

}  // namespace vmix

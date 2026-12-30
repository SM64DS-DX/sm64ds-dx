// --wav (wav.h).
#include "core/audio/wav.h"

#include <cstdio>
#include <cstring>

std::vector<int16_t> g_wav;

void write_wav(const std::string &path, uint32_t rate) {
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t data = static_cast<uint32_t>(g_wav.size() * 2);
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + data); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(2); u32(rate); u32(rate * 4); u16(4); u16(16);
    std::fwrite("data", 1, 4, f); u32(data);
    std::fwrite(g_wav.data(), 2, g_wav.size(), f);
    std::fclose(f);
}

bool read_wav(const std::string &path, std::vector<float> &mono, uint32_t &rate) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> b;
    uint8_t chunk[65536];
    for (size_t n; (n = std::fread(chunk, 1, sizeof chunk, f)) > 0;) b.insert(b.end(), chunk, chunk + n);
    std::fclose(f);
    auto u16 = [&](size_t o) { return static_cast<uint32_t>(b[o] | b[o + 1] << 8); };
    auto u32 = [&](size_t o) { return u16(o) | u16(o + 2) << 16; };
    if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVE", 4) != 0) return false;
    uint32_t fmt = 0, channels = 0, bits = 0;
    for (size_t o = 12; o + 8 <= b.size();) {
        const uint32_t len = u32(o + 4);
        const size_t body = o + 8, end = std::min(b.size(), body + len);
        if (std::memcmp(b.data() + o, "fmt ", 4) == 0 && len >= 16) {
            fmt = u16(body); channels = u16(body + 2); rate = u32(body + 4); bits = u16(body + 14);
            if (fmt == 0xFFFE && len >= 26) fmt = u16(body + 24);   // WAVE_FORMAT_EXTENSIBLE: its subformat
        } else if (std::memcmp(b.data() + o, "data", 4) == 0 && channels) {
            const bool f32 = fmt == 3 && bits == 32, i16 = fmt == 1 && bits == 16;
            if (!f32 && !i16) return false;
            const size_t frame = channels * (bits / 8), n = (end - body) / frame;
            mono.assign(n, 0.0f);
            for (size_t i = 0; i < n; ++i) {
                float s = 0;
                for (uint32_t c = 0; c < channels; ++c) {
                    const size_t at = body + i * frame + c * (bits / 8);
                    if (f32) { float v; std::memcpy(&v, b.data() + at, 4); s += v; }
                    else s += static_cast<int16_t>(u16(at)) / 32768.0f;
                }
                mono[i] = s / static_cast<float>(channels);
            }
            return true;
        }
        o = body + len + (len & 1);
    }
    return false;
}

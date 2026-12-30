// The 2D pack makers' dumps (core/pack/pack.h): SM64DS_OAM_DUMP and SM64DS_AFFINE_SURVEY.
#include "core/pack/pack.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include "core/game/guest.h"

namespace pack {

// For the 2D pack's makers: every distinct sprite the game draws -- where its
// tiles are, its shape, palette, and its 8x8 tiles' pack keys in sprite order
// (row-major, unflipped), and where on which screen it is (so sprites that
// meet on screen can be treated as one picture) -- so the pack can upscale
// whole graphics, not lone tiles. SM64DS_OAM_DUMP names the TSV; it is
// written as the game runs, a row per distinct sprite and place.
void oam_dump(uint32_t frame) {
    // SM64DS_OAM_FRAME=N: only frame N, every visible sprite (a snapshot of one scene)
    static const int only = std::getenv("SM64DS_OAM_FRAME") ? std::atoi(std::getenv("SM64DS_OAM_FRAME")) : -1;
    if (only >= 0 && (int)frame != only) return;
    static FILE *f = nullptr;
    static std::unordered_map<std::string, bool> seen;
    if (!f) {
        f = std::fopen(std::getenv("SM64DS_OAM_DUMP"), "w");
        if (!f) return;
        std::fprintf(f, "engine\tframe\tchar_addr\tw_tiles\th_tiles\tbpp\tmapping\tpal_addr\tcolours\thflip\tvflip\taffine\tkeys"
                        "\tscreen\tx\ty\toam_index\tpriority\tdouble_size\tmode\n");
    }
    const uint8_t *mem = game_memory(&g_game);
    auto r16 = [&](uint32_t a) { return (uint16_t)(mem[a] | mem[a + 1] << 8); };
    static const int sizes[3][4][2] = {
        {{8, 8}, {16, 16}, {32, 32}, {64, 64}}, {{16, 8}, {32, 8}, {32, 16}, {64, 32}}, {{8, 16}, {8, 32}, {16, 32}, {32, 64}}};
    const bool a_on_top = r16(0x04000304u) & 0x8000;   // POWCNT1: which engine drives the top screen
    for (int e = 0; e < 2; ++e) {
        const uint32_t reg = 0x04000000u + e * 0x1000u;
        const uint32_t dispcnt = r16(reg) | (uint32_t)r16(reg + 2) << 16;
        if (!(dispcnt & 0x1000)) continue;
        const bool map1d = dispcnt & 0x10;
        const uint32_t bound = 32u << ((dispcnt >> 20) & 3);
        const uint32_t objvram = e ? 0x06600000u : 0x06400000u, pltt = e ? 0x05000600u : 0x05000200u;
        const uint32_t oam = e ? 0x07000400u : 0x07000000u;
        for (int n = 0; n < 256; ++n) {   // (the port's 256: past 128 after the hardware's OAM, 0x07000800 -- ntr::OAM_MORE)
            const uint32_t at = n < 128 ? oam + n * 8 : 0x07000800u + e * 0x400u + (n - 128) * 8;
            const uint16_t a0 = r16(at), a1 = r16(at + 2), a2 = r16(at + 4);
            const bool affine = a0 & 0x100;
            if (!affine && (a0 & 0x200)) continue;
            const unsigned shape = (a0 >> 14) & 3, sz = (a1 >> 14) & 3, mode = (a0 >> 10) & 3;
            if (shape == 3 || mode >= 2) continue;   // no bitmap or window sprites
            const int w = sizes[shape][sz][0], h = sizes[shape][sz][1];
            int y = a0 & 0xFF, x = a1 & 0x1FF;
            if (y >= 192) y -= 256;
            if (x >= 256) x -= 512;
            if (y + h * 2 <= 0 || x + w * 2 <= 0) continue;   // off screen
            const bool bpp8 = a0 & 0x2000;
            const unsigned tile = a2 & 0x3FF, pal = a2 >> 12;
            const bool ext = bpp8 && (dispcnt & 0x80000000u);
            const uint32_t pal_addr = bpp8 ? pltt : pltt + pal * 32;
            std::string keys;
            uint32_t first = 0;
            for (int tr = 0; tr < h / 8; ++tr)
                for (int tc = 0; tc < w / 8; ++tc) {
                    uint32_t addr;
                    if (bpp8) addr = map1d ? objvram + tile * bound + (tr * (w >> 3) + tc) * 64 : objvram + (tile + tr * 32 + tc * 2) * 32;
                    else addr = map1d ? objvram + tile * bound + (tr * (w >> 3) + tc) * 32 : objvram + (tile + tr * 32 + tc) * 32;
                    if (!tr && !tc) first = addr;
                    const uint64_t ref = 0x200ull | (bpp8 ? 0x100ull : 0) | ((uint64_t)((addr - 0x06000000u) >> 5) << 10) |
                                         ((uint64_t)((pal_addr - 0x05000000u) >> 1) << 34);
                    char k[20];
                    std::snprintf(k, sizeof k, "%s%016llx", keys.empty() ? "" : ",", (unsigned long long)ui_tile_key(mem, ref));
                    keys += k;
                }
            char sig[128];
            std::snprintf(sig, sizeof sig, "%d %08x %d %d %d %08x %d %d %d %d", e, first, w, h, bpp8, pal_addr, (int)ext, x, y,
                          (int)(a1 & 0x3000));
            std::string colours;
            for (int k = 0; k < (bpp8 ? 256 : 16); ++k) {
                char c[8];
                std::snprintf(c, sizeof c, "%04x", r16(pal_addr + k * 2));
                colours += c;
            }
            if (only < 0 && !seen.emplace(std::string(sig) + keys, true).second) continue;   // the same sprite, same pixels
            char mapping[24];
            if (map1d) std::snprintf(mapping, sizeof mapping, "1D/%u", bound);
            else std::snprintf(mapping, sizeof mapping, "2D");
            std::fprintf(f, "%c\t%u\t%08x\t%d\t%d\t%d\t%s\t%08x%s\t%s\t%d\t%d\t%d\t%s\t%s\t%d\t%d\t%d\t%u\t%d\t%u\n", e ? 'B' : 'A', frame,
                         first, w / 8, h / 8, bpp8 ? 8 : 4, mapping, pal_addr, ext ? "(ext: colours not exported)" : "", colours.c_str(),
                         !affine && (a1 & 0x1000) ? 1 : 0, !affine && (a1 & 0x2000) ? 1 : 0, affine ? 1 : 0, keys.c_str(),
                         (e == 0) == a_on_top ? "top" : "bottom", x, y, n, (a2 >> 10) & 3, affine && (a0 & 0x200) ? 1 : 0, mode);   // mode 1 = semi-transparent
        }
    }
    std::fflush(f);
}

// SM64DS_AFFINE_SURVEY=file (debugging): every sprite the game draws scaled or turned (an affine sprite whose matrix
// isn't the identity), a line a frame each -- where the DS's own scaling shows on screen
void affine_survey(uint32_t frame) {
    static FILE *f = std::fopen(std::getenv("SM64DS_AFFINE_SURVEY"), "w");
    if (!f) return;
    const uint8_t *mem = game_memory(&g_game);
    auto r16 = [&](uint32_t a) { return (uint16_t)(mem[a] | mem[a + 1] << 8); };
    static const int sizes[3][4][2] = {
        {{8, 8}, {16, 16}, {32, 32}, {64, 64}}, {{16, 8}, {32, 8}, {32, 16}, {64, 32}}, {{8, 16}, {8, 32}, {16, 32}, {32, 64}}};
    for (int e = 0; e < 2; ++e) {
        const uint32_t reg = 0x04000000u + e * 0x1000u;
        const uint32_t dispcnt = r16(reg) | (uint32_t)r16(reg + 2) << 16;
        if (!(dispcnt & 0x1000)) continue;
        const uint32_t oam = e ? 0x07000400u : 0x07000000u;
        for (int n = 0; n < 128; ++n) {
            const uint16_t a0 = r16(oam + n * 8), a1 = r16(oam + n * 8 + 2), a2 = r16(oam + n * 8 + 4);
            if (!(a0 & 0x100)) continue;
            const unsigned shape = (a0 >> 14) & 3, sz = (a1 >> 14) & 3, g = (a1 >> 9) & 0x1F;
            if (shape == 3) continue;
            const int16_t pa = (int16_t)r16(oam + (g * 4 + 0) * 8 + 6), pb = (int16_t)r16(oam + (g * 4 + 1) * 8 + 6),
                          pc = (int16_t)r16(oam + (g * 4 + 2) * 8 + 6), pd = (int16_t)r16(oam + (g * 4 + 3) * 8 + 6);
            if (pa == 0x100 && pb == 0 && pc == 0 && pd == 0x100) continue;
            int y = a0 & 0xFF, x = a1 & 0x1FF;
            if (y >= 192) y -= 256;
            if (x >= 256) x -= 512;
            std::fprintf(f, "%u %c n%d x%d y%d %dx%d dbl%d m %d %d %d %d tile %03x pal %d mode %d\n", frame, e ? 'B' : 'A', n, x, y,
                         sizes[shape][sz][0], sizes[shape][sz][1], (a0 >> 9) & 1, pa, pb, pc, pd, a2 & 0x3FF, a2 >> 12, (a0 >> 10) & 3);
        }
    }
}

}  // namespace pack

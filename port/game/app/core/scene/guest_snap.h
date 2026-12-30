// A picture's arrays kept for a build on another core. Portable C++.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include "core/game/guest.h"
#include "game_guest.h"

namespace scene {

// VS as one game: another player's picture kept for a build on another core (uploadViews). The game's next
// player's pass draws into the same arrays, so the ones a picture hands over (its present, the triangles, the
// cut ones, the textures' list, the running text) are copied as it is made; the rest the build reads (the
// screens, tiles and margins -- player 1's, disp3dcnt bit 22 -- and the decoded textures) stays put meanwhile
struct GuestSnap {
    struct Range { uint32_t a = 0, n = 0; std::vector<uint8_t> d; };
    Range r[5];
    bool on = false;
    const uint8_t *at(uint32_t addr) const {
        if (on) for (const Range &x : r) if (x.n && addr - x.a < x.n) return x.d.data() + (addr - x.a);
        return game_memory(&g_game) + addr;
    }
    void take(int i, uint32_t a, size_t n) {
        r[i].a = a; r[i].n = (uint32_t)n; r[i].d.resize(n);
        if (n) std::memcpy(r[i].d.data(), game_memory(&g_game) + a, n);
    }
};

}  // namespace scene

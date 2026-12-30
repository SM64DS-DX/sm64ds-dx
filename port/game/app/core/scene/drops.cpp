// The boxes of what casts its shadow straight down (drops.h).
#include "core/scene/drops.h"

#include <algorithm>
#include <cstring>

namespace scene {

// The "?" blocks, stars, coins, 1-ups and keys (bit 24): each one's box in the world, under which its shadow falls
// straight down. Their triangles joined by touching boxes, one box a block or a thing (bit 25, all but the blocks: kept
// apart from them -- its shadow is round)
int drop_boxes(const uint32_t *cols, const float *world, uint32_t tris, const float player[4], float (*drop)[6], bool *drop_round) {
    int drop_n = 0;
    constexpr int kMax = 128;
    float bx[kMax][6];
    bool rd[kMax] = {};
    int n = 0;
    for (uint32_t t = 0; t < tris; ++t) {
        if (!(cols[t] & 0x01000000u)) continue;
        const bool round = (cols[t] & 0x02000000u) != 0;
        const float *v = &world[(size_t)t * 9];
        float b[6] = {v[0], v[1], v[2], v[0], v[1], v[2]};
        for (int k = 1; k < 3; ++k)
            for (int a = 0; a < 3; ++a) { b[a] = std::min(b[a], v[k * 3 + a]); b[3 + a] = std::max(b[3 + a], v[k * 3 + a]); }
        int into = -1;
        for (int i = 0; i < n && into < 0; ++i) {
            bool touch = rd[i] == round;
            for (int a = 0; a < 3; ++a) touch = touch && b[a] <= bx[i][3 + a] + 0.5f && b[3 + a] >= bx[i][a] - 0.5f;
            if (touch) into = i;
        }
        if (into < 0 && n < kMax) { into = n++; std::memcpy(bx[into], b, sizeof b); rd[into] = round; }
        if (into < 0) continue;
        for (int a = 0; a < 3; ++a) { bx[into][a] = std::min(bx[into][a], b[a]); bx[into][3 + a] = std::max(bx[into][3 + a], b[3 + a]); }
    }
    int order[kMax];
    for (int i = 0; i < n; ++i) order[i] = i;
    if (const float *pp = player; n > 32 && pp[3] > 0.5f) {
        auto d2 = [&](int i) { float s = 0; for (int a = 0; a < 3; ++a) { const float c = (bx[i][a] + bx[i][3 + a]) * 0.5f - pp[a]; s += c * c; } return s; };
        std::partial_sort(order, order + 32, order + n, [&](int a, int b) { return d2(a) < d2(b); });
    }
    for (int j = 0; j < std::min(n, 32); ++j) {
        const int i = order[j];
        drop_round[drop_n] = rd[i];
        std::memcpy(drop[drop_n++], bx[i], sizeof bx[i]);
    }
    return drop_n;
}

}  // namespace scene

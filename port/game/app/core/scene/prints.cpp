// The footprints (prints.h).
#include "core/scene/prints.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include "core/settings/settings.h"

namespace scene {

// Footprints: a print every stride a player moves along the ground, left and
// right in turn; kept 25 s (the last 64), fading over the last 8. Drawn only
// on sand and snow, and only on ground at the print's height (a jump leaves
// none in the air).
void Prints::stamp(const HiresPresent &hp, float now) {
    if (!g_set.footprints) { prints.clear(); return; }
    for (int i = 0; i < 4; ++i) {
        const float *pp = hp.players[i];
        Stride &st = stride[i];
        if (pp[3] < 0.5f) { st.on = false; continue; }
        static const bool always_wet = std::getenv("SM64DS_WET_PRINTS") != nullptr;   // debugging: as if just out of the water
        if (always_wet) wet_until[i] = now + 5.0f;
        // swimming (w 2) -- not sliding (w 3: a belly slide or a skid, which wet the next prints)
        if (pp[3] > 1.5f && pp[3] < 2.5f) { wet_until[i] = now + 5.0f; st = Stride{pp[0], pp[1], pp[2], st.side, true}; continue; }
        if (!st.on) { st = Stride{pp[0], pp[1], pp[2], 1.0f, true}; continue; }
        const float dx = pp[0] - st.x, dz = pp[2] - st.z, d = std::hypot(dx, dz);
        if (std::fabs(pp[1] - st.y) > 6.0f) { st = Stride{pp[0], pp[1], pp[2], st.side, true}; continue; }   // fell, warped
        static const bool force_slide = std::getenv("SM64DS_SLIDE_MARKS") != nullptr;   // debugging: as if sliding
        if (pp[3] > 2.5f || force_slide) {   // sliding: a groove, a segment every unit
            if (d < 1.0f) continue;
            prints.push_back(Print{pp[0], pp[1], pp[2], std::atan2(dx, dz), now, 0.0f, 0.0f});
            st.x = pp[0]; st.y = pp[1]; st.z = pp[2];
            continue;
        }
        if (d < 6.0f) continue;   // a stride
        st.side = -st.side;
        prints.push_back(Print{pp[0], pp[1], pp[2], std::atan2(dx, dz), now, st.side,
                                std::clamp((wet_until[i] - now) / 5.0f, 0.0f, 1.0f)});
        st.x = pp[0]; st.y = pp[1]; st.z = pp[2];
    }
    // penguins (the movers flagged by game_rt.cpp, bit 23 of the id): webbed prints, a short
    // waddle's stride apart, left and right in turn (side +-2: the shader's webbed foot)
    for (int i = 0; i < 24; ++i) {
        const float *mp = hp.movers[i];
        const uint32_t id = (uint32_t)mp[3];
        if (!id || !(id & 0x800000u)) continue;
        Stride &st = pg_stride[id];
        if (!st.on) { st = Stride{mp[0], mp[1], mp[2], 1.0f, true}; continue; }
        const float dx = mp[0] - st.x, dz = mp[2] - st.z, d = std::hypot(dx, dz);
        if (std::fabs(mp[1] - st.y) > 4.0f) { st = Stride{mp[0], mp[1], mp[2], st.side, true}; continue; }   // hopped, fell
        if (d < 2.6f) continue;
        st.side = -st.side;
        prints.push_back(Print{mp[0], mp[1], mp[2], std::atan2(dx, dz), now, 2.0f * st.side, 0.0f});
        st.x = mp[0]; st.y = mp[1]; st.z = mp[2];
    }
    if (pg_stride.size() > 64) pg_stride.clear();
    while (!prints.empty() && (prints.size() > 96 || now - prints.front().time > 25.0f)) prints.erase(prints.begin());
}

}  // namespace scene

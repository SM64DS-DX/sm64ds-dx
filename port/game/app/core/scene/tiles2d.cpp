// The 2D layers' tiles resolved to the packs' cells (tiles2d.h): the steps, in order (tiles2d_build.h says where each is).
#include "core/scene/tiles2d.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "core/scene/frame_scene.h"   // StepTimes
#include "core/scene/tiles2d_build.h"

namespace scene {

bool ui_wide_name(const char *file, uint32_t &scene, uint32_t &map_base) {
    char e = 0, tail[8] = {};
    int n = 0;
    if (std::sscanf(file, "%x_%c_%x%n", &scene, &e, &map_base, &n) != 3 || std::sscanf(file + n, "%7s", tail) != 1 ||
        std::strcmp(tail, ".png") != 0)
        return false;
    const char want = map_base >= 0x06200000u ? 'B' : 'A';
    return (e == want || e == want + 32) && scene > 0 && scene < 0x400u && (map_base >> 24) == 0x06;
}

void Tiles2D::build(const TilesIn &in, TilePut &sink) {
    TileFrame frame(*this, in, sink);
    StepTimes times(in.hp->frame);
    frame.start();
    times.mark("2d-start");
    frame.find_figures();
    times.mark("2d-figures");
    frame.find_text();
    times.mark("2d-text");
    const HiresPresent &hp = *in.hp;
    const uint32_t addrs[2] = {hp.tiles_top, hp.tiles_bottom};
    for (int s = 0; s < 2; ++s) {
        passes[s] = 0;
        fx[s].on = false;
        any3d[s] = any_pic[s] = false;
        wm_ready[s] = false;
        if (!addrs[s] || in.skip[s]) continue;
        ScreenTiles(frame, s, addrs[s]).build();
    }
    times.mark("2d-screens");
    frame.put_palettes();
    times.mark("2d-palettes");
    if (std::getenv("SM64DS_PACK_TRACE"))
        std::fprintf(stderr, "sm64ds: frame %u: 2D tiles %zu this frame, %zu palettes; colour hits %u, palette hits %u, misses %u (all frames)\n",
                     hp.frame, cell_by_ref.count, pal_rows.size(), hits, pal_hits, misses);
}

}  // namespace scene

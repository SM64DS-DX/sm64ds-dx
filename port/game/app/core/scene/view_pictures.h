// A view out of a room that the DS paints as a small texture repeated and mirrored over the panels behind an opening
// (the castle's front door: genkan, sky and hill mirrored on three panels; the courtyard seen through the 1F back arch:
// uraniwa, tiled 1.6 x 1.85 times) -- shown as one whole picture of the real place instead.
//   textures/view_pictures.json: [{"key": "<texture key, 16 hex>", "sublevel": 2, "png": "<under textures/>",
//     "axis": "z", "a0": -2220, "a1": 190, "b0": 690, "b1": -10, "box": [xmin, xmax, ymin, ymax, zmin, zmax]}]
// ("key": "none": the untextured triangles -- a box the DS leaves plain; "box", optional: only triangles whose middle
//  lies in it, world game units -- a texture also used elsewhere in the stage, the castle's stone behind its door)
// every triangle of that texture in that sublevel takes the picture laid flat along `axis` (world, game units): the
// picture's left edge at a0 and right edge at a1 on the first other axis (x for "z", z for "x"), its top at b0 and
// bottom at b1 on y (a1 < a0 or b1 > b0: the picture turned round). Drawn clamped, unmirrored, unlit (the picture is the
// look of the place). Portable: the renderer only makes the picture's texture.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/scene/hires.h"

namespace scene {

struct ViewPicture {
    uint64_t key = 0;        // the texture (texture_key, its size folded in: as the pack names it)
    uint32_t sublevel = 0;   // the stage part it is for
    std::string png;         // full path
    int axis = 2;            // 0 x, 2 z: the picture lies across the other horizontal axis and y
    float a0 = 0, a1 = 1, b0 = 1, b1 = 0;
    bool plain = false;      // "key": "none": untextured triangles
    bool has_box = false;    // only triangles whose middle lies in box (x0 x1 y0 y1 z0 z1)
    float box[6] = {0, 0, 0, 0, 0, 0};
};

const std::vector<ViewPicture> &view_pictures();   // (read once)
// the one for triangle q (texture `key`, or untextured: plain) in `sublevel` (nullptr: none); view as below
const ViewPicture *view_picture_for(const HiresTri &q, uint64_t key, bool plain, uint32_t sublevel, const float *view);
// tr's UVs set from its corners' world places (view: HiresPresent::view, eye -> world) in the picture (tw x th
// texels), its texture clamped, unflipped, its colour white, unlit
void view_picture_map(const ViewPicture &p, HiresTri &tr, const float *view, float tw, float th);

}  // namespace scene

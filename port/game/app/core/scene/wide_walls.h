// Wide walls: a backdrop wall the DS builds just wide enough for its 4:3 view, lengthened sideways in widescreen so
// the room does not stop short (the card games' casino, "the background with the stars finishes
// at 4:3 leaving white at both sides of the screen"). textures/wide_walls.json:
//   [{"keys": ["<texture key>", ...], "reach": 1.0, "stretch": false}]  or  [{"keys": [...], "spread": 1.2}]
// keys: the wall's textures (raw texture keys, as SM64DS_TEX_LOG prints them) -- textures the game repeats, so more
// wall shows more of the same picture; reach: how far each end is lengthened, in its panel's own lengths; stretch:
// every corner moved, in step with how far along it lies (a floor of many pieces whose far corners are not at its ends).
// spread: a thing of many faces (the casino's roulette table, "continue the table to the edge"): its
// corners in the screen's outer quarters pushed out sideways, their distance from that quarter's inner line times
// spread -- each at its own depth (the screen's sideways only), its texture stretched with it.
// The wall's triangles are grouped by the flat panel they lie in; each panel's ends near a side of the screen (else the
// nearer: not the corner where two panels meet) move out along the panel, its texture coordinates carried on as the panel
// already maps them (the texture repeats on), its colours as they were. Only in widescreen; nothing else changes.
#pragma once
#include <cstdint>
#include <vector>

#include "core/scene/hires.h"

namespace scene {

struct WideWall { std::vector<uint64_t> keys; double reach = 1.0; bool stretch = false; double spread = 0; };
const std::vector<WideWall> &wide_wall_list();   // (read once)

// the triangles t[0..n) with any wide walls lengthened, into out (true), or false: none here (t as it is).
// tri_key[i]: triangle i's raw texture key (0 none); proj: the frame's projection (HiresPresent::proj)
bool wide_walls_apply(const HiresTri *t, uint32_t n, const std::vector<uint64_t> &tri_key, const float *proj,
                      std::vector<HiresTri> &out);

}  // namespace scene

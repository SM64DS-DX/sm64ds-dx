// Round models: a model the DS builds as an N-sided wheel -- rings of flat pieces, each one sector of 360/N degrees --
// drawn round (Roulette's wheel; its
// turning part and the still surround are each 12 pieces of 30 degrees, so their corners only meet as they pass).
// textures/round_models.json:
//   [{"scene": "017f", "sides": 12, "axis": ["<texture key>", ...], "keys": ["<texture key>", ...]}]
// axis: textures whose triangles are a whole flat ring about the wheel's middle (their corners' mean is the middle,
// their facing its axis); keys: the textures whose sector pieces are rounded -- a triangle each of whose corners (but
// one at the middle) lies on one of two lines 360/N degrees apart through the middle. Each is cut finer (6 x 6) and
// every point moved in, along its line from the middle, onto the circle its sector's edge touches (a corner by
// cos(180/N), an edge's middle not at all: nothing moves out, so nothing it meets opens a gap), its facing turned
// with it (smooth light round the wheel). Pieces that are not whole sectors (the cross, the ball) are as they were.
#pragma once
#include <cstdint>
#include <vector>

#include "core/scene/hires.h"

namespace scene {

// the triangles t[0..n) with any round models' pieces rounded, into out (true), or false: none here (t as it is).
// key_of(tex index) -> the texture key (0: none); proj: the frame's projection (HiresPresent::proj)
template <class KeyOf>
bool round_models(uint32_t scene, const HiresTri *t, uint32_t n, KeyOf &&key_of, const float *proj, std::vector<HiresTri> &out);

struct RoundModel { uint32_t scene = 0; int sides = 12; std::vector<uint64_t> axis, keys; };
const std::vector<RoundModel> &round_model_list();   // (read once)
bool round_models_apply(const RoundModel &m, const HiresTri *t, uint32_t n, const std::vector<uint64_t> &tri_key,
                        const float *proj, std::vector<HiresTri> &out);

template <class KeyOf>
bool round_models(uint32_t scene, const HiresTri *t, uint32_t n, KeyOf &&key_of, const float *proj, std::vector<HiresTri> &out) {
    for (const RoundModel &m : round_model_list()) {
        if (m.scene != scene) continue;
        std::vector<uint64_t> tk(n);
        for (uint32_t i = 0; i < n; ++i) tk[i] = key_of(t[i].tex);
        return round_models_apply(m, t, n, tk, proj, out);
    }
    return false;
}

}  // namespace scene

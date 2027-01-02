// The in-between frames (60 / 120 fps between the game's 30): the current triangles moved back toward where the same
// triangles were in the last 3D frame. Portable C++.
#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <vector>
#include "core/scene/flat_map.h"
#include "core/scene/hires.h"

namespace scene {

struct Interp {
    // The in-between frame: the current triangles moved back toward where the
    // same triangles were in the last 3D frame. Lists are matched in order by
    // what each triangle is (texture, attributes), re-syncing over a short window
    // where objects appeared or went; a triangle without a partner, or one that
    // jumped (a camera cut), keeps its current place. False when too much moved
    // to call it motion. a: how far back toward the last frame (0 now .. 1 then); prev_view / view: the last 3D
    // frame's view and this one's (_fx_view); hp: the frame (its projection).
    bool blend(float a, const float *prev_view, const float *view, const HiresPresent &hp);

    // the last two 3D frames' triangles, what each triangle is (sig), the in-between
    std::vector<HiresTri> prev_tris, cur_tris, mix;
    std::vector<HiresTri> prev_cut, cur_cut;        // the last 3D frame's and this one's whole triangles the near plane cut (their pieces: part >= 1)
    std::vector<uint64_t> prev_cut_sig, cur_cut_sig;
    std::vector<HiresTri> cut_mix;                  // an in-between frame: the cut list, each whole blended with its partner the last frame (or carried), in its eye space
    bool cut_mix_ok = false;                        // (false until blend places it)
    std::unordered_set<uint32_t> cut_skip;          // an in-between frame: near-cut triangles drawn as pieces with the camera (the camera passed through them)
    std::vector<uint64_t> prev_sig, cur_sig;
    // the matching of this frame's triangles to the last's -- the same for each in-between picture of one
    // DS step (only how far along differs), so worked out on the first and kept: which last-frame triangle each
    // pairs with (-1 none), what then (0 blend, 1 as it is now), the last frame's ones taken, the identity table
    uint64_t tris_gen = 0, pair_gen = 0;   // (tris_gen: the renderer's count of 3D frames taken)
    std::vector<long> pair_best;
    std::vector<uint8_t> pair_kind, pair_taken;
    size_t pair_pairs = 0, pair_jumps = 0, pair_exacts = 0;
    IdIndex pair_ids;

  private:
    // blend's lists, kept between pictures (a megabyte or two of corners: fresh memory each time was slow, on Windows most)
    std::vector<float> was_at, is_at;   // every corner in the world: the last frame's triangles', this one's
    std::vector<uint64_t> corner_ids;
};

}  // namespace scene

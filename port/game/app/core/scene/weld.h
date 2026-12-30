// Cracks between triangles closed: T-junctions repaired, shared corners welded. Portable C++.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "core/scene/hires.h"

namespace scene {

// T-junctions: the levels' meshes have corners lying on the middle of a neighbouring triangle's edge
// (the castle grounds: 90 of them, the front path among them). On the DS's 256-pixel screen every
// corner snaps to a whole pixel and nothing shows; drawn at full size, the long edge and the corner on
// it round apart and a hairline opens onto what is behind -- the sky through the sand, for a frame as
// the camera moves. Repaired as the geometry is drawn: such a triangle is split at that
// corner -- the corner itself, as its own triangle draws it (bit for bit), so the two sides share the
// same points and cannot part. Found once a level, in the world, as each opaque triangle first comes
// into view; each frame the split is checked against where the corner is now (a moving platform's or
// a character's, met at another place, is left alone). SM64DS_NO_TJ: off; SM64DS_TJ_TRACE: counts.
struct Weld {
    // the frame's triangles (*t, *count) split where they must be; view: the frame's eye -> world view (_fx_view)
    void repair(const HiresPresent *hp, const float *view, const HiresTri **t, uint32_t *count);
private:
    // per level, the corners found lying on another triangle's edge
    struct TjHit { uint32_t owner; uint8_t corner, edge; };
    struct TjVert { float p[3]; uint32_t ident; uint8_t corner; };
    struct TjEdge { float a[3], b[3]; uint32_t ident; uint8_t edge; };
    int _tj_sub = 0;   // the level searched, + 1 (0: none yet)
    std::unordered_map<uint32_t, std::vector<TjHit>> _tj_hits;      // a triangle (ident) -> the corners on its edges
    std::unordered_set<uint32_t> _tj_seen;                          // triangles already searched
    std::unordered_map<uint64_t, std::vector<uint32_t>> _tj_vgrid, _tj_egrid;   // world cells -> _tj_verts / _tj_edges
    std::vector<TjVert> _tj_verts;
    std::vector<TjEdge> _tj_edges;
    std::vector<HiresTri> _tj_out;
};

// Corners of different triangles at one point given one place (weld.cpp): true where any moved, the triangles then in out
bool weld_corners(const HiresTri *t, uint32_t tri_count, uint32_t frame, std::vector<HiresTri> &out);

}  // namespace scene

// A draw batch of the 3D scene: a run of triangles drawn with one texture and one state. Portable C++.
#pragma once

#include <cstdint>
#include <memory>
#include <new>
#include <utility>

namespace scene {

// a vector's new elements left as they are (not zeroed): the 3D pass's vertices keep 27 slots for each rounded
// triangle, which the GPU fills
template <class T> struct NoZeroAlloc : std::allocator<T> {
    template <class U> struct rebind { using other = NoZeroAlloc<U>; };
    NoZeroAlloc() noexcept = default;
    template <class U> NoZeroAlloc(const NoZeroAlloc<U> &) noexcept {}
    template <class U> void construct(U *q) noexcept { ::new ((void *)q) U; }
    template <class U, class... A> void construct(U *q, A &&...a) { ::new ((void *)q) U(std::forward<A>(a)...); }
};

struct Batch {
    uint64_t tex; uint32_t wrap; int mode; bool translucent, depth_write; uint32_t first, count; float tw, th;
    int material;
    int shadow;   // DS shadow polygons: 1 the mask (polygon ID 0), 2 the shadow itself
    int poly_id;  // POLYGON_ATTR's ID: a translucent pixel is not drawn over one of its own ID
    bool equal;   // POLYGON_ATTR bit 14: depth test equal (tri_eq_fs)
    int shadow_id;   // shadows: the ID of the shadow polygon (for its mask, the next one drawn)
    bool lens = false;   // a wipe's mask at the lens (black, ID 0, whole alpha, its shape the texture's): its solid part writes depth
    float fade = 1.0f;   // an object between the camera and the player, faded whole (drawn last: its depth, then its colour over the scene)
    // drawn by index (the solid fences: each corner once): ifirst its first in the frame's indices, count theirs, each a
    // vertex after first; its own vertices first.. (nverts: a whole number of threes, so the lists read as triangles can
    // step over it). -1: its count vertices from first, three a triangle
    int32_t ifirst = -1;
    uint32_t nverts = 0;
    // a fence batch whose vertices are kept in the fences' own list (FrameScene::fence_out[fblock - 1]): first is
    // counted from that list's start until the build's end puts the list after the frame's vertices (0: not one)
    uint8_t fblock = 0;
};

}  // namespace scene

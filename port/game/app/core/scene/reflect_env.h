// Reflections: Screen space -- what a reflected ray most likely meets where the picture cannot show it (off the screen,
// or behind something nearer). The traced reflections show the hit triangle's own flat colour there; this gives the
// same colours averaged: the scene's triangles (the ray tracer's list) by the way each faces, weighted by its size and
// how near the camera it is. Portable C++.
#pragma once

#include <cstdint>

namespace scene {

// verts: n triangles in the world (9 floats each); cols: each one's 0xRRGGBB (higher bits: flags); cam: the camera in
// the world; light: toward the light in the world (null: none -- unlit). out[0..5]: the mean colour of what faces +x, -x,
// +y, -y, +z, -z (each triangle turned to the camera's side: a room is met from inside; its share by its area across
// that axis), w that way's share of the whole (0: nothing faces that way); out[6]: all of them (w 1, or 0: none).
void reflect_env(const float *verts, const uint32_t *cols, uint32_t n, const float cam[3], const float *light, float out[7][4]);

}  // namespace scene

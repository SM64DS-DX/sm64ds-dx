// Sound around corners and through openings (Enhanced / Cinematic): the level's solid surfaces near
// the camera, handed over by the renderer every few frames (world space, the game's view units:
// world / 8), searched on a background thread for each blocked sound's shortest way round -- one
// bend, through a doorway or past a corner: a point both the camera and the sound can see.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace acoustics {
// the renderer: triangles, 9 floats each (world / 8)
void set_geometry(std::shared_ptr<const std::vector<float>> tris);
// the sound thread, each frame: the sounds the game's line test found blocked (ids 0..21), camera and
// sound places (world / 8); answers come back a frame or so later
struct Request { int id; float cam[3], src[3]; };
void request(const Request *r, int n);
struct Path { bool found = false; float bend[3] = {}, length = 0, angle = 0; uint64_t stamp = 0; };
bool path(int id, Path &out);   // the latest for id (found: a way round)
// at exit (run by itself, before this file's globals go): no more requests, and the worker's last one
// finished -- it builds and searches the grid the exit is about to free
void shutdown();
}

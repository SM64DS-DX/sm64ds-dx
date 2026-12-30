// The game's own particle effects for the minigame figures (core/scene/mg_figures; drawn by mg3d's 3D pass): the
// effect definitions and textures read from the SPA resource the game program carries (data_02075f14, 321 effects;
// tools/spa_dump.py has the layout) in the ROM's program, and run here as the game's particle system runs
// them -- emitter shapes, speeds, drag, gravity, jitter, the size, colour and fade curves -- on a screen of their own:
// x right and y down in the screen's DS pixels, z toward the viewer (DS pixels), `unit` DS pixels a particle unit (the
// figure's: its model's units). Portable C++.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <vector>
#include "core/scene/hires.h"
#include "core/scene/models.h"

namespace scene {

struct MgParticles {
    // effect fx emitting from (x, y, z) for as long as `owner` keeps calling this each frame (a lit fuse)
    void hold(uint64_t owner, int fx, float x, float y, float z, float unit);
    // effect fx once, there (an explosion: its emitter runs its own life)
    void burst(uint64_t owner, int fx, float x, float y, float z, float unit);
    // the effects on to the game frame `frame` (the 3D game's particles step at 30 a second)
    void step(const uint8_t *mem, uint32_t frame);
    // the live particles as camera-facing cards (HiresTri, unlit, see-through), their textures added to mats (tex: the
    // index there); boxes: each owner's particles' reach (x0, y0, x1, y1, DS pixels)
    void cards(std::vector<HiresTri> &out, std::vector<const models::Material *> &mats, std::map<uint64_t, std::array<float, 4>> &boxes) const;
    bool any() const { return !parts.empty() || !emitters.empty(); }
    void clear() { parts.clear(); emitters.clear(); }

private:
    struct Emitter { uint64_t owner; int fx; float p[3], unit; uint32_t age; float accum; bool held; uint32_t step_n; };
    struct Part { uint64_t owner; int fx; float p[3], v[3], scale, unit, life, age, angle, spin; uint32_t seed; };
    std::vector<Emitter> emitters;
    std::vector<Part> parts;
    uint32_t last_tick = 0;
    bool started = false;
    uint32_t rng = 0x2545F491u;
    float rnd();   // [0, 1)
    void spawn(Emitter &e, const uint8_t *def);
};

}  // namespace scene

// The recompiled guest (wasm2c output of viewer_guest.wasm) behind a small C++ API.
#pragma once
#include <cstdint>

#include "guest_abi.h"

class GuestVM {
public:
    bool start(uint32_t stage_bmd, uint32_t stage_kcl, uint32_t mario_bmd, uint32_t mario_bca);

    // Fill input(), then frame(): returns null if the guest trapped.
    guest::ViewerInput &input();
    const guest::ViewerFrame *frame();
    // The split form: tick() runs one 30 Hz game tick (logic, no triangles);
    // draw() renders a frame at input().alpha between the last two ticks.
    const guest::ViewerFrame *tick();
    const guest::ViewerFrame *draw();

    const guest::ViewerTri *tris(const guest::ViewerFrame &f) const;
    // Texture id 1..tex_count: width/height and 0xAARRGGBB texels, or null.
    const uint32_t *texture(uint32_t id, uint32_t &w, uint32_t &h);

    // Level objects: a type is a model (+ optional animation), each spec
    // "archive:member" or a NitroFS path; -1 if it failed to load.
    int add_object_type(const char *model, const char *anim);
    void add_object(int type, int32_t x, int32_t y, int32_t z, int32_t rot_y, uint32_t flags);
    // Spawn through the game's actor system if the class is hosted (gameplay units).
    bool spawn_actor(uint32_t actor, uint32_t param, int32_t x, int32_t y, int32_t z, int32_t rot_y, int32_t area);
    // The level's CLPS table (collision properties) for the stage collider.
    bool set_clps(const uint32_t *words, uint32_t count);

private:
    uint8_t *mem() const;
    void *instance_ = nullptr;
    uint32_t input_ = 0;
};

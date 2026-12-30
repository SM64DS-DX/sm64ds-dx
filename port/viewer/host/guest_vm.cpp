#include "guest_vm.h"

#include <cstdio>
#include <cstring>

#include "guest_calls.h"
#include "viewer_guest.h"   // the instance struct only; trap state stays in C

w2c_wasi__snapshot__preview1 *wasi_shim_create(w2c_viewer *instance);

namespace {
w2c_viewer g_instance;

bool ok(int code, const char *what) {
    if (code == 0) return true;
    std::fprintf(stderr, "guest trapped in %s: %s\n", what, guest_trap_name(code));
    return false;
}
}  // namespace

uint8_t *GuestVM::mem() const { return guest_memory(&g_instance); }

bool GuestVM::start(uint32_t stage_bmd, uint32_t stage_kcl, uint32_t mario_bmd, uint32_t mario_bca) {
    if (!ok(guest_instantiate(&g_instance, wasi_shim_create(&g_instance)), "instantiate")) return false;
    instance_ = &g_instance;
    if (!ok(guest_call_initialize(&g_instance), "_initialize")) return false;   // static ctors
    if (!ok(guest_call_input(&g_instance, &input_), "viewer_input")) return false;
    uint32_t r = 0;
    if (!ok(guest_call_init(&g_instance, stage_bmd, stage_kcl, mario_bmd, mario_bca, &r), "viewer_init"))
        return false;
    if (r != 0) { std::fprintf(stderr, "viewer_init failed: %u\n", r); return false; }
    return true;
}

guest::ViewerInput &GuestVM::input() {
    return *reinterpret_cast<guest::ViewerInput *>(mem() + input_);
}

const guest::ViewerFrame *GuestVM::frame() {
    uint32_t f = 0;
    if (!ok(guest_call_frame(&g_instance, &f), "viewer_frame")) return nullptr;
    return reinterpret_cast<const guest::ViewerFrame *>(mem() + f);
}

const guest::ViewerFrame *GuestVM::tick() {
    uint32_t f = 0;
    if (!ok(guest_call_tick(&g_instance, &f), "viewer_tick")) return nullptr;
    return reinterpret_cast<const guest::ViewerFrame *>(mem() + f);
}

const guest::ViewerFrame *GuestVM::draw() {
    uint32_t f = 0;
    if (!ok(guest_call_draw(&g_instance, &f), "viewer_draw")) return nullptr;
    return reinterpret_cast<const guest::ViewerFrame *>(mem() + f);
}

const guest::ViewerTri *GuestVM::tris(const guest::ViewerFrame &f) const {
    return reinterpret_cast<const guest::ViewerTri *>(mem() + f.tris);
}

const uint32_t *GuestVM::texture(uint32_t id, uint32_t &w, uint32_t &h) {
    uint32_t t = 0;
    if (!ok(guest_call_texture(&g_instance, id, &t), "viewer_texture") || !t) return nullptr;
    const auto *desc = reinterpret_cast<const guest::ViewerTexture *>(mem() + t);
    w = desc->width;
    h = desc->height;
    return reinterpret_cast<const uint32_t *>(mem() + desc->rgba);
}

int GuestVM::add_object_type(const char *model, const char *anim) {
    uint32_t scratch = 0;
    if (!ok(guest_call_scratch(&g_instance, &scratch), "viewer_scratch")) return -1;
    const size_t ml = std::strlen(model) + 1, al = std::strlen(anim) + 1;
    if (ml + al > 1024) return -1;
    std::memcpy(mem() + scratch, model, ml);
    std::memcpy(mem() + scratch + ml, anim, al);
    int32_t id = -1;
    if (!ok(guest_call_add_type(&g_instance, &id), "viewer_add_type")) return -1;
    return id;
}

void GuestVM::add_object(int type, int32_t x, int32_t y, int32_t z, int32_t rot_y, uint32_t flags) {
    ok(guest_call_add_object(&g_instance, (uint32_t)type, x, y, z, rot_y, flags), "viewer_add_object");
}

bool GuestVM::set_clps(const uint32_t *words, uint32_t count) {
    uint32_t scratch = 0;
    if (!ok(guest_call_scratch(&g_instance, &scratch), "viewer_scratch")) return false;
    std::memcpy(mem() + scratch, words, count * 4);
    int32_t r = 0;
    return ok(guest_call_set_clps(&g_instance, count * 4, &r), "viewer_set_clps") && r != 0;
}

bool GuestVM::spawn_actor(uint32_t actor, uint32_t param, int32_t x, int32_t y, int32_t z, int32_t rot_y,
                          int32_t area) {
    int32_t r = 0;
    if (!ok(guest_call_spawn_actor(&g_instance, actor, param, x, y, z, rot_y, area, &r), "viewer_spawn_actor"))
        return false;
    return r != 0;
}

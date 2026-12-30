#include "guest_calls.h"

#include "viewer_guest.h"
#include "wasm-rt-exceptions.h"
#include "wasm-rt-impl.h"

#define GUARDED(expr)                                         \
    do {                                                      \
        int code_ = wasm_rt_impl_try();                       \
        if (code_ != 0) return code_;                         \
        expr;                                                 \
        return 0;                                             \
    } while (0)

int guest_instantiate(struct w2c_viewer *inst, struct w2c_wasi__snapshot__preview1 *wasi) {
    wasm_rt_init();
    GUARDED(wasm2c_viewer_instantiate(inst, wasi));
}

int guest_call_initialize(struct w2c_viewer *inst) { GUARDED(w2c_viewer_0x5Finitialize(inst)); }
int guest_call_input(struct w2c_viewer *inst, uint32_t *out) { GUARDED(*out = w2c_viewer_viewer_input(inst)); }
int guest_call_init(struct w2c_viewer *inst, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t *out) {
    GUARDED(*out = w2c_viewer_viewer_init(inst, a, b, c, d));
}
int guest_call_frame(struct w2c_viewer *inst, uint32_t *out) { GUARDED(*out = w2c_viewer_viewer_frame(inst)); }
int guest_call_tick(struct w2c_viewer *inst, uint32_t *out) { GUARDED(*out = w2c_viewer_viewer_tick(inst)); }
int guest_call_draw(struct w2c_viewer *inst, uint32_t *out) { GUARDED(*out = w2c_viewer_viewer_draw(inst)); }
int guest_call_texture(struct w2c_viewer *inst, uint32_t id, uint32_t *out) {
    GUARDED(*out = w2c_viewer_viewer_texture(inst, id));
}

int guest_call_scratch(struct w2c_viewer *inst, uint32_t *out) { GUARDED(*out = w2c_viewer_viewer_scratch(inst)); }
int guest_call_add_type(struct w2c_viewer *inst, int32_t *out) { GUARDED(*out = (int32_t)w2c_viewer_viewer_add_type(inst)); }
int guest_call_add_object(struct w2c_viewer *inst, uint32_t type, int32_t x, int32_t y, int32_t z,
                          int32_t rot_y, uint32_t flags) {
    GUARDED(w2c_viewer_viewer_add_object(inst, type, (uint32_t)x, (uint32_t)y, (uint32_t)z, (uint32_t)rot_y, flags));
}

int guest_call_spawn_actor(struct w2c_viewer *inst, uint32_t actor, uint32_t param, int32_t x, int32_t y,
                           int32_t z, int32_t rot_y, int32_t area, int32_t *out) {
    GUARDED(*out = (int32_t)w2c_viewer_viewer_spawn_actor(inst, actor, param, (uint32_t)x, (uint32_t)y,
                                                         (uint32_t)z, (uint32_t)rot_y, (uint32_t)area));
}

int guest_call_set_clps(struct w2c_viewer *inst, uint32_t bytes, int32_t *out) {
    GUARDED(*out = (int32_t)w2c_viewer_viewer_set_clps(inst, bytes));
}

const char *guest_trap_name(int code) { return wasm_rt_strerror((wasm_rt_trap_t)code); }
uint8_t *guest_memory(struct w2c_viewer *inst) { return w2c_viewer_memory(inst)->data; }

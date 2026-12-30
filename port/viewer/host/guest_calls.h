// Trap-guarded calls into the recompiled guest. C on purpose (guest_calls.c):
// wasm-rt.h only makes its trap state thread-local when __STDC_VERSION__ says
// C11, so C++ on Apple sees `g_wasm_rt_jmp_buf` as an ordinary global while the
// C runtime defines it _Thread_local -- and a C++ setjmp then writes straight
// over the TLS descriptor. Keeping every wasm_rt_impl_try in C avoids that.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct w2c_viewer;
struct w2c_wasi__snapshot__preview1;

// Each returns 0 on success, else a wasm_rt trap code (see guest_trap_name).
int guest_instantiate(struct w2c_viewer *inst, struct w2c_wasi__snapshot__preview1 *wasi);
int guest_call_initialize(struct w2c_viewer *inst);
int guest_call_input(struct w2c_viewer *inst, uint32_t *out);
int guest_call_init(struct w2c_viewer *inst, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t *out);
int guest_call_frame(struct w2c_viewer *inst, uint32_t *out);
int guest_call_tick(struct w2c_viewer *inst, uint32_t *out);
int guest_call_draw(struct w2c_viewer *inst, uint32_t *out);
int guest_call_texture(struct w2c_viewer *inst, uint32_t id, uint32_t *out);
int guest_call_scratch(struct w2c_viewer *inst, uint32_t *out);
int guest_call_set_clps(struct w2c_viewer *inst, uint32_t bytes, int32_t *out);
int guest_call_add_type(struct w2c_viewer *inst, int32_t *out);
int guest_call_add_object(struct w2c_viewer *inst, uint32_t type, int32_t x, int32_t y, int32_t z,
                          int32_t rot_y, uint32_t flags);
int guest_call_spawn_actor(struct w2c_viewer *inst, uint32_t actor, uint32_t param, int32_t x, int32_t y,
                           int32_t z, int32_t rot_y, int32_t area, int32_t *out);
const char *guest_trap_name(int code);
uint8_t *guest_memory(struct w2c_viewer *inst);

#ifdef __cplusplus
}
#endif

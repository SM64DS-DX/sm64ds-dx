#include "core/game/game_calls.h"

#include "game_guest.h"
#include "wasm-rt-exceptions.h"
#include "wasm-rt-impl.h"

#define GUARDED(expr)                   \
    do {                                \
        int code_ = wasm_rt_impl_try(); \
        if (code_ != 0) return code_;   \
        expr;                           \
        return 0;                       \
    } while (0)

int game_instantiate(struct w2c_game *inst, struct w2c_wasi__snapshot__preview1 *wasi) {
    wasm_rt_init();
    GUARDED(wasm2c_game_instantiate(inst, sm64ds_host_create(inst), wasi));
}
int game_call_initialize(struct w2c_game *inst) { GUARDED(w2c_game_0x5Finitialize(inst)); }
int game_call_frame(struct w2c_game *inst, uint32_t *frame) { GUARDED(*frame = w2c_game_game_frame(inst)); }
int game_call_subframe(struct w2c_game *inst, uint32_t *frame) { GUARDED(*frame = w2c_game_game_subframe(inst)); }
int game_call_present(struct w2c_game *inst, uint32_t *present) { GUARDED(*present = w2c_game_game_present(inst)); }
int game_call_audio(struct w2c_game *inst, uint32_t *audio) { GUARDED(*audio = w2c_game_game_audio(inst)); }
int game_call_audio_native(struct w2c_game *inst, uint32_t on) { GUARDED(w2c_game_game_audio_native(inst, on)); }
int game_call_audio_quality(struct w2c_game *inst, uint32_t q) { GUARDED(w2c_game_game_audio_quality(inst, q)); }
int game_call_present_hires(struct w2c_game *inst, uint32_t *present) {
    GUARDED(*present = w2c_game_game_present_hires(inst));
}
int game_call_input(struct w2c_game *inst, uint32_t keys, int32_t x, int32_t y, uint32_t down) {
    GUARDED(w2c_game_game_input(inst, keys, (uint32_t)x, (uint32_t)y, down));
}
int game_call_stick(struct w2c_game *inst, int32_t x, int32_t y) {
    GUARDED(w2c_game_game_stick(inst, (uint32_t)x, (uint32_t)y));
}
int game_call_look(struct w2c_game *inst, uint32_t on, int32_t x, int32_t y) {
    GUARDED(w2c_game_game_look(inst, on, (uint32_t)x, (uint32_t)y));
}
int game_call_cam(struct w2c_game *inst, int32_t x, int32_t max_rate, uint32_t arrows) {
    GUARDED(w2c_game_game_cam(inst, (uint32_t)x, (uint32_t)max_rate, arrows));
}
int game_call_warp(struct w2c_game *inst, int32_t sublevel) { GUARDED(w2c_game_game_warp(inst, (uint32_t)sublevel)); }
int game_call_minigames(struct w2c_game *inst) { GUARDED(w2c_game_game_minigames(inst)); }
int game_call_native_exact(struct w2c_game *inst, uint32_t on) { GUARDED(w2c_game_game_native_exact(inst, on)); }
int game_call_smooth_joints(struct w2c_game *inst, uint32_t on) { GUARDED(w2c_game_game_smooth_joints(inst, on)); }
int game_call_move_mode(struct w2c_game *inst, uint32_t mode) { GUARDED(w2c_game_game_move_mode(inst, mode)); }
int game_call_ds_play(struct w2c_game *inst, uint32_t on) { GUARDED(w2c_game_game_ds_play(inst, on)); }
int game_call_flight(struct w2c_game *inst, uint32_t on) { GUARDED(w2c_game_game_flight(inst, on)); }
int game_call_view(struct w2c_game *inst, uint32_t tall) { GUARDED(w2c_game_game_view(inst, tall)); }
int game_call_vs_hold(struct w2c_game *inst, uint32_t on) { GUARDED(w2c_game_game_vs_hold(inst, on)); }
int game_call_vs_colours(struct w2c_game *inst, uint32_t packed) { GUARDED(w2c_game_game_vs_colours(inst, packed)); }
int game_call_vs_rematch(struct w2c_game *inst, int32_t force, uint32_t *state) { GUARDED(*state = w2c_game_game_vs_rematch(inst, (uint32_t)force)); }
int game_call_vs_score(struct w2c_game *inst, uint32_t player, uint32_t *score) { GUARDED(*score = w2c_game_game_vs_score(inst, player)); }
int game_call_vs_quit(struct w2c_game *inst) { GUARDED(w2c_game_game_vs_quit(inst)); }
int game_call_vs_cams(struct w2c_game *inst, uint32_t n) { GUARDED(w2c_game_game_vs_cams(inst, n)); }
int game_call_view_voids(struct w2c_game *inst, uint32_t packed) { GUARDED(w2c_game_game_view_voids(inst, packed)); }
int game_call_vs_view(struct w2c_game *inst, uint32_t k, uint32_t *present) { GUARDED(*present = w2c_game_game_vs_view(inst, k)); }
int game_call_coop(struct w2c_game *inst, uint32_t n, uint32_t *st) { GUARDED(*st = w2c_game_game_coop(inst, n)); }
int game_call_coop_leave(struct w2c_game *inst, uint32_t k) { GUARDED(w2c_game_game_coop_leave(inst, k)); }
int game_call_coop_switch(struct w2c_game *inst, uint32_t k) { GUARDED(w2c_game_game_coop_switch(inst, k)); }
int game_call_coop_answer(struct w2c_game *inst, uint32_t packed) { GUARDED(w2c_game_game_coop_answer(inst, packed)); }
int game_call_coop_groups(struct w2c_game *inst, uint32_t split_all, uint32_t *groups) { GUARDED(*groups = w2c_game_game_coop_groups(inst, split_all)); }
int game_call_coop_hud_left(struct w2c_game *inst, uint32_t mask) { GUARDED(w2c_game_game_coop_hud_left(inst, mask)); }
int game_call_coop_bubble_colour(struct w2c_game *inst, uint32_t *asked) { GUARDED(*asked = w2c_game_game_coop_bubble_colour(inst)); }
int game_call_coop_hud_view(struct w2c_game *inst, uint32_t *present) { GUARDED(*present = w2c_game_game_coop_hud_view(inst)); }
int game_call_coop_hud_taken(struct w2c_game *inst) { GUARDED(w2c_game_game_coop_hud_taken(inst)); }
int game_call_coop_msg_line(struct w2c_game *inst, uint32_t *line) { GUARDED(*line = w2c_game_game_coop_msg_line(inst)); }
int game_call_mg_turn(struct w2c_game *inst, uint32_t *present) { GUARDED(*present = w2c_game_game_mg_turn(inst)); }
int game_call_mg_gap_view(struct w2c_game *inst, uint32_t field, uint32_t *present) { GUARDED(*present = w2c_game_game_mg_gap_view(inst, field)); }
int game_call_coop_msg_view(struct w2c_game *inst, uint32_t *present) { GUARDED(*present = w2c_game_game_coop_msg_view(inst)); }
int game_call_battle(struct w2c_game *inst, uint32_t k, uint32_t *b) { GUARDED(*b = w2c_game_game_battle(inst, k)); }
int game_call_battle_view(struct w2c_game *inst, uint32_t *v) { GUARDED(*v = w2c_game_game_battle_view(inst)); }
int game_call_battle_weapon(struct w2c_game *inst, uint32_t k, uint32_t *w) { GUARDED(*w = w2c_game_game_battle_weapon(inst, k)); }
int game_call_battle_ammo(struct w2c_game *inst, uint32_t *a) { GUARDED(*a = w2c_game_game_battle_ammo(inst)); }
int game_call_water_shadows(struct w2c_game *inst, uint32_t *a) { GUARDED(*a = w2c_game_game_water_shadows(inst)); }
int game_call_cam_hidden_alpha(struct w2c_game *inst, uint32_t *a) { GUARDED(*a = w2c_game_game_cam_hidden_alpha(inst)); }
int game_call_vs_colour_note(struct w2c_game *inst, uint32_t *a) { GUARDED(*a = w2c_game_game_vs_colour_note(inst)); }
int game_call_audio_idle(struct w2c_game *inst) { GUARDED(w2c_game_game_audio_idle(inst)); }
int game_call_coop_hall_state(struct w2c_game *inst, uint32_t *st) { GUARDED(*st = w2c_game_game_coop_hall_state(inst)); }
int game_call_coop_team(struct w2c_game *inst, uint32_t *team) { GUARDED(*team = w2c_game_game_coop_team(inst)); }
int game_call_hold_frame(struct w2c_game *inst, uint32_t *hold) { GUARDED(*hold = w2c_game_game_hold_frame(inst)); }
int game_call_fx(struct w2c_game *inst, uint32_t *addr) { GUARDED(*addr = w2c_game_game_fx(inst)); }
int game_call_rumble(struct w2c_game *inst, uint32_t *ev) { GUARDED(*ev = w2c_game_game_rumble(inst)); }
int game_call_coop_row(struct w2c_game *inst, uint32_t k, uint32_t *row) { GUARDED(*row = w2c_game_game_coop_row(inst, k)); }
int game_call_coop_mark(struct w2c_game *inst, uint32_t i, uint32_t *mark) { GUARDED(*mark = w2c_game_game_coop_mark(inst, i)); }
int game_call_coop_pad(struct w2c_game *inst, uint32_t k, uint32_t keys, int32_t sx, int32_t sy, int32_t cx, int32_t cy) { GUARDED(w2c_game_game_coop_pad(inst, k, keys, (uint32_t)sx, (uint32_t)sy, (uint32_t)cx, (uint32_t)cy)); }
int game_call_sound_mode(struct w2c_game *inst, int32_t want, uint32_t *cur) { GUARDED(*cur = w2c_game_game_sound_mode(inst, (uint32_t)want)); }
int game_call_vs_fig_pal(struct w2c_game *inst, uint32_t *b) { GUARDED(*b = w2c_game_game_vs_fig_pal(inst)); }
int game_call_vs_rules(struct w2c_game *inst, uint32_t r) { GUARDED(w2c_game_game_vs_rules(inst, r)); }
int game_call_vs_super(struct w2c_game *inst, uint32_t *a) { GUARDED(*a = w2c_game_game_vs_super(inst)); }
int game_call_battle_portal(struct w2c_game *inst, uint32_t *a) { GUARDED(*a = w2c_game_game_battle_portal(inst)); }
int game_call_battle_result(struct w2c_game *inst, uint32_t k, uint32_t *b) { GUARDED(*b = w2c_game_game_battle_result(inst, k)); }
int game_call_coop_figs(struct w2c_game *inst, uint32_t *a) { GUARDED(*a = w2c_game_game_coop_figs(inst)); }
int game_call_vs_time(struct w2c_game *inst, uint32_t *t) { GUARDED(*t = w2c_game_game_vs_time(inst)); }
int game_call_vs_go(struct w2c_game *inst, uint32_t players) { GUARDED(w2c_game_game_vs_go(inst, players)); }
int game_call_vs_course(struct w2c_game *inst, uint32_t *course) { GUARDED(*course = w2c_game_game_vs_course(inst)); }
const char *game_trap_name(int code) { return wasm_rt_strerror((wasm_rt_trap_t)code); }
uint8_t *game_memory(struct w2c_game *inst) { return w2c_game_memory(inst)->data; }
uint64_t game_memory_size(struct w2c_game *inst) { return w2c_game_memory(inst)->size; }

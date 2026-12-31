// Trap-guarded calls into the recompiled game (wasm2c output). Each returns 0,
// or the wasm trap code if the guest trapped (the runtime's setjmp lives in C).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
struct w2c_game;
struct w2c_wasi__snapshot__preview1;

struct w2c_sm64ds;
struct w2c_sm64ds *sm64ds_host_create(struct w2c_game *inst);   // the host's own imports (core/game/ppu_host.cpp)
int game_instantiate(struct w2c_game *inst, struct w2c_wasi__snapshot__preview1 *wasi);
int game_call_initialize(struct w2c_game *inst);
int game_call_frame(struct w2c_game *inst, uint32_t *frame);
int game_call_subframe(struct w2c_game *inst, uint32_t *frame);   // native 120: a refresh between two DS ones (VBlank only)
int game_call_present(struct w2c_game *inst, uint32_t *present);
int game_call_present_hires(struct w2c_game *inst, uint32_t *present);
int game_call_audio(struct w2c_game *inst, uint32_t *audio);   // {samples, frames, sound mode, stage}
int game_call_audio_native(struct w2c_game *inst, uint32_t on); // 1: dry mix; the host renders the sound mode
int game_call_audio_quality(struct w2c_game *inst, uint32_t q); // 0 Original (the DS's playback), 1 Enhanced, 2 Cinematic
int game_call_input(struct w2c_game *inst, uint32_t keys, int32_t x, int32_t y, uint32_t down);
int game_call_cam(struct w2c_game *inst, int32_t x, int32_t max_rate, uint32_t arrows);   // right stick -4096..4096 (right +); arrows bit 0 shows the camera arrows, bit 1 culls for a 16:9 view
int game_call_stick(struct w2c_game *inst, int32_t x, int32_t y);
int game_call_look(struct w2c_game *inst, uint32_t on, int32_t x, int32_t y);   // first-person look (hold L two seconds): on, the right stick   // left stick, -4096..4096 (y up)
int game_call_warp(struct w2c_game *inst, int32_t sublevel);   // Go to level: load that sublevel once in play
int game_call_minigames(struct w2c_game *inst);   // Debug -> Minigames: the minigame select, every minigame on it
int game_call_native_exact(struct w2c_game *inst, uint32_t on);   // Frame rate DS-exact: the rules whole once a DS step
int game_call_smooth_joints(struct w2c_game *inst, uint32_t on);   // Graphics -> Smooth joints (game/skin.cpp)
int game_call_ds_play(struct w2c_game *inst, uint32_t on);   // Display -> Play as on the DS: the port's play changes give the DS's (game_rt.cpp g_ds_play)
int game_call_move_mode(struct w2c_game *inst, uint32_t mode);   // Controls -> Movement: 0 DS, 1 N64, 2 Modern 3D (game_rt.cpp sm64ds_move_*)
int game_call_flight(struct w2c_game *inst, uint32_t on);   // Graphics -> Cannon flight: the camera's wider view in flight (game_rt.cpp)
int game_call_vs_hold(struct w2c_game *inst, uint32_t on);   // the VS colour page is up: a full lobby waits
int game_call_vs_colours(struct w2c_game *inst, uint32_t packed);   // each player's VS colour (bit 31 set, a byte a player), 0 the DS's
int game_call_vs_rematch(struct w2c_game *inst, int32_t force, uint32_t *state);   // after a match: hand this game an answer (0 continue, 1 quit; -1 none); its own (seq << 8 | answer)
int game_call_vs_score(struct w2c_game *inst, uint32_t player, uint32_t *score);   // a VS player's stars | coins << 8 at the results, ~0 not playing
int game_call_vs_quit(struct w2c_game *inst);   // split screen VS, Quit VS from the pause: leave the session, to the title
int game_call_vs_cams(struct w2c_game *inst, uint32_t n);   // VS as one game: players with a camera of their own (0/1 none)
int game_call_view_voids(struct w2c_game *inst, uint32_t packed);   // split screen: the other parts' void past the room's edge, 4 bits a player (1-3)
int game_call_vs_view(struct w2c_game *inst, uint32_t k, uint32_t *present);   // VS as one game: player k's picture drawn; its HiresPresent (0 none)
int game_call_coop(struct w2c_game *inst, uint32_t n, uint32_t *st);   // co-op adventure: the team (0/1 off); st bit 0 the game in the adventure, bits 8.. the players seated
int game_call_coop_leave(struct w2c_game *inst, uint32_t k);   // ... player k left (the last takes their place)
int game_call_coop_switch(struct w2c_game *inst, uint32_t k);   // ... player k's Select, a short press: their next character
int game_call_coop_answer(struct w2c_game *inst, uint32_t packed);   // ... the adventure's start answered: bits 0-2 players (1 solo), 8+4k each one's character; bit 31 keep the team as is
int game_call_coop_groups(struct w2c_game *inst, uint32_t split_all, uint32_t *groups);   // ... each player's group's leader, 2 bits each (a part a group)
int game_call_coop_hud_left(struct w2c_game *inst, uint32_t mask);   // ... the moving split line: which leaders' HUDs go to the left corner
int game_call_mg_turn(struct w2c_game *inst, uint32_t *present);   // Mario's 3D minigames: the other screen drawn too, before a step (0: none now)
int game_call_mg_gap_view(struct w2c_game *inst, uint32_t field, uint32_t *present);   // a minigame over both screens: what is between them (field: the screens' scenery alone), 0 none
int game_call_coop_msg_view(struct w2c_game *inst, uint32_t *present);   // co-op: a team message's own picture (its box alone), 0 none
int game_call_coop_bubble_colour(struct w2c_game *inst, uint32_t *asked);   // co-op: in a bubble, L / R for a Yoshi colour: bits 0-3 next, 4-7 previous, 8-11 whose L / R do that
int game_call_coop_hud_view(struct w2c_game *inst, uint32_t *present);   // co-op, split: the counters' own picture (kCoopHudCell), 0 none
int game_call_coop_hud_taken(struct w2c_game *inst);   // ... taken: the game's own sprite palettes back
int game_call_coop_msg_line(struct w2c_game *inst, uint32_t *line);   // ... two parts above and below: a co-op message up in one (bits 16-17), bits 8-9 whose
int game_call_battle(struct w2c_game *inst, uint32_t k, uint32_t *b);   // ... VS Battle: player k's power, lives, out (bit 31 Battle on)
int game_call_battle_view(struct w2c_game *inst, uint32_t *v);   // VS Battle: this machine's player (bits 0-1); bit 31 while the game would show its counters
int game_call_battle_weapon(struct w2c_game *inst, uint32_t k, uint32_t *w);   // VS Battle: player k's weapon (bits 0-3: 1 the Bob-omb Cannon, 2 the Bullet Bill Launcher), shots (4-7), just picked up (8)
int game_call_battle_ammo(struct w2c_game *inst, uint32_t *addr);   // VS Battle: the ammo pickups (int32 count, then x, y, z, kind each), 0 none
int game_call_water_shadows(struct w2c_game *inst, uint32_t *addr);
int game_call_cam_hidden_alpha(struct w2c_game *inst, uint32_t *alpha);   // the alpha marking a player the camera stands in (0 none)   // shadows on the water: count, then x, y, z, size, shape each
int game_call_vs_colour_note(struct w2c_game *inst, uint32_t *addr);   // the spot note's VS colour lines (text)
int game_call_audio_idle(struct w2c_game *inst);   // one frame of sound, the game held
int game_call_coop_hall_state(struct w2c_game *inst, uint32_t *st);   // the co-op start's hall: 1 asked for, 2 up, 4 board asked, 8 two pads; 16+ frames since asked
int game_call_coop_team(struct w2c_game *inst, uint32_t *team);   // ... the team's counters for the split screen's top middle (bit 31 shown)
int game_call_hold_frame(struct w2c_game *inst, uint32_t *hold);   // 1: an in-between frame (a pause opening or closing) -- keep showing the last picture
int game_call_fx(struct w2c_game *inst, uint32_t *addr);   // collection / impact effects: the oldest waiting (its address: kind, x, y, z, frame; 0 none)
int game_call_rumble(struct w2c_game *inst, uint32_t *ev);   // controller rumble: the oldest waiting event (0 none; rumble_poll)
int game_call_coop_row(struct w2c_game *inst, uint32_t k, uint32_t *row);   // co-op, two parts above and below: player k's lives row (bit 31, lives, health << 8, character << 12, out << 14, leader << 16)
int game_call_coop_mark(struct w2c_game *inst, uint32_t i, uint32_t *mark);   // split screen: player i on player 1's map (bit 31 on it, x + 128, y + 128 << 9, character << 24, heading: rt/coop.cpp)
int game_call_coop_pad(struct w2c_game *inst, uint32_t k, uint32_t keys, int32_t sx, int32_t sy, int32_t cx, int32_t cy);   // ... player k's controller
int game_call_sound_mode(struct w2c_game *inst, int32_t want, uint32_t *cur);   // the game's Sound option (0 Surround, 1 Headphones, 2 Stereo): want or -1; the current back
int game_call_vs_fig_pal(struct w2c_game *inst, uint32_t *b);   // VS: the hall figures' palette base (player n: + 2n)
int game_call_vs_rules(struct w2c_game *inst, uint32_t rules);   // VS stars: 0 classic, 1 more spots + Super Star
int game_call_vs_super(struct w2c_game *inst, uint32_t *addr);   // the VS Super Star: float[4] place (view units) + frames since, 0 none
int game_call_battle_portal(struct w2c_game *inst, uint32_t *addr);
int game_call_battle_result(struct w2c_game *inst, uint32_t k, uint32_t *b);   // VS Battle's results: player k as the match ended (as game_battle's low bits; bit 31 a Battle's)   // VS Battle, the slide's portal: int32[3] its foot (world units), 0 none
int game_call_coop_figs(struct w2c_game *inst, uint32_t *addr);   // the co-op hall's figures' feet (float[4][4], view units), 0 none
int game_call_vs_time(struct w2c_game *inst, uint32_t *t);   // VS: seconds left | 0x10000 time up; ~0 unknown
int game_call_vs_go(struct w2c_game *inst, uint32_t players);   // the VS colour page done: the lobby starts once that many are in
int game_call_vs_course(struct w2c_game *inst, uint32_t *course);   // the VS course chosen (0-3, +0x100 while choosing), ~0 none
int game_call_view(struct w2c_game *inst, uint32_t tall);   // a view taller than 4:3: (4:3) / its aspect, x4096 (0: none)
const char *game_trap_name(int code);
uint8_t *game_memory(struct w2c_game *inst);
uint64_t game_memory_size(struct w2c_game *inst);   // (its bytes: game_memory's valid addresses)
#ifdef __cplusplus
}
#endif

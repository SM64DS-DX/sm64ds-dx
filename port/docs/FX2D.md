# The 2D effects (render-time looks and light on the DS's 2D)

Built 2026-12-08. Looks (tint, exposure, saturation), selective bloom and soft drop shadows on the 2D graphics as the renderer composes
them, at any scale: one sprite or a few, a rectangle, a whole layer, or a whole screen's 2D. Opt-in: with no effect
for a screen nothing new runs (no pass, no picture, no texture) and the output is byte-identical to before (golden).

## Where it fits

```
core/scene/fx2d.{h,cpp}          the effect list (JSON), the demos, and per frame per screen: Fx2DParams (16 groups,
                                 a group per layer slot and for the scene) + the local mask (a group per pixel per slot)
core/scene/tiles_screen.cpp      calls fx2d_frame for each screen from its final layer maps; while effects are on it
                                 keeps `lsrc` (each stack entry's TileRefs slot, or the 3D figure it is) as it re-stacks
renderer/shader_types.h          Fx2DGroup / Fx2DParams (shared C++ / Slang)
renderer/shaders/lib/c2d_common  C2D_FX: two more targets (emissive buffer, keep mask), fx2_use / fx2_grade / fx2_out
renderer/shaders/c2d_*_fx_fs     the compose's effects builds: c2d_base_fs / c2d_layer_fs #included with C2D_FX
renderer/shaders/lib/fx2d_common the sRGB curve both ways, one group's look in linear light
renderer/shaders/quad_fs         (q.tiles 128) the halo added in linear light after the master brightness, faded with it,
                                 off the keep mask; (q.tiles 256) the drop shadow darkens what lies under it, not its caster;
                                 (q.tiles 512, hi3d) the world_* look on the 3D: its blurred picture mixed in, graded
renderer/metal/pass3d.mm         worldSoft: after the 3D pass, the 3D screen's picture made smaller (Lanczos) and blurred
renderer/metal/compose.mm        compose2D picks the fx pipelines per screen; bloom2D / shadow2D: mip level + one MPS
                                 Gaussian (blur2D; the shadow's offset is the blur's source offset)
renderer/metal/upload.mm         hands tiles2d the list; uploads a screen's mask (R8Uint 2D array, LW x 192 x 10)
renderer/metal/pipelines.mm      _c2d_base_fx_pipe / _c2d_layer_fx_pipe (4 attachments)
```

It reuses the existing per-layer compose (compose2D: one full-screen triangle per layer slot, the GPU's premultiplied
blending, the DS's draw order and alpha untouched): a look is applied to each layer's art in the same draw, before the
game's own blend or fade (`layer_fx`), so it is clipped to exactly the pixels of its target. Bloom sources write into
one shared emissive buffer in that same pass (a layer drawn over a source hides its light as it hides its colour);
that buffer is blurred once per screen at a reduced size and composited in quad_fs, which already reads the compose's
pictures. No per-sprite blur, no new pass when off.

## Order (predictable, documented in fx2d.h)

At a pixel of one layer slot: **scene's group, then the layer's, then the pixel's own** (region or sprite). Each
grades on top of the one before; their blooms add. A pixel has one own group: sprite entries over region entries,
the later entry in the list over the earlier. Two scene (or two layer) entries: the later wins. `override` drops the
broader groups at its pixels; `keep` drops the scene's look and keeps the halo off (HUD text, cursors).

Where an effect **originates** is the mask (its pixels); where its **result appears**: a look only on those pixels
(clipped), a bloom's light anywhere its blur reaches on that screen (spills past the source; clipped to the screen's
box, so separate viewports never bleed into each other).

## Enabling and tuning

- In game: **Debug -> 2D effects**: Off / Demo: local glow / Demo: scene grade / Demo: both / From file. Not saved.
  The demos are for Bob-omb sorting (Minigames, row 8). Test runs: `--set fx2d=1..4`.
- From file: `SM64DS_FX2D=/path/effects.json`, else `<texture pack>/fx2d.json`; read once (restart to reload).
- **Display -> HUD shadows** (Off by default; off for DS original): every sprite outside the minigames (play's HUD, the
  touch screen's icons and buttons, the menus' sprites) casts a soft drop shadow down and right -- the built-in entry
  `{"scene": "game", "layers": ["obj"], "shadow": 0.45, "shadow_offset": [0.75, 0.75], "shadow_radius": 1}`, first in
  the list. VS's and co-op's own overlay pictures (split.mm: the boards, the team counter, the small POWER meters) are
  not the DS's 2D: they get the same shadow from split.mm's hudShadow (split_fs_shadow: the picture's alpha, a 5 x 5
  binomial blur, drawn under it in black), its offset and softness in DS pixels of the player's picture.
  In the minigames only their HUD casts it: `{"scene": "minigame", "layers": ["obj"], "tiles": [512, 767], ...}` --
  the shared minigame HUD sheet (d_2d_mg_common_ncg: score/time/coin digits, SCORE / HIGH SCORE / TIME, the coin,
  the hearts), which every minigame loads at OBJ tile 512 (SM64DS_FX2D_TRACE over all 36 rows: nothing else of theirs
  in 512-767; their own sprites lie below or from 768 up).
- **Display -> Glowing art** (Off by default; off for DS original): art-authored emission. A textures/ui_scoped.json
  tile entry (key + tile_addr + pal_addr + scene?) may add `"emit": 1.5` (strength: a multiple of the art's own linear
  colour, as "bloom"), `"emit_tint": [r, g, b]`, `"emit_radius": 6` (DS pixels) and `"emit_png": "work/.../x_emit.png"`
  (32 x 32, white = gives light, black/clear = not; taken per DS texel, its 4 x 4 block half lit or more; none = the
  whole tile). fx2d_frame finds each layer pixel's art by its tile reference as tiles2d does (pack::ui_tile_key +
  address + palette, this minigame first), checks the mask at the stored texel, and puts the pixel in a group with
  that light (lights of one emit/tint/radius share a group; an effect list's own entry for the pixel wins). The halo
  comes from the hi-res art's colour; the mask works at the DS's texel. Tile entries only (not "place" or
  "card_cell" ones yet). Proof of the mask: Bob-omb sorting with a top-half mask on two lights, 224 -> 160 lit px.
- **Display -> Minigame effects** (Off by default; off for DS original): kMinigameFx, game by game. Pinball (scene
  0x178): the lit board cell (top, pal 7, tiles 384-391 / 448-455 / 512: a lit digit is its unlit tile + 40; table 2's
  reels, pal 7 406-439, left out) blooms 0.9 warm, radius 7; the hit / pocket sparkles (pal 7, tiles 128-255, both
  screens) bloom 0.9 gold, radius 7. Keyed on the DS's own lit sprites, so it shows exactly while the game lights them.
  Test runs reach a played Pinball ball with `--tap 128,60..120` (a drag down the plunger, 2 frames a step) at ~1300.
  Also in it, with `"keep": true` (the halo round them, their own art exactly as drawn): Pinball's big side stars while
  the DS draws them lit (pal 3, tiles 18 / 22 / 146 / 150 -- unlit 12 / 16 / 140 / 144: 20 frames after the ball kicks
  one, KickGate, and blinking as the round's last balls burst), table 2's Piranha catching a ball (pal 6, tiles 388-395,
  `"affine": true`: the 97 frames it spins away rotated / scaled; idle ones are plain sprites); Hide and Boo Seek's torch
  spot and beam (0x183, top, pal 6 -- nothing else there in the game); Super Mario Slot's payout lamp (0x16c, bottom
  BG1: the red frame round the reels, shown only while SlotLamp_Tick blinks it after a win). Left out: the Pinball
  spinner (always spinning) and the Slot's lit pay-table box (its halo browned the row's text, background art that
  shows through it). Test runs: ten plunges at different strengths (`--tap 128,60..Y` every 240 frames from 1300)
  light stars and feed Piranhas; the Slot's reels stop on `--tap 56,120` / `128,120` / `200,120`.
  Then (2026-12-11): Roulette's winning cell (0x17f bottom, pal 0 tiles 0-7 / 36, the blinking box on the stop tile)
  lit +0.35 stops with a pale halo; a faint warm `world_edge` (casino light) on Roulette's and Picture Poker's 3D;
  YOU WIN (shared banner 9: tiles 896-919, pal 10; TOO BAD / GAME OVER pal 9; START is pal 10 too but at the top) in
  the seven casino scenes, `rect` [0, 128, 256, 64]; Loves Me's low sun (`world_glow` 0.35 from 0.6, warm: the 3D's
  bright parts; the painted sky is 2D, left as painted). Roulette and Picture Poker play themselves with taps
  (Poker: `--tap 128,88` every 50 frames); Loves Me's petals come off with drags outward from the flower's centre.
- **Display -> HUD highlights** (Off by default; off for DS original): the star counter glows a moment when it shows a
  new star (`"hud": "stars", "drive": "star_get"`, bloom 0.9 warm, up in 0.08 s, out over 0.5 s) and the POWER meter
  pulses once a second while it shows two wedges or fewer (`"hud": "power", "drive": "low_health"`, a soft red glow and
  +0.2 stops at the beat's top). The HUD's groups are the sprites dMeter_c's RenderStarCount / RenderHealthMeter drew
  (game_rt.cpp sm64ds_hud_group, hostfix_manual.json), found in the OAM shown by content like the widescreen HUD's, so
  they follow the counters to either screen, the corner map and each co-op/VS player's own picture. The drives run on
  game time (HiresPresent::hud_time) from the frame the state shows; with nothing to show the entries are not there (no
  pass). Test runs: `SM64DS_FX2D_STAR=<frame>`, `SM64DS_DIE=lives,health@frame`.
- **Display -> Pause blur** (Off by default; off for DS original): while the game is paused (gGamePaused: hud_state bit
  30) the 3D behind the pause screen is softened -- `{"scene": "game", "drive": "paused", "rise": 0.25, "fall": 0.15,
  "world_blur": 3, "world_saturation": 0.65, "world_exposure": -0.25}` -- an exponential ease, so the first paused
  picture is already softened and the first one back in play mostly clear. The pause screen's 2D stays sharp.
- **Display -> Hit flash** (Off by default; off for DS original): when the picture's player is hurt (the player
  states Hurt, HurtWater, BurnFire, BurnLava, Electrocute, Squish, DeadHit -- the moments rumble uses; hud_state bits
  14-21 count them, the picture's own player's in co-op and split views) its 3D's edges flash a soft red: `{"drive":
  "hit", "rise": 0.03, "fall": 0.35, "world_edge": [1, 0.15, 0.1], "world_edge_amount": 0.7}` -- a colour filter
  toward the edges (quad_fs hi3d: from ~40% of the way out, most at the corners). Test runs: `SM64DS_FX2D_HIT=<frame>`.
- **Display -> Menu star glow** (Off by default; off for DS original): on the file select and the star select the gold
  stars have a faint warm gold haze round them. These stars are 3D (the star select's star models, star_body04; the
  file boards' star, a 24-texel square of the boards' sheet file_menu_*), and the star select's ground is white, where
  a glow adds nothing -- so not an fx2d entry: the Bounce games' outline glow (after_kernel f.w 2, gold, ~6 DS pixels
  out, 0.42 at most), its triangles picked in build.cpp by texture (keys' low 48 bits) and placed by their own screen
  place (the boards have their own viewports: sil_vs w 2/3). In the boards' square only its gold pixels are star and its
  dark outline is left as it is; the grey stars (not got yet) have none. The moment: game_rt's hud_state bit 26 (the
  title program's file select, its state [2] 8) and 27 (dScStarSel_c's Behavior ran: g_starsel_frame).
  `SM64DS_MENU_STAR_TRACE=1` lists the triangles it looks at.
- **Display -> Menu halo glow** (Off by default; off for DS original): in the minigames' menus and games, the white
  halo round the pick (ui.mm drawPointer: the VS boards' rounded halo, mg_cursor_texture, and the outline halo,
  mg_outline_texture) glows a little brighter for a moment each time the pick moves -- up in 0.05 s, out over ~0.25 s
  (halo_brighten, on game time: hud_time; a pick seen again after 0.2 s away brightens again, so the first picture of
  a halo is already lit). Not an fx2d entry: the halo's own glow drawn a second time (a glow-only texture, cached with
  the halo's), 0.85 at most, a touch warm ({1, 0.9, 0.66}) -- warm white on the menus' pale backdrop barely shows. Same
  shape, same place; the Bounce games (their Mario glow) and the rung of Mario's Slides are left as they are. The halo
  shows in Touchless mode (`--set touchless=1` in test runs).
- **Display -> Frost corners** (Off by default; off for DS original): on the snow courses (Cool, Cool Mountain,
  Snowman's Land: gCurrentSublevel 10 and 19) the 3D picture's corners faintly frosted -- a little softer and a faint
  milky veil there, the frost's inner edge gently uneven (smooth noise): `{"scene": "game", "sublevel": [10, 19],
  "world_frost": 0.5, "world_frost_tint": [0.86, 0.94, 1], "world_frost_radius": 4}`. Faint on purpose (the user: subtle, not gimmicky): no sparkle, no
  crystals drawn, nothing moving. Always on in those stages, from their first picture.
- **Display -> Star glow** (Off by default; off for DS original): when the picture's player collects a star or a Bowser
  key the world's bright parts glow warm gold a moment: `{"drive": "got", "rise": 0.1, "fall": 1.5, "world_glow": 0.9,
  "world_glow_tint": [1, 0.8, 0.45], "world_glow_from": 0.35, "world_glow_radius": 10, "world_exposure": 0.12}`. The
  glow is worldSoft's blurred picture added where it is brighter than `world_glow_from` (quad_fs hi3d). The moment: the
  star's pickup (daStar_c::CheckPickup's sm64ds_rumble_star, a player's) and the key's (daObjKey_c, a new hostfix:
  sm64ds_got_key) count up hud_state bits 22-25, the picture's player's. Test run: `SM64DS_SPAWN="178,1,0,10,0@3150"`
  (a star at Mario on Bob-omb Battlefield: collected at once).
- **Display -> Coin and 1-up flashes** (Off by default; off for DS original): the coin counter pops a little gold light
  for each coin it counts and flashes brighter and longer at each hundred; the lives counter flashes green when it shows
  a life more. `{"hud": "coins", "drive": "count_up", "count": "coins", "every": 100, "small": 0.4, "rise": 0.04,
  "fall": 0.8, "bloom": 1.6, "radius": 8, "bloom_tint": [1, 0.82, 0.4], "exposure": 0.25}` and the lives' (`"hud":
  "lives"`, `"count": "lives"`, green). The coin counter and the lives counter are HUD groups 3 and 4 (RenderCoinCount,
  RenderLifeCount bracketed by sm64ds_hud_group); HiresPresent::hud_counts carries the counts as the counters on screen
  show them -- the newest draw whose sprites are all in the OAM shown (the OAM can be a draw behind the game's count:
  read from the game, the flash began a picture before the new digits). A pop's first picture is already a step into
  its rise (lit on the picture the count shows; the hit flash the same). Test runs: `SM64DS_COINS="n@frame;..."`,
  `SM64DS_DIE=lives,health@frame`.
- **Display -> Power-up tint** (Off by default; off for DS original): while the picture's player has a power-up its 3D
  picture's edges take on the power-up's colour (a `world_edge` filter, as the hit flash's): wings gold [1, 0.78, 0.35],
  metal steel blue [0.55, 0.68, 0.95], vanish violet [0.7, 0.5, 1], balloon pink [1, 0.55, 0.8], mega warm
  [1, 0.62, 0.35] (0.55 at the corners), Fire Yoshi orange [1, 0.5, 0.25] (0.5). `{"drive": "power_up", "power":
  "wings", "rise": 0.5, "fall": 0.6, ...}`: an exponential ease in and out; while it runs out (its timer below 0x3f, the
  frames the DS blinks the power-up: HiresPresent::power bit 8) a 3 Hz pulse, 0.2-1 of it. A hit's flash (0.7) wins
  while it shows. HiresPresent::power: daPly_c's mIsFire, mIsMetal, mIsVanish, mIsBalloon, mHasWings, mIsMega of the
  picture's player (co-op/split: each its own), timers mPowerupTimer / mBalloonTimer / mMegaTimer. Test runs:
  `SM64DS_POWER=wings,frames@frame` (the flag and timer set; the game runs it down and ends it), `SM64DS_POWER_TRACE=1`.
- **Display -> Text box shadow** (Off by default; off for DS original): while a dialogue or sign box shows, the 3D
  seen through it is frosted (blurred 6 DS px: worldSoft's picture, mixed in only inside the box's window) and the box
  casts a soft shadow round it, moved [2, 3] DS px, 0.5 dark at most, fading over 10 DS px (never inside the box):
  `{"drive": "text_box", "box_frost": 6, "box_shadow": 0.5, "box_shadow_radius": 10, "box_shadow_offset": [2, 3]}`.
  The box is Message::UpdateWindow's window 0, on the engine the message uses: HiresPresent text_box / text_rect carry
  it while window 0 is on and its registers are the box's own (so another use of window 0 is never taken for it), so
  the effect follows the window as it opens and closes, from its first frame. Under it, a fix for everyone in hi-res:
  the DS's darkening (or the sign's lightening) inside the box had been laid on the whole 3D picture -- the host did the
  3D's fade with no window; TileRefs::pix bit 31 now marks where the windows turn the colour effect off, and quad_fs
  leaves the 3D's fade off there (the box a rectangle again, as in DS mode). Test runs: `SM64DS_MSG=id@frame` (hex id:
  the player is spoken to, from that frame on, the first frame it can be).
- **Display -> Smooth wipes** (Off by default; off for DS original): the minigames' star and circle wipes (dWipe_c: the
  DS's two windows rewritten every line from a table) drawn round at the window's size -- quad_fs wipe_in / wipe_cov:
  the shape in the tables' own terms (BuildStarTable's four parts, BuildCircleTable's radius) from the table shown
  (HiresPresent wipe / wipe_size, from d_wipe.cpp's BuildTable hostfix), its edge 1.25 DS px inside the DS's stepped
  one (inside it everything is what the DS shows there), 4 x 4 samples a window pixel, the backdrop (WINOUT 0: nothing
  else) outside. Before it, the port drew no wipe at all: with no HBlank, every line had line 0's window (empty: the
  screen cut to the backdrop at once). ntr::ppu_win_lines now gives the PPU each line's WIN0H / WIN1H from the table
  (PpuJob::win_lines), as the DS's HBlank handler does -- that part is the DS's own picture, always on.
- Finding targets: `SM64DS_FX2D_TRACE=<frame>` (or `<first>-<last>`: every frame in it the run draws) prints each screen's OAM entries (place, size, tile, palette), the
  sprite palettes' boxes, and each effect's pixel count per slot that frame. `SM64DS_REF_AT=x0,y0,x1,y1,screen` (tiles2d's
  existing probe) prints a pixel's layers.

```json
{"effects": [
  {"name": "lights", "scene": "0x172", "screen": "bottom", "layers": ["obj"], "pal": 1, "tiles": 26,
   "bloom": 6, "radius": 10, "bloom_tint": [0.7, 1.0, 0.7], "override": true},
  {"name": "lamps", "screen": "bottom", "rect": [10, 5, 21, 13], "chroma": 0.45, "bloom": 3, "radius": 5},
  {"name": "night", "tint": [0.75, 0.85, 1.2], "exposure": -0.9, "saturation": 0.5},
  {"name": "HUD", "screen": "top", "layers": ["obj"], "pal": 14, "keep": true}
]}
```

Targets: `screen` top/bottom; `scene` (a minigame scene id, "game": no minigame, or "minigame": any minigame); `layers` bg0-bg3 / obj / ds (the DS's own picture where
no layer has pack art, and the backdrop); `rect` [x, y, w, h] DS pixels; `oam` n or [a, b]; `tiles` n or [a, b] (the
OAM entry's tile number; [a, b] is a range, both ends in); `affine` true / false (only the sprites the DS draws
rotated / scaled, or only the plain ones); `pal` (16-colour OBJ palette); `chroma` 0-1 (mask: only
that saturated a DS colour); `hud` "stars" / "power" / "coins" / "lives" (the course HUD's star counter / POWER
meter / coin counter / lives counter, wherever drawn); `sublevel` n or [n, ...] (the stages: gCurrentSublevel,
HiresPresent::sublevel).
Drives (`drive`): "star_get" (`rise`, `fall` seconds), "low_health" (`low` wedges, `period` seconds), "paused"
(`rise`, `fall`: toward on while the game is paused, off after), "hit" (`rise`, `fall`: from the step the player is hurt), "text_box" (on
while the message box shows), "power_up" (`power` fire / metal / vanish / balloon / wings / mega: `rise`, `fall`,
pulsing while it runs out), "count_up" (`count` stars / coins / lives: a flash as the counter shows a higher count,
full past a multiple of `every`, `small` of one otherwise) and "got" (`rise`, `fall`: from the step the picture's player
collects a star or a key) scale the entry's looks, light and shadow by 0-1 from
the game's state; without one an entry is always on.
The 3D under a screen's 2D (`world_*`, the screen with the 3D): `world_blur` DS pixels, `world_saturation`,
`world_exposure` stops, `world_edge` [r, g, b] a colour filter toward its edges and `world_edge_amount` how much at the
corners, `world_glow` a glow from its bright parts (`world_glow_tint`, from brightness `world_glow_from`,
`world_glow_radius` DS pixels soft), `world_frost` a frost in its corners, how much at the very corner (the 3D there
`world_frost_radius` DS pixels softer and veiled toward `world_frost_tint`) -- the strongest blur, edge, glow and frost of the entries, their grades multiplied. An entry with only these is no 2D
group (no compose pass for it). The message box (`box_*`, the screen the box is on): `box_frost` DS pixels of blur
through it, `box_shadow` 0-1, `box_shadow_radius` DS pixels, `box_shadow_offset` [x, y] -- no 2D group either.
Sprite filters pick OAM entries; a minigame figure in 3D is in when one of its sprites is.
Looks, applied in this order: `exposure` stops, `saturation` (1 as is), `tint` [r, g, b] (a linear colour filter:
`"saturation": 0` with a tint gives shades of that colour). Light: `bloom` intensity (a multiple of
the target's own linear colour -- not a brightness threshold, so white UI never blooms unless marked), `bloom_tint`,
`radius` in DS pixels (~where the halo fades; the same at any window size or Retina scale). Shadow: `shadow` opacity
0-1, `shadow_offset` [x, y] DS pixels (default [0.75, 0.75]), `shadow_radius` DS pixels (its soft edge, default 1): cast
on the layers beneath and the 3D, never on the caster's own pixels (the art stays sharp; a drawn outline is not doubled).

## Cost

Off: nothing. On, per screen with effects: the compose writes two more targets (RGBA16F emissive + RGBA8 keep mask --
keep, shadow, caster -- the compose's size; stored only with a bloom / a shadow), the mask upload (~650 KB) when an entry is local, and with a bloom one
mipmap build and one MPS Gaussian at the mip level where sigma is 2.5-5 texels (a constant cost whatever the radius); with a shadow, the same again on the keep mask. A world_* look: one Lanczos scale of the 3D picture to the size where
the blur's sigma is 2.5-5 texels and one MPS Gaussian there (only while an entry's drive is above 0).

## Limits found in the current renderer

- Effects need the composed 2D path (hi-res 2D with the tile packs; not LCD/CRT, not DS mode): there each layer is drawn
  on its own. Without packs the DS's 2D is one flattened picture -- only `ds`/scene looks could apply, not done.
- Where no layer has pack art the DS's own picture is drawn whole (the base pass): layer and sprite targets do not
  reach those pixels (slot 9 / `ds` and the scene's do).
- The 3D layer (play's world between lo and hi) is not graded and does not hide emissive light; the halo goes over it.
  The other way round, **Graphics -> 2D matches the 3D** (compose.mm match2D, m2d_bright_kernel, quad_fs q.tiles
  4096 / 8192) gives the 3D's screen's 2D the 3D's level grade and bloom, outside this system (no entry, no mask).
- One bloom radius a screen (the largest of its blooms): one shared buffer, one blur. Likewise one shadow offset and
  softness a screen.
- 15 groups a screen; a pixel has one own (local) group per layer slot.
- Local masks cover the 4:3 screen (256 columns); widescreen margins get scene and layer looks only.
- The render targets are RGBA8 (lo/hi): a look's exposure past 1.0 clips; the halo itself is added in float.
- The mask follows the DS's slot stack, rebuilt every game frame on the CPU from TileRefs; an OAM selector is per
  frame (entries move as a game reuses them -- prefer `tiles`/`pal` for a kind of sprite).

## Adding the next effects (same targets, same order)

- **Masked ripple / distortion**: a per-group offset field (e.g. `ripple` amplitude, wavelength, speed in Fx2DGroup's
  spare pads, time in Fx2DParams) read in c2d_layer_fx_fs before `layer_art`: p += offset where the pixel's group has
  it. The local mask is the clip; sampling the layer's own art keeps it inside the layer.
- **Layer blur**: draw the target layer alone into a picture (one more pass of c2d_layer_fx_fs with a slot filter), blur
  it like bloom2D (mip + MPS), and composite in its place: needs the layer split out of the lo/hi stack, so a target
  layer is drawn to its own picture and laid back between the others.
- **Final-output dithering**: quad_fs's last step (after the halo), a blue-noise offset of 1/255 before the drawable's
  quantisation; scene-wide, `keep` honoured from the keep mask.

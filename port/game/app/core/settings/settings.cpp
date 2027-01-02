// The option table (settings.h): what the in-game menu lists, tab by tab, with each row's values and one line of help;
// saved through the platform's preferences (NSUserDefaults on the Mac).
#include "core/settings/settings.h"
#include "core/pack/addons.h"
#include "core/input/replay.h"   // g_cli_set
#include "core/ui/i18n.h"
#include "core/app/pacing.h"   // preset_probe_*
#include "core/app/session.h"  // g_settings_live: only the live game writes the saved settings
#include "platform/platform.h"

#include <algorithm>
#include <map>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

Settings g_set;
std::function<void(const char *key)> g_settings_changed;

const int go_level_sublevel[] = {-1, 1, 2, 4, 5, 3, 50, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 33, 32, 34, 44, 45, 46, 47, 48, 49, 35, 36, 37, 38, 39, 40, 51, 42, 43};   // by row of Go to level

void settings_refresh_packs_into(std::vector<SettingTab> &tabs);
std::vector<SettingTab> &settings_tabs() {
    static std::vector<SettingTab> tabs = {
        {"Display",
         {
             {"ds_original", "Play as on the DS", {"Off", "On"}, &g_set.ds_original,
              "Everything as the DS had it: its look at 30 fps (Graphics -> Preset: DS original), its sound (Audio "
              "quality Original, no room reverb), its camera and controls (Original camera, DS movement, up dives, the cannon's aim) "
              "and VS's classic star spots. Off puts back what you had."},
             {"fullscreen", "Full screen", {"Off (a window)", "On"}, &g_set.fullscreen,
              "The game fills the screen, and starts that way. Control-Command-F or the window's green button switch it too; the choice is kept for the next start."},
             {"layout", "Screen layout", {"", "Focus", "Stacked", "Side by side", "Single", "Single + map"}, &g_set.layout,
              "Focus: the main screen large, the other inset or beside it. Stacked: as on a DS. Single + map: in play only the main screen, the touch screen a see-through map in a corner (menus show both).", 1, -1},
             {"swap", "Main screen", {"Top", "Touch screen"}, &g_set.swap,
              "Which DS screen is the large one. Tab swaps them too. Split screen always shows the game large."},
             {"touchless", "Touchless mode", {"Auto (with a controller)", "On", "Off"}, &g_set.touchless,
              "Everything on one screen, for a controller or keyboard and mouse: the map in a corner, no camera arrows or touch prompts, a simpler pause."},
             {"widescreen", "Widescreen", {"Off (4:3)", "On (16:9)", "Fill the screen"}, &g_set.widescreen,
              "Widens the game's view to 16:9. Fill takes your screen's own shape: no bars on a 16:10 one, more to each side on an ultra-wide. Things just past the original edges may pop in."},
             {"language", "Language", {"Auto (system language)", "English", "Fran\u00E7ais", "Deutsch", "Italiano", "Espa\u00F1ol"}, &g_set.language,
              "The game's language: its text, signs and menus. Auto follows the system's language when it is French, German, Italian or Spanish, and is English otherwise. A change applies when the game starts again."},
             {"hints", "Button hints", {"Off", "On"}, &g_set.hints,
              "Along the foot of the menus, the buttons that work there and what they do, as your controller shows them (or the keys). On one screen (touchless) and in VS."},
         }},
        {"Interface",
         {
             {"hud_wide", "Widescreen HUD", {"Centred (4:3)", "At the edges"}, &g_set.hud_wide,
              "In widescreen, the counters at the sides move out to the screen's edges, as far in as on a 4:3 screen."},
             {"counters", "Lives and stars", {"Auto", "Touch screen", "Main screen"}, &g_set.counters,
              "Where the life and star counters go. Auto: on the main screen, under the coins, in Single + map; on the touch screen otherwise."},
             {"map_still", "Map", {"Turns with the camera", "Stays still"}, &g_set.map_still,
              "Turns with the camera: as on the DS. Stays still: north is always up, and your marker moves and turns on the map instead. In split screen the shared map always stays still."},
             {"map_size", "Corner map size", {"Small", "Medium", "Large"}, &g_set.map_size,
              "Single + map: how big the corner map is."},
             {"map_opacity", "Corner map opacity", {"25%", "50%", "75%", "100%"}, &g_set.map_opacity,
              "Single + map: how solid the corner map is drawn over the game."},
             // (the minigames')
             {"mg_gap", "Seamless minigames", {"Off", "On"}, &g_set.mg_gap,
              "Minigames played over both screens as one picture, the DS's space between the two filled in. Off: two separate screens, a little bigger."},
             {"mg_models", "Minigame characters in 3D", {"Off", "On"}, &g_set.mg_models,
              "Characters in the minigames drawn from the game's own 3D models, posed as the DS's pictures of them, instead of those flat pictures."},
             {"mg_fx", "Minigame effects", {"Off", "On"}, &g_set.mg_fx,
              "Light in the minigames, game by game (Pinball so far): a lit number on the board glows warm, and the sparkles of a ball landing flash with a soft halo. Needs the texture pack."},
             {"smooth_wipe", "Smooth wipes", {"Off", "On"}, &g_set.smooth_wipe,
              "The star and circle that open and close the minigames drawn with smooth edges at full resolution, instead of the DS's stepped lines. Needs the texture pack."},
             {"menu_halo", "Menu halo glow", {"Off", "On"}, &g_set.menu_halo,
              "In the minigames' menus and games, the white halo round your pick glows a little brighter for a moment each time the pick moves."},
             {"sharp_text", "Sharp text", {"Off", "On"}, &g_set.sharp_text,
              "Dialogue, signs, course and star names and menu text drawn letter by letter from the high-resolution fonts."},
             {"hud_shadow", "HUD shadows", {"Off", "On"}, &g_set.hud_shadow,
              "A soft drop shadow under the counters, icons and other on-screen pictures (in the minigames, their scores, timers and buttons), so they stand off the game behind them. The pictures themselves stay sharp. Needs the texture pack."},
             {"hud_fx", "HUD highlights", {"Off", "On"}, &g_set.hud_fx,
              "The star counter glows a moment when it shows a new star, and the POWER meter pulses gently while your health is low. Needs the texture pack."},
             {"text_box", "Text box shadow", {"Off", "On"}, &g_set.text_box,
              "Dialogue and sign boxes cast a soft shadow, and the world seen through them is frosted: blurred, so the words stand out. Needs the texture pack."},
             {"hit_flash", "Hit flash", {"Off", "On"}, &g_set.hit_flash,
              "When you are hurt, the edges of your picture flash a soft red for a moment. In co-op and split screen, each player's own picture. Needs the texture pack."},
             {"got_glow", "Star glow", {"Off", "On"}, &g_set.got_glow,
              "When you collect a star or a Bowser key, the bright parts of the world glow warm gold for a moment. In co-op and split screen, the collector's own picture. Needs the texture pack."},
             {"count_flash", "Coin and 1-up flashes", {"Off", "On"}, &g_set.count_flash,
              "The coin counter pops with a little gold light for each coin, brighter at every hundred, and the lives counter flashes green when you get a life. Needs the texture pack."},
             {"power_tint", "Power-up tint", {"Off", "On"}, &g_set.power_tint,
              "While you have a power-up, the edges of your picture take on a faint tint of its colour, pulsing as it runs out. In co-op and split screen, each player's own picture. Needs the texture pack."},
             {"frost_corners", "Frost corners", {"Off", "On"}, &g_set.frost_corners,
              "On the snow courses, the corners of the picture are faintly frosted: a little softer and cooler there. Needs the texture pack."},
             {"pause_blur", "Pause blur", {"Off", "On"}, &g_set.pause_blur,
              "While the game is paused, the world behind the pause screen softens: a little blurred, less colourful and slightly darker. The pause screen itself stays sharp. Needs the texture pack."},
             {"menu_star", "Menu star glow", {"Off", "On"}, &g_set.menu_star,
              "On the file select and the star select, the gold stars have a faint warm haze around them. Needs the texture pack."},
             {"art_glow", "Glowing art", {"Off", "On"}, &g_set.art_glow,
              "Lit parts of the hi-res 2D art glow softly, where the art itself is drawn lit: lamps, lights and screens the artwork marks as giving light. Needs the texture pack."},
             {"match_2d", "2D matches the 3D", {"Off", "On"}, &g_set.match_2d,
              "The counters and pictures drawn over the 3D take its colour look and glow (with Colour grading and Bloom "
              "on), so they sit in the level's light instead of looking pasted on."},
             {"filter2d", "2D screen filter", {"Sharp", "LCD grid", "CRT", "Smooth"}, &g_set.filter2d,
              "How 2D art without an upscaled tile is drawn. Smooth rounds its pixel edges (Scale4x)."},
             {"integer2d", "2D scaling", {"Fill", "Whole pixels"}, &g_set.integer2d,
              "Whole pixels keeps every DS pixel the same size (with a border)."},
         }},
        {"Graphics",
         {
             // (Custom is shown, never chosen: the menu steps DS original ... Ultra)
             {"preset", "Preset", {"Custom", "DS original", "Low", "Medium", "High", "Ultra"}, &g_set.preset,
              "Sets the rows together. DS original: the DS's look, 30 fps. Low: new textures at 67%, costly effects off. "
              "Medium: shadow mapped, screen space, at 75%. High: full resolution. Ultra: High ray traced. Resolution and "
              "Frame rate stay yours to change.", 0, -1, {1, 2, 3, 4, 5}},
             {"pick_preset", "Pick preset", {"(stay)", "Measure this computer"}, &g_set.pick_preset,
              "As on the first start: a few seconds of play measured at High once the menu is closed, then the best "
              "preset that keeps 60 frames a second chosen (and saved)."},
             // (Mixed is shown, never chosen)
             {"raytrace", "Ray tracing", {"Off", "Mixed", "On"}, &g_set.raytrace,
              "Shadows, ambient occlusion and reflections traced through the whole scene instead of from depth maps and "
              "the picture -- the sharpest, and about twice the cost. Off: none of them ray traced, no rays at all. "
              "Mixed: some of the three are.", 0, -1, {0, 2}},
             {"texpack", "Texture packs", {"Off", "On"}, &g_set.texpack,
              "The upscaled 3D textures and 2D tiles."},
             {"texfilter", "Texture filtering", {"Off", "On"}, &g_set.texfilter,
              "Smooth, mipmapped and anisotropic texture sampling."},
             {"materials", "Material effects", {"Off", "On"}, &g_set.materials,
              "Shine on coins and stars, highlights on metal, ice and water, glowing lava."},
             {"lighting", "Lighting", {"DS (per vertex)", "Per pixel"}, &g_set.lighting,
              "Per pixel lights lit models (Mario, enemies) smoothly instead of per vertex."},
             {"curved", "Rounded models", {"Off", "On"}, &g_set.curved,
              "Characters and enemies drawn on curved surfaces through their corners, so their low-poly outlines round out; hard edges stay sharp."},
             {"smooth_joints", "Smooth joints", {"Off", "On"}, &g_set.smooth_joints,
              "Characters and enemies bend smoothly at their joints -- shoulders, hips, knees -- instead of the DS's folds, "
              "where a triangle turned inside out shows as a dark wedge (under Mario's arms)."},
             // (these three in the menu's order: off, the quicker one, ray traced -- the best last; the saved numbers
             //  kept. Shadows' 2 was "Both", the DS's blobs with ray-traced shadows -- gone: setting_fix)
             {"shadows", "Shadows", {"DS blobs", "Ray traced", "Ray traced", "Shadow mapped"}, &g_set.shadows,
              "Everything solid casts shadows from the scene's light. Shadow mapped: from depth maps -- much quicker, any "
              "computer; a little softer. Ray traced: the sharpest.", 0, -1, {0, 3, 1}},
             {"ao", "Ambient occlusion", {"Off", "Ray traced", "Screen space"}, &g_set.ao,
              "Soft contact shading in corners and under objects. Screen space: from the picture itself -- much quicker, "
              "any computer; it only sees what is on the screen. Ray traced: from the whole scene.", 0, -1, {0, 2, 1}},
             {"reflections", "Reflections", {"Off", "Ray traced", "Screen space"}, &g_set.reflections,
              "Water, ice and shiny surfaces reflect the scene. Screen space: from the picture itself -- much quicker, any "
              "computer; it only reflects what is on the screen. Ray traced: from the whole scene.", 0, -1, {0, 2, 1}},
             {"bloom", "Bloom", {"Off", "Subtle", "Strong"}, &g_set.bloom,
              "A glow around bright things: stars, coins, lava, the sun."},
             {"sun_rays", "Sun rays", {"Off", "On"}, &g_set.sun_rays,
              "Light shafts streaming from the sun where the sky shows it, past hills, trees and clouds."},
             {"sun_glare", "Sun glare", {"Off", "On"}, &g_set.sun_glare,
              "Looking toward the sun: a warm veil of light and faint lens reflections (with Sun rays on)."},
             {"hdr", "HDR", {"Off", "On"}, &g_set.hdr,
              "Extended dynamic range on displays that have it: real highlights for bloom and shine."},
             {"dof", "Depth of field", {"Off", "Subtle", "Strong"}, &g_set.dof,
              "The far distance softly out of focus, as in modern Mario games, so what's near you stands out. Everything around you stays sharp."},
             {"grading", "Colour grading", {"Off", "Subtle", "Full"}, &g_set.grading,
              "Each level its own colour look, as the kingdoms of modern Mario games: sunny and bright on Bob-omb Battlefield, cool on the snow, hot in the lava, cold and grey in the haunted house."},
             {"motion_blur", "Motion blur", {"Off", "On"}, &g_set.motion_blur,
              "In fast moments -- sliding, a long fall, flying from a cannon -- the world rushing past blurs a little, while you stay sharp. Walking, running and turning the camera stay crisp."},
             {"light_shafts", "Light shafts", {"Off", "On"}, &g_set.light_shafts,
              "Indoors, soft beams of daylight fall through the castle's stained-glass windows, and lamps have a faint glow in the air around them."},
             {"eye_adapt", "Eye adaptation", {"Off", "On"}, &g_set.eye_adapt,
              "Going from bright places into dark ones, the picture starts a little dark and your eyes adjust over a moment or so; stepping back out into the light, it is briefly a little bright. Once your eyes have adjusted, everything looks as normal."},
             {"rim_light", "Rim lighting", {"Off", "On"}, &g_set.rim_light,
              "A soft light round the edges of characters, enemies and items, as in modern Mario games, so they stand out from the scenery."},
             {"silhouette", "Silhouette through walls", {"Off", "On"}, &g_set.silhouette,
              "When the scenery hides most of you, your character shows through it as a pale shape with a light edge, so you never lose them behind a wall or a tree."},
             {"fog", "Fog", {"Off", "On"}, &g_set.fog, "The DS's distance fog, where a level uses it."},
             {"draw_distance", "Draw distance", {"Original", "Far (2x)", "Very far (4x)", "Furthest (8x)"}, &g_set.draw_distance,
              "How far away enemies and items are drawn, so they no longer pop in. They still wake and act at the DS's own distance."},
             {"outlines", "Cel shading", {"Off", "On"}, &g_set.outlines,
              "Ink outlines and banded lighting, a cartoon look."},
         }},
        {"World",
         {
             {"ambience", "Weather and ambience", {"Off", "On"}, &g_set.ambience,
              "Snow and blowing sand by level, sparkles in the sky levels; embers and heat haze over lava, shimmer in the desert."},
             {"grass", "Grass and flowers", {"Off", "On"}, &g_set.grass,
              "3D grass blades and meadow flowers on grassy ground, swaying in the wind and parting where characters walk."},
             {"footprints", "Footprints", {"Off", "On"}, &g_set.footprints,
              "Characters leave footprints in sand and snow, fading after a while."},
             {"impact_fx", "Sparkles and dust", {"Off", "On"}, &g_set.impact_fx,
              "Sparkles burst from coins and stars as they're taken, and a ring of dust rises where a ground pound or a long fall lands."},
             {"pound_wave", "Ground-pound shockwave", {"Off", "On"}, &g_set.pound_wave,
              "A ground pound sends a faint ripple out across the ground around where you land."},
             {"cannon_fx", "Cannon flight", {"Off", "On"}, &g_set.cannon_fx,
              "Shot from a cannon: a blast and flash at its mouth, speed lines and the world blurring toward the edges "
              "round where you're heading, wind streaks, a faint trail, a slightly wider view, the rush of the wind, and "
              "dust where you land (a spark on a wall)."},
         }},
        {"Performance",
         {
             {"framerate", "Frame rate", {"30 fps (original)", "60 fps (interpolated)", "60 fps (native, experimental)", "120 fps (native, experimental)", "60 fps (DS-exact)", "120 fps (DS-exact)"}, &g_set.framerate,
              "The game updates 30 times a second; interpolated 60 fps draws blended in-between frames. Native runs the game itself 60 or 120 times a second, in sub-steps (close to the DS, not exact). DS-exact runs the game's rules exactly as the DS does, 30 times a second, and draws each in-between frame part-way from one step to the next (120 needs a 120 Hz display to show)."},
             {"resolution", "Resolution", {"DS (256x192)", "50%", "67%", "75%", "85%", "Full (window)"}, &g_set.resolution,
              "The 3D's resolution: the window's, a share of it (upscaled to the window -- the picture softer, much "
              "quicker), or the DS's own 256x192. The Preset sets it; change it here and the preset stays."},
             {"upscaler", "Upscaling", {"Simple", "MetalFX", "MetalFX Temporal"}, &g_set.upscaler,
              "How a resolution below the window's is brought up to it (and Dynamic resolution's). Simple: filtered, the "
              "softest. MetalFX: Apple's upscaler, sharp edges. MetalFX Temporal: builds the detail up over several "
              "frames, for smoother, steadier edges, but costs more: at 50% about as much as MetalFX at 75%."},
             {"dyn_res", "Dynamic resolution", {"Off", "On"}, &g_set.dyn_res,
              "When a scene is too heavy to keep the frame rate, the 3D is drawn at a lower resolution (down to 50% of the "
              "window, MetalFX upscaling it) instead of the frame rate dropping, and back up when there is room. Not with the "
              "Temporal upscalers or in split screen."},
             {"render_thread", "Render thread", {"Off", "On"}, &g_set.render_thread,
              "Hands each picture to the graphics chip on a thread of its own while the game runs its next step, so the "
              "processor keeps up with higher frame rates. Off: everything on one thread, as before (if anything looks wrong)."},
             {"split_quality", "Split screen", {"Smoother", "Sharper"}, &g_set.split_quality,
              "When this Mac can't draw every player's picture 60 times a second at full size: Smoother keeps 60 with the pictures drawn a little smaller (softer); Sharper keeps them full size at 30. (With the frame rate at 60 or 120.)"},
         }},
        {"Audio",
         {
             {"volume", "Volume", {}, &g_set.volume, "Overall volume.", 0, 10},
             {"audio_quality", "Audio quality", {"Original", "Enhanced", "Cinematic"}, &g_set.audio_quality,
              "Original plays the sound as the DS does. Enhanced keeps the same music and sounds but plays every "
              "instrument cleanly and adds room reverb and muffling under water. Cinematic adds deeper bass, more reverb and stronger muffling."},
             {"ambient_sound", "Ambient sound", {"Off", "Subtle", "Full"}, &g_set.ambient_sound,
              "The world sounding where it is: water lapping, waterfalls, lava, flames, birds in the trees, the "
              "ship's creaks, and wind that rises with height (Enhanced and Cinematic)."},
             {"reverb", "Room reverb", {"Off", "On"}, &g_set.reverb,
              "Reverb in the castle, caves and other interiors, as the N64 original had."},
             {"sound_mode", "Sound mode", {"Stereo", "Surround", "Headphones"}, &g_set.sound_mode,
              "The game's own Sound option (on the DS, the wrench on the title screen)."},
             {"spatial", "Spatial audio", {"Follow sound mode", "Always", "Never"}, &g_set.spatial,
              "Apple's spatial audio for the Surround and Headphones sound modes."},
             {"native_effects", "Sound processing", {"DS original", "Native"}, &g_set.native_effects,
              "DS original keeps the game's own surround and headphone tricks."},
         }},
        {"Controls",
         {
             {"ctl_buttons", "Change buttons", {"Open...", "Open..."}, &g_set.ctl_buttons,
              "Choose which button or key does each DS button, for each kind of controller and the keyboard."},
             {"ctl_sticks", "Sticks", {"Open...", "Open..."}, &g_set.ctl_sticks,
              "Each stick's dead zone, full-speed point and response, with a live tester."},
             {"movement", "Movement", {"DS", "N64", "Modern 3D"}, &g_set.movement,
              "How Mario moves. DS: the DS's own rules. N64: speed builds with the tilt, a steady turn, little steering in the air, and the N64's tight wall kick and jump timing. Modern 3D: speed follows the tilt, quick turnarounds, full steering in the air, a moment to jump after a ledge, a roll (crouch, then attack), a jump or a dive (attack) out of a ground pound, and swimming toward the stick (jump rises, crouch dives, crouch then attack dashes). VS always plays DS."},
             {"cam_style", "Camera", {"Original (DS)", "Modern"}, &g_set.cam_style,
              "Modern keeps the camera on your side of walls (it eases in near them and back out after) and fades pillars, trees and posts in the way. Original is the DS's camera as it was."},
             {"cam_speed", "Camera speed", {"Slow", "Normal", "Fast"}, &g_set.cam_speed,
              "How fast the right stick turns the camera at full tilt."},
             {"mouse_speed", "Mouse speed", {"Very slow", "Slow", "Normal", "Fast", "Very fast"}, &g_set.mouse_speed,
              "How far the camera turns when you drag with the mouse."},
             {"cam_invert", "Invert camera", {"Off", "On"}, &g_set.cam_invert,
              "Turn the camera the other way with the right stick or the mouse."},
             {"cam_arrows", "Camera arrows", {"Auto", "Hidden", "Shown"}, &g_set.cam_arrows,
              "The DS's camera buttons and turn arrows. Auto hides them while a controller is connected."},
             {"swim_invert", "Swimming", {"Up dives (DS)", "Up swims up"}, &g_set.swim_invert,
              "Which way pushing up on the stick turns Mario under water. The DS dives on up, like a plane's controls. Modern 3D movement swims level instead."},
             {"cannon_invert", "Invert cannon aim", {"Off", "On"}, &g_set.cannon_invert,
              "While aiming a cannon, the stick's up and down are swapped from the DS's."},
             {"rumble", "Rumble", {"Off", "Light", "Normal", "Strong"}, &g_set.rumble,
              "The controller rumbles as things happen: hurt, burnt or shocked, a hard landing or a ground pound, Bowser's quakes, a cannon's shot, a star, a light tick for each coin."},
             {"gyro", "Gyro pointer", {"Off", "On"}, &g_set.gyro,
              "Tilt the controller to move the touch-screen pointer (R2 touches, L2 centres)."},
             {"pointer_speed", "Pointer speed", {"Slow", "Normal", "Fast"}, &g_set.pointer_speed,
              "How fast tilting the controller moves the pointer."},
         }},
        {"Multiplayer",
         {
             {"coop_screen", "Co-op screen", {"Shared when close", "Always split"}, &g_set.coop_screen,
              "Playing the adventure together: Shared when close shows one picture (player 1's camera) while everyone is near each other, and splits the screen when someone wanders off. Always split keeps a part for each player."},
             {"coop_split2", "Co-op split (2 players)", {"Side by side", "Above and below"}, &g_set.coop_split2,
              "Two players in the adventure: the screen split down the middle, or across it -- each player's part the window's whole width and half its height, so you see more round you. On an ultra-wide screen (21:9 and wider) always side by side, each part near 16:9. Three and four players play in quarters, or in a row on an ultra-wide screen."},
             {"coop_line_level", "Co-op line above and below", {"Tilts", "Level"}, &g_set.coop_line_level,
              "Two-player co-op split above and below, apart: the line between the halves tilts toward where player 2 is, or stays level. Player 1 always has the top half."},
             {"vs_split2", "VS split (2 players)", {"Side by side", "Above and below"}, &g_set.vs_split2,
              "Two-player VS on this computer: the screen split down the middle, or across it (each part the window's whole width, half its height). On an ultra-wide screen (21:9 and wider) always side by side. Three and four players play in quarters, or in a row on an ultra-wide screen."},
             {"vs_stars", "VS stars", {"Classic", "More star spots"}, &g_set.vs_stars,
              "VS matches. Classic: the DS's five star spots in its own order, nothing new once all five are taken. More star spots: more places on Castle Grounds, a fresh order every match, stars keep coming until TIME UP, and with 15 seconds left a Super Star worth 3 (the last one)."},
             {"battle_lives", "Battle lives", {"3", "5"}, &g_set.battle_lives,
              "VS Battle mode: how many lives each player has. Lose them all and you're out; the last one standing wins."},
             {"battle_time", "Battle time", {"By course", "2 minutes", "3 minutes", "5 minutes", "Off"}, &g_set.battle_time,
              "VS Battle mode: the time limit. If more than one player is still in when it runs out, the places go by lives left, then power. By course: 4 minutes on the smallest courses up to 8 on the biggest, half as long again with 5 lives. Off: until one player is left."},
             {"battle_song", "Battle music", {"Mario medley", "The DS's"}, &g_set.battle_song,   // (and "New Battle theme", where the pack has one)
              "VS Battle mode, on every course. Mario medley: famous tunes from the series played by a bigger band, made from your own copy of the game. The DS's: each course's own (the DS's VS song, Bob-omb Battlefield's, the cave's...)."},
         }},
        {"Add-ons",
         {
             {"pack", "Texture pack", {"None"}, &g_set.pack,
              "The high-resolution texture pack to use. A change applies when the game starts again."},
             {"voice_pack", "Voice pack", {"None"}, &g_set.voice_pack,
              "The HD voice pack: the characters' voices rebuilt to full quality. Heard with Audio quality Enhanced or Cinematic, and Sound processing not on DS original."},
             {"addon_get", "Get packs", {"Open GameBanana", "Open GameBanana"}, &g_set.addon_get,
              "Download the free HD Texture Pack and HD Voice Pack from GameBanana (in your web browser), then install them with Install pack."},
             {"addon_install", "Install pack", {"Choose a file...", "Choose a file..."}, &g_set.addon_install,
              "Install a texture pack or a voice pack from its .zip download (it goes in Application Support/SM64DS/packs)."},
             {"addon_remove", "Remove texture pack", {"Remove...", "Remove..."}, &g_set.addon_remove,
              "Move the chosen texture pack to the Trash."},
             {"addon_remove_voices", "Remove voice pack", {"Remove...", "Remove..."}, &g_set.addon_remove_voices,
              "Move the chosen voice pack to the Trash."},
             {"addon_folder", "Add-ons folder", {"Show in Finder", "Show in Finder"}, &g_set.addon_folder,
              "Open the folder the packs are kept in."},
         }},
        {"Debug",
         {
             {"go_level", "Go to level", {"(stay)", "Castle grounds", "Castle: main hall", "Castle: basement", "Castle: upper floors", "Castle: back courtyard", "Castle: Rec Room", "1 Bob-omb Battlefield", "2 Whomp's Fortress", "3 Jolly Roger Bay", "3 Jolly Roger Bay: ship", "4 Cool, Cool Mountain", "4 Cool, Cool Mountain: slide", "5 Big Boo's Haunt", "6 Hazy Maze Cave", "7 Lethal Lava Land", "7 Lethal Lava Land: volcano", "8 Shifting Sand Land", "8 Shifting Sand Land: pyramid", "9 Dire, Dire Docks", "10 Snowman's Land", "10 Snowman's Land: igloo", "11 Wet-Dry World", "12 Tall, Tall Mountain", "12 Tall, Tall Mountain: slide", "13 Tiny-Huge Island (tiny)", "13 Tiny-Huge Island (huge)", "13 Tiny-Huge Island: inside", "14 Tick Tock Clock", "15 Rainbow Ride", "Princess's Secret Slide", "Secret Aquarium", "Cavern of the Metal Cap", "Vanish Cap Under the Moat", "Wing Mario Over the Rainbow", "Goomboss Battle", "Goomboss Battle: arena", "Big Boo Battle", "Big Boo Battle: arena", "Chief Chilly Challenge", "Chief Chilly Challenge: arena", "Bowser in the Dark World", "Bowser in the Dark World: fight", "Bowser in the Fire Sea", "Bowser in the Fire Sea: fight", "Bowser in the Sky", "Bowser in the Sky: fight", "Versus: castle grounds", "Versus: fort", "Versus: island"}, &g_set.go_level,
              "For testing: pick a level, close the menu, and the game goes there once you are in the castle or a course (a course through its star select). Not saved between launches."},
             {"minigames", "Minigames", {"(stay)", "Open the minigame select"}, &g_set.minigames,
              "For testing: close the menu and the minigame select opens with every minigame on it, for every character, whatever you have unlocked. Your own unlocks are kept: they come back as a game starts or you leave the select."},
             {"fx2d", "2D effects", {"Off", "Demo: local glow", "Demo: scene grade", "Demo: both", "From file"}, &g_set.fx2d,
              "For testing the 2D effects: glow and colour looks on sprites, regions, layers or a whole screen. The demos are made for the Bob-omb sorting minigame. From file reads fx2d.json in the texture pack's folder. Not saved between launches."},
         }},
    };
    // Debug (go to a level, the minigame select, the 2D effect demos): the project build only, not a build to share
    static bool debug_once = (std::string(SM64DS_REPO_ROOT).empty() && !tabs.empty() && std::string(tabs.back().name) == "Debug"
                                  ? (tabs.pop_back(), true) : true);
    (void)debug_once;
    static bool packs_once = (settings_refresh_packs_into(tabs), true);
    static bool theme_once = [] {   // Battle music: the pack's own theme, if it has one
        std::error_code ec;
        if (std::filesystem::exists(addon_textures_dir() + "/music/battle_theme.sseq", ec))
            for (SettingTab &t : tabs)
                for (SettingRow &r : t.rows)
                    if (std::string(r.key) == "battle_song") r.values.push_back("New Battle theme");
        return true;
    }();
    (void)theme_once;
    (void)packs_once;
    return tabs;
}

// the Texture pack and Voice pack rows' values: the installed packs of each kind by name, then None
static std::vector<std::string> g_pack_ids, g_pack_names, g_voice_ids, g_voice_names;
static void refresh_kind(std::vector<SettingTab> &tabs, AddonKind kind, const char *key, std::vector<std::string> &ids,
                         std::vector<std::string> &names, int &value) {
    ids.clear();
    names.clear();
    for (const AddonPack &p : addon_packs(kind)) {
        ids.push_back(p.id);
        names.push_back(p.version.empty() ? p.name : p.name + " " + p.version);
    }
    // a build run from the project with no voice pack installed plays the project's (addon_voices_dir)
    if (kind == AddonKind::voices && ids.empty() && !addon_project_voices_dir().empty()) {
        ids.push_back("");
        names.push_back("Project voices");
    }
    ids.push_back("none");
    names.push_back("None");
    const std::string active = addon_active_id(kind);
    value = 0;   // (nothing chosen yet: the first, as addon_textures_dir / addon_voices_dir take it)
    for (size_t i = 0; i < ids.size(); ++i)
        if (ids[i] == active) value = (int)i;
    for (SettingTab &t : tabs)
        for (SettingRow &r : t.rows)
            if (std::string(r.key) == key) {
                r.values.clear();
                for (const std::string &n : names) r.values.push_back(n.c_str());
            }
}
void settings_refresh_packs_into(std::vector<SettingTab> &tabs) {
    refresh_kind(tabs, AddonKind::textures, "pack", g_pack_ids, g_pack_names, g_set.pack);
    refresh_kind(tabs, AddonKind::voices, "voice_pack", g_voice_ids, g_voice_names, g_set.voice_pack);
    // Get packs says when a newer one goes with this version of the app, and what it brings
    static const SettingRow *const plain = [&] { for (SettingTab &t : tabs) for (SettingRow &r : t.rows) if (std::string(r.key) == "addon_get") return new SettingRow(r); return (SettingRow *)nullptr; }();
    const PackUpdate tex = addon_news(AddonKind::textures), voi = addon_news(AddonKind::voices);
    const char *news = !tex.what.empty() ? tex.what.back() : !voi.what.empty() ? voi.what.back() : nullptr;
    for (SettingTab &t : tabs)
        for (SettingRow &r : t.rows)
            if (plain && std::string(r.key) == "addon_get") {
                r.values = news ? std::vector<const char *>{"Newer pack available", "Newer pack available"} : plain->values;
                r.help = news ? news : plain->help;
            }
}
void settings_refresh_packs() { settings_refresh_packs_into(settings_tabs()); }
const std::vector<std::string> &settings_pack_ids() { return g_pack_ids; }
const std::vector<std::string> &settings_voice_pack_ids() { return g_voice_ids; }

DeviceCaps g_caps;

// Graphics -> Preset: the overall settings. Ray tracing is its own row, on by default for Ultra only. Each row's
// value by preset (DS original, Low, Medium, High, Ultra; -1 left as it is), and how it counts:
//   Match -- the preset shows only while the row is v (or lo..hi: Depth of field's Strong; draw distance 4x or 8x at High
//            and Ultra, so High with Ray tracing turned on reads Ultra, and Ultra with it off High)
//   Free  -- set, then yours to change (Resolution); never turns the preset to Custom
//   Keep  -- as Free, but a rate already above 30 stays (a DS-exact 60 or 120 is kept by Low ... Ultra)
// High is the default: Ultra is High with Ray tracing on (about twice the frame time on an M3 Pro).
struct PresetRow { const char *key; int v[5]; int lo[5]; int hi[5]; enum How { Match, Free, Keep } how = Match; };   // (lo, hi: 0 -- v)
static const PresetRow kPreset[] = {
    {"framerate", {0, 1, 1, 1, 1}, {}, {}, PresetRow::Keep},
    {"resolution", {0, 2, 3, 5, 5}, {}, {}, PresetRow::Free},
    {"texpack", {0, 1, 1, 1, 1}},      {"texfilter", {0, 1, 1, 1, 1}},   {"materials", {0, 1, 1, 1, 1}},
    {"lighting", {0, 1, 1, 1, 1}},     {"curved", {0, 1, 1, 1, 1}},      {"fog", {1, -1, -1, -1, -1}},
    {"smooth_joints", {0, 1, 1, 1, 1}},
    {"shadows", {0, 0, 3, 3, 1}},      {"ao", {0, 0, 2, 2, 1}},          {"reflections", {0, 0, 2, 2, 1}},
    {"sun_rays", {0, 0, 1, 1, 1}},     {"sun_glare", {0, 0, 1, 1, 1}},   {"grass", {0, 0, 1, 1, 1}},
    {"dof", {0, 0, 1, 1, 1}, {}, {0, 0, 2, 2, 2}},
    {"draw_distance", {0, 0, 1, 2, 3}, {0, 0, 0, 2, 2}, {0, 0, 0, 3, 3}},
};
// The looks that are a matter of taste: off for DS original, else left -- back to their defaults on leaving DS original
// if they are all still off there
static const char *const kTaste[] = {"bloom", "hdr", "grading", "rim_light", "silhouette", "outlines", "ambience",
                                     "impact_fx", "footprints", "widescreen", "filter2d", "sharp_text", "mg_models", "hud_shadow", "hud_fx", "pause_blur", "smooth_wipe", "hit_flash", "text_box", "power_tint", "count_flash", "got_glow", "frost_corners", "mg_fx", "art_glow", "menu_star", "menu_halo", "eye_adapt", "light_shafts", "motion_blur", "pound_wave", "match_2d", "cannon_fx"};
// Ray tracing's rows: their ray-traced value and their quick one
static const struct { const char *key; int rt, quick; } kRays[] = {{"shadows", 1, 3}, {"ao", 1, 2}, {"reflections", 1, 2}};

// Display -> Play as on the DS (build the all-tabs DS original switch): the Preset's DS original
// and these rows of the other tabs at the DS's values. On keeps what they were (SM64DS.ds_keep.<key>, SM64DS.ds_keep 1)
// unless that is already kept -- so On, a row changed, On again still goes back to the same -- and Off puts it back
// (nothing kept: the defaults, the preset picked for this computer). Shown On while every one of them is at the DS's.
// (Left: the screen layout, volume, sound mode, camera speed and inversion, rumble, the pointer -- how the game is
//  played here, not what the DS did; and the multiplayer modes the DS never had.)
static const struct { const char *key; int v; } kDsRows[] = {
    {"audio_quality", 0}, {"reverb", 0}, {"native_effects", 0}, {"cam_style", 0}, {"movement", 0}, {"swim_invert", 0}, {"cannon_invert", 0},
    {"vs_stars", 0}, {"map_still", 0},
};

static SettingRow *find_row(const char *key) {
    for (SettingTab &t : settings_tabs())
        for (SettingRow &r : t.rows)
            if (std::string(r.key) == key) return &r;
    return nullptr;
}
static void set_row(SettingRow &r, int v, bool save) {
    if (*r.value == v) return;
    *r.value = v;
    if (save) settings_save(r.key);
    if (g_settings_changed) g_settings_changed(r.key);
}
static int default_of(const SettingRow &r) {   // (the row's value in a fresh Settings)
    static const Settings kDefaults;
    return *reinterpret_cast<const int *>(reinterpret_cast<const char *>(&kDefaults) +
                                          (reinterpret_cast<const char *>(r.value) - reinterpret_cast<const char *>(&g_set)));
}

int g_preset_auto = 0;

float resolution_scale() {
    static const float k[] = {1.0f, 0.5f, 0.67f, 0.75f, 0.85f, 1.0f};
    return k[std::clamp(g_set.resolution, 0, 5)];
}

void settings_raytrace_apply(int v, bool save) {
    int on = 0;
    for (const auto &e : kRays) if (SettingRow *r = find_row(e.key); r && *r->value) ++on;
    for (const auto &e : kRays) {
        SettingRow *r = find_row(e.key);
        if (!r) continue;
        if (v == 2 && (*r->value || !on)) set_row(*r, setting_usable(*r, e.rt), save);   // (none on: all three)
        if (v == 0 && *r->value == e.rt) set_row(*r, e.quick, save);
    }
    settings_preset_sync();
}

void settings_preset_apply(int q, bool save) {
    if (q < 1 || q > 5) return;
    bool taste_off = true;
    for (const char *k : kTaste) if (SettingRow *r = find_row(k); r && *r->value) taste_off = false;
    for (const PresetRow &e : kPreset) {
        SettingRow *r = find_row(e.key);
        if (!r || e.v[q - 1] < 0) continue;
        if (e.how == PresetRow::Keep && e.v[q - 1] && *r->value) continue;
        set_row(*r, setting_usable(*r, e.v[q - 1]), save);
    }
    for (const char *k : kTaste)
        if (SettingRow *r = find_row(k)) {
            if (q == 1) set_row(*r, 0, save);
            else if (taste_off) set_row(*r, setting_usable(*r, default_of(*r)), save);
        }
    settings_preset_sync();
}

void settings_preset_sync() {
    int on = 0, rt = 0;
    for (const auto &e : kRays)
        if (SettingRow *r = find_row(e.key); r && *r->value) { ++on; rt += *r->value == e.rt; }
    g_set.raytrace = !rt ? 0 : rt == on ? 2 : 1;
    g_set.preset = 0;
    const SettingRow *pr = find_row("preset");
    for (int q = 1; q <= 5 && !g_set.preset; ++q) {
        bool blocked = false;
        if (pr) setting_note(*pr, q, &blocked);
        bool all = !blocked;
        for (const PresetRow &e : kPreset) {
            const SettingRow *r = find_row(e.key);
            if (!r || e.how != PresetRow::Match || e.v[q - 1] < 0) continue;
            const int v = e.v[q - 1];
            const int lo = setting_usable(*r, e.lo[q - 1] ? e.lo[q - 1] : v), hi = setting_usable(*r, std::max(v, e.hi[q - 1]));
            if (*r->value < lo || *r->value > hi) all = false;
        }
        if (q == 1)
            for (const char *k : kTaste) if (SettingRow *r = find_row(k); r && *r->value) all = false;
        if (all) g_set.preset = q;
    }
    bool ds = g_set.preset == 1;   // (Play as on the DS: the Preset's DS original and its own rows)
    for (const auto &e : kDsRows) if (SettingRow *r = find_row(e.key); r && *r->value != e.v) ds = false;
    g_set.ds_original = ds;
}

// every row Play as on the DS sets (the Preset's own, its taste rows, kDsRows)
static std::vector<SettingRow *> ds_rows() {
    std::vector<SettingRow *> v;
    for (const PresetRow &e : kPreset) if (SettingRow *r = find_row(e.key)) v.push_back(r);
    for (const char *k : kTaste) if (SettingRow *r = find_row(k)) v.push_back(r);
    for (const auto &e : kDsRows) if (SettingRow *r = find_row(e.key)) v.push_back(r);
    return v;
}
static std::map<std::string, int> g_ds_keep;   // what Play as on the DS put away (a test run: this run only)

void settings_ds_apply(int on, bool save) {
    if (g_ds_keep.empty() && g_settings_live) {   // (kept from an earlier run)
        if (int k = 0; plat::pref_int("SM64DS.ds_keep", k) && k)
            for (SettingRow *r : ds_rows()) if (int v; plat::pref_int(std::string("SM64DS.ds_keep.") + r->key, v)) g_ds_keep[r->key] = v;
    }
    if (on) {
        if (g_ds_keep.empty()) {
            for (SettingRow *r : ds_rows()) g_ds_keep[r->key] = *r->value;
            if (save && g_settings_live) {
                for (const auto &[k, v] : g_ds_keep) plat::set_pref_int("SM64DS.ds_keep." + k, v);
                plat::set_pref_int("SM64DS.ds_keep", 1);
            }
        }
        settings_preset_apply(1, save);
        for (const auto &e : kDsRows) if (SettingRow *r = find_row(e.key)) set_row(*r, e.v, save);
    } else {
        if (g_ds_keep.empty()) {   // nothing kept: the defaults
            settings_preset_apply(g_preset_auto ? g_preset_auto : 4, save);
            for (const auto &e : kDsRows) if (SettingRow *r = find_row(e.key)) set_row(*r, default_of(*r), save);
        } else
            for (SettingRow *r : ds_rows())
                if (auto it = g_ds_keep.find(r->key); it != g_ds_keep.end()) set_row(*r, setting_usable(*r, it->second), save);
        g_ds_keep.clear();
        if (save && g_settings_live) plat::set_pref_int("SM64DS.ds_keep", 0);
    }
    settings_preset_sync();
}

void settings_changed(const char *key) {
    const std::string k = key;
    if (k == "ds_original") settings_ds_apply(g_set.ds_original, true);
    else if (k == "preset") settings_preset_apply(g_set.preset, true);
    else if (k == "raytrace") settings_raytrace_apply(g_set.raytrace, true);
    else {
        settings_save(key);
        settings_preset_sync();
    }
    if (g_settings_changed) g_settings_changed(key);
}

void device_caps_detect() {
    const plat::MachineCaps m = plat::machine_caps();
    // SM64DS_CAPS=rt0|rt1|nofx|noedr (testing): as a Mac without them
    const char *force = std::getenv("SM64DS_CAPS");
    const std::string f = force ? force : "";
    g_caps.rt = m.rt;
    g_caps.metalfx = m.upscaler;
    g_caps.edr = m.hdr;
    if (f.find("rt0") != std::string::npos) g_caps.rt = 0;
    if (f.find("rt1") != std::string::npos) g_caps.rt = std::min(g_caps.rt, 1);
    if (f.find("nofx") != std::string::npos) g_caps.metalfx = false;
    if (f.find("noedr") != std::string::npos) g_caps.edr = false;
    // (ray tracing: off by default everywhere -- the High preset; Ultra turns it on)
    settings_preset_sync();
    if (m.gpu) std::fprintf(stderr, "sm64ds: %s -- ray tracing %s, MetalFX %s, HDR display %s\n", m.gpu_name.c_str(),
                          g_caps.rt == 2 ? "hardware" : g_caps.rt == 1 ? "without hardware (slower)" : "not supported",
                          g_caps.metalfx ? "yes" : "no", g_caps.edr ? "yes" : "no");
}

static const char *const kLangCodes[] = {"en", "fr", "de", "it", "es"};
std::string g_language_running;

const char *language_code(int row, bool follow_system) {
    if (row >= 1 && row <= 5) return kLangCodes[row - 1];
    if (follow_system) {
        const int r = language_row(plat::system_language().c_str());
        if (r >= 1) return kLangCodes[r - 1];
    }
    return "en";   // English always the default
}

int language_row(const char *code) {
    if (!code) return -1;
    std::string c;
    for (const char *p = code; *p && c.size() < 2; ++p) c += (char)std::tolower((unsigned char)*p);
    static const char *const kNames[][2] = {{"en", "english"}, {"fr", "french"}, {"de", "german"}, {"it", "italian"}, {"es", "spanish"}};
    std::string full;
    for (const char *p = code; *p; ++p) full += (char)std::tolower((unsigned char)*p);
    if (full == "auto") return 0;
    for (int i = 0; i < 5; ++i)
        if (full == kNames[i][1] || (c == kNames[i][0] && (full.size() == 2 || full[2] == '-' || full[2] == '_'))) return i + 1;
    return -1;
}

void language_start(bool test_run) {
    const bool cli = g_cli_set.count("language") != 0;
    const char *env = std::getenv("SM64DS_LANG");
    const int env_row = language_row(env);
    if (env && env_row < 0) std::fprintf(stderr, "sm64ds: SM64DS_LANG=%s is not en, fr, de, it or es: English\n", env);
    if (env_row >= 0 && !cli) g_set.language = env_row;
    g_language_running = language_code(g_set.language, !test_run || env_row == 0 || cli);
    plat::set_env("SM64DS_LANG", g_language_running);
    i18n::set_language(g_language_running);   // (the port's own words in the same language)
}

const char *setting_note(const SettingRow &r, int v, bool *blocked) {
    if (blocked) *blocked = false;
    if (std::string(r.key) == "language")   // (only for the chosen value: the menu looks through the others for a note too)
        return v == *r.value && !g_language_running.empty() && g_language_running != language_code(v)
                   ? "The game is still in the language it started in: this one applies when the game starts again." : nullptr;
    if (v <= 0) return nullptr;   // off is always there
    const std::string k = r.key;
    if (k == "shadows" && v == 3) return nullptr;   // (shadow mapped: any Mac)
    if (k == "ao" && v == 2) return nullptr;        // (screen space: any Mac)
    if (k == "reflections" && v == 2) return nullptr;   // (screen space: any Mac)
    if (k == "preset" && v == *r.value && v == g_preset_auto && !preset_probe_running())
        return g_caps.rt == 1 && v == 5 ? "This computer's GPU has no ray-tracing hardware: ray tracing runs on its general cores, so it is slower."
                                        : "Picked for this computer from a measurement of its speed (Debug -> Pick preset measures again).";
    if (k == "preset" && v < 5) return nullptr;   // (DS original ... High: any computer; Ultra is ray traced)
    if (k == "shadows" || k == "ao" || k == "reflections" || k == "preset" || k == "raytrace") {   // (cel shading's outlines: no rays)
        if (g_caps.rt == 0) {
            if (blocked) *blocked = true;
            return "Not supported on this computer: ray tracing needs a GPU that can do it.";
        }
        if (g_caps.rt == 1) return "This computer's GPU has no ray-tracing hardware: ray tracing runs on its general cores, so it is slower.";
    }
    if (k == "upscaler" && !g_caps.metalfx) {
        if (blocked) *blocked = true;
        return "Not supported on this Mac: Apple's MetalFX upscaler is not available on its GPU.";
    }
    if (k == "hdr" && !g_caps.edr) return "None of your displays shows HDR: the picture stays standard range until one that does is connected.";
    if (k == "gyro" && !g_caps.gyro) return "Needs a controller with a gyro (a DualSense, DualShock 4 or Switch Pro): none is connected.";
    return nullptr;
}

int setting_fix(const SettingRow &r, int v) {
    if (std::string(r.key) == "shadows" && v == 2) return 1;   // (Both, gone: ray traced)
    if (std::string(r.key) == "battle_song" && v >= (int)r.values.size()) return 0;   // (the pack's theme, with a pack that has none: the medley)
    return v;
}

int setting_usable(const SettingRow &r, int v) {
    bool blocked = false;
    while (v > 0 && (setting_note(r, v, &blocked), blocked)) --v;
    return v;
}

// Resolution and Upscaling from the rows they replaced : High-resolution 3D Off -> DS; Upscaling's
// MetalFX Quality / Performance -> 75% / 50% MetalFX, Temporal Quality / Performance -> 67% / 50% MetalFX Temporal
void resolution_from_old(int hires, int upscale) {
    static const int kRes[] = {5, 3, 1, 2, 1};
    g_set.resolution = !hires ? 0 : kRes[std::clamp(upscale, 0, 4)];
    g_set.upscaler = upscale >= 3 ? 2 : 1;
}

void settings_load() {
    if (int r; g_settings_live && !plat::pref_int("SM64DS.resolution", r)) {
        int h = 1, u = 0;
        const bool had_h = plat::pref_int("SM64DS.hires", h), had_u = plat::pref_int("SM64DS.upscale", u);
        if (had_h || had_u) {
            resolution_from_old(h, u);
            plat::set_pref_int("SM64DS.resolution", g_set.resolution);
            plat::set_pref_int("SM64DS.upscaler", g_set.upscaler);
        }
    }
    for (SettingTab &t : settings_tabs())
        for (SettingRow &r : t.rows) {
            if (std::string(r.key) == "go_level" || std::string(r.key) == "minigames" || std::string(r.key) == "fx2d" || std::string(r.key) == "preset" || std::string(r.key) == "pick_preset" || std::string(r.key) == "ds_original" ||
                std::string(r.key) == "raytrace") continue;   // one-offs, never restored (Preset, Ray tracing: from their rows)
            if (std::string(r.key) == "pack" || std::string(r.key) == "voice_pack" || std::string(r.key).rfind("addon_", 0) == 0) continue;   // (Add-ons: kept by addons.cpp)
            plat::pref_int(std::string("SM64DS.") + r.key, *r.value);
            *r.value = setting_usable(r, setting_fix(r, *r.value));   // (what this Mac cannot do: the nearest it can, the saved choice kept)
        }
    settings_preset_sync();
    // the first start (none of the presets' rows saved, none picked): measure this computer and pick one
    bool saved = plat::pref_int("SM64DS.preset_auto", g_preset_auto);
    for (const PresetRow &e : kPreset) if (int v; plat::pref_int(std::string("SM64DS.") + e.key, v)) saved = true;
    if (!saved && g_settings_live && !std::getenv("SM64DS_NO_AUTO_PRESET")) preset_probe_start();
}

void settings_save(const char *key) {
    if (!g_settings_live) return;   // (a test run: never the saved ones)
    if (std::string(key) == "preset" || std::string(key) == "raytrace" || std::string(key) == "ds_original") return;   // (from their rows)
    if (std::string(key) == "pack" || std::string(key) == "voice_pack" || std::string(key).rfind("addon_", 0) == 0) return;   // (Add-ons: kept by addons.cpp; their own SM64DS.pack / .voice_pack)
    for (SettingTab &t : settings_tabs())
        for (SettingRow &r : t.rows)
            if (std::string(r.key) == key) plat::set_pref_int(std::string("SM64DS.") + r.key, *r.value);
}

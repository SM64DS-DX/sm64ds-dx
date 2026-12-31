// The app's options: one table the in-game menu (core/ui/menu.cpp) shows and edits,
// the renderer and audio read, and the platform's preferences keep between runs (core/settings/settings.cpp).
// Command-line flags override them for a run (batch runs never read or write
// the saved ones, so screenshots stay reproducible).
#pragma once

#include <functional>
#include <string>
#include <vector>

struct Settings {
    // Display
    int ds_original = 0;       // Play as on the DS: 1 while the Preset is DS original and kDsRows (settings.cpp) at the DS's
                               // values -- worked out from them, never saved (settings_ds_apply sets them)
    int layout = 1;            // 1 focus, 2 stacked, 3 side, 4 single
    int touchless = 1;         // 0 auto (with a controller), 1 on, 2 off: one screen, no touch-only controls. On for everyone: with Auto,
                               // a new player on the keyboard started on a black screen, the game in the small inset
    int swap = 0;              // the other screen is main
    int counters = 0;          // lives and stars: 0 auto (main screen in Single + map), 1 touch screen, 2 main screen
    int map_opacity = 2;       // the corner map (layout 5): 25 / 50 / 75 / 100%
    int mg_gap = 1;            // the minigames played over both screens: 1 the DS's space between them, what is in it shown
    int map_still = 0;         // the map: 0 turns with the camera (the DS), 1 stays still, north up
    int map_size = 1;          // the corner map: small / medium / large
    int widescreen = 2;        // the 3D screen 16:9 (the game's view widened); 2 Fill: wider than 16:9 where the picture is (ultra-wide)
    int hud_wide = 1;          // widescreen: the side HUD counters at the wide screen's edges
    int draw_distance = 2;     // enemies and items drawn 1x, 2x, 4x or 8x as far as the DS draws them (no pop-in)
    int framerate = 1;         // 0 the game's 30 fps, 1 60 fps (interpolated), 2/3 native 60/120 (sub-steps), 4/5 DS-exact 60/120
    int resolution = 5;        // the 3D's resolution: 0 the DS's 256x192, 1-4 50/67/75/85% of the window, 5 the window's
    int upscaler = 1;          // up to the window's size, below 100%: 0 simple (filtered), 1 MetalFX, 2 MetalFX temporal
                               // (from "upscale" 0 native, 1/2 MetalFX 75/50%, 3/4 temporal 67/50%, and "hires"
                               //  -- settings_load carries saved ones over)
    int dyn_res = 1;           // Dynamic resolution: the 3D's resolution lowered (to 50% at the least) when the frame rate needs it
    int render_thread = 1;     // the picture's hand-off to the GPU on a thread of its own, beside the game's next step
    int sharp_text = 1;        // running text drawn glyph by glyph from the hi-res font atlas (ui_font_4x)
    int hud_shadow = 0;        // Display -> HUD shadows: sprites (in the minigames their HUD) cast a soft drop shadow (core/scene/fx2d)
    int hud_fx = 0;            // Display -> HUD highlights: the star counter's glow on a new star, the POWER meter's low-health pulse
    int smooth_wipe = 1;       // Display -> Smooth wipes: the minigames' star and circle wipes drawn round at full size (quad_fs)
    int pause_blur = 0;        // Display -> Pause blur: the 3D behind the pause screen softened (core/scene/fx2d's world_* look)
    int hit_flash = 0;         // Display -> Hit flash: the 3D picture's edges flash red a moment when its player is hurt (fx2d world_edge)
    int menu_halo = 0;         // Display -> Menu halo glow: the minigames' selection halo glows brighter a moment when the pick moves (ui.mm)
    int menu_star = 0;         // Display -> Menu star glow: the file select's and star select's gold stars a faint warm haze (after_kernel)
    int art_glow = 0;          // Display -> Glowing art: the 2D art's own lit parts glow (ui_scoped.json "emit"; fx2d ArtEmitTable)
    int mg_fx = 0;             // Display -> Minigame effects: per-minigame light and looks (fx2d kMinigameFx; Pinball first)
    int frost_corners = 0;     // Display -> Frost corners: a faint frost in the 3D picture's corners on the snow courses (fx2d world_frost)
    int got_glow = 0;          // Display -> Star glow: a warm glow from the world's bright parts when you collect a star or key
    int count_flash = 0;       // Display -> Coin and 1-up flashes: the coin counter's pop per coin (brighter each hundred), the lives' flash
    int power_tint = 0;        // Display -> Power-up tint: the 3D picture's edges tinted the power-up's colour while it lasts (fx2d world_edge)
    int text_box = 0;          // Display -> Text box shadow: the message box's picture behind it frosted, a soft shadow round it (fx2d box_*)
    int mg_models = 1;         // minigame characters drawn live from the game's 3D models (core/scene/mg_figures)
    int filter2d = 3;          // the 2D screens: 0 sharp, 1 LCD grid, 2 CRT, 3 smooth (Scale4x)
    int integer2d = 0;         // the 2D screens in whole-pixel multiples
    int hdr = 1;               // extended dynamic range output where the display has it
    int hints = 1;             // button hints along the foot of the menus (one screen / touchless, and VS)
    int split_quality = 0;     // split screen when this Mac cannot draw every picture 60 times a second at full size:
                               // 0 smoother (60, the pictures drawn smaller), 1 sharper (full size, 30)
    int vs_stars = 1;          // VS: 0 the DS's five spots, 1 more spots, stars until TIME UP, the Super Star
    int battle_lives = 0;      // VS Battle: each player's lives -- 0 three, 1 five (a menu item, not on the mode page)
    int battle_time = 0;       // VS Battle: the time limit -- 0 by course, 1 two minutes, 2 three, 3 five, 4 none (last one standing)
    int battle_song = 0;       // VS Battle, on every course: 0 the Mario medley, 1 each course's own music, 2 the pack's Battle theme (offered only if the pack has one)
    int coop_screen = 1;       // co-op: 0 one picture while the players are close together (split when apart), 1 always split (the
                               // default: joining and splitting in play was disorienting)
    int coop_split2 = 0;       // co-op, two parts: 0 side by side (the default), 1 above and below (each part the window's
                               // width, half its height: more round you, less up and down)
    int vs_split2 = 0;         // VS, two players: the same two, side by side the default too
    int fullscreen = 1;        // the window full screen -- from the start too (kept in step with the green button / Ctrl-Cmd-F)
    int language = 0;          // the game's language: 0 auto (the system's, when it is one of the five, else English), 1 English,
                               // 2 French, 3 German, 4 Italian, 5 Spanish -- read by the game once, at start
    // Graphics
    int preset = 4;            // Preset: 1 DS original, 2 low, 3 medium, 4 high, 5 ultra set the rows together (settings.cpp
                               // kPreset); 0 custom -- the rows match none of them (settings_preset_sync keeps it current, never saved)
    int raytrace = 0;          // Ray tracing: 0 off, 2 on -- Shadows, Ambient occlusion and Reflections ray traced where on, else
                               // their quick kinds; 1 mixed (some ray traced, some not). From those rows, never saved
    int texfilter = 1;         // filtered, mipmapped textures
    int texpack = 1;           // the upscaled texture packs
    int materials = 1;         // material effects (coins, stars, metal, water...)
    int lighting = 1;          // 0 the DS's per-vertex, 1 per-pixel
    int go_level = 0;          // Debug -> Go to level: a row of go_level_sublevel (0: stay), applied as the menu closes
    int minigames = 0;         // Debug -> Minigames: 1 opens the minigame select (every game on it) as the menu closes
    int coop_line_level = 0;   // Debug -> Co-op line above and below: 0 it tilts toward player 2, 1 level
    int fx2d = 0;              // Debug -> 2D effects (core/scene/fx2d.h): 0 off, 1-3 the demos (local, scene, both: Bob-omb
                               // sorting's), 4 the effect list file (SM64DS_FX2D, else the pack's fx2d.json). Not saved
    int pick_preset = 0;       // Debug -> Pick preset: 1 measures this computer (core/app/pacing.h) as the menu closes
    int sun_rays = 1;
    int sun_glare = 1;         // looking into the sun: a warm veil and faint lens ghosts          // light shafts from the sky's sun
    int curved = 1;            // characters and enemies drawn on curved surfaces (their outline rounded)
    int smooth_joints = 1;     // a model's vertices near a joint follow both bones (game/skin.cpp): no triangle folding inside out
    int fog = 1;               // the DS's distance fog
    int shadows = 3;           // 0 the DS's blobs, 1 ray traced, 3 shadow mapped (2 was "both": now ray traced, setting_fix)
    int ao = 2;                // ambient occlusion: 0 off, 1 ray traced, 2 screen space
    int reflections = 2;       // reflections on water, ice and glossy surfaces: 0 off, 1 ray traced, 2 screen space
    int bloom = 1;             // 0 off, 1 subtle, 2 strong
    int outlines = 0;          // 0 off, 1 cel-shaded outlines and banded light
    int ambience = 1;          // weather and ambience: snow, sand, dust, pollen, sparkles, lava embers, heat haze
    int grass = 1;             // 3D grass blades and meadow flowers on grassy ground
    int footprints = 1;
    int silhouette = 1;
    int rim_light = 1;
    int grading = 1;
    int cannon_fx = 0;         // Graphics -> Cannon flight: a cannon shot's blast, speed lines + radial blur, wind, trail, wider view, wind rush, landing (flight_kernel)
    int match_2d = 0;          // Graphics -> 2D matches the 3D: the 2D on the 3D's screen in its level grade and bloom (quad_fs, m2d_bright_kernel)
    int pound_wave = 0;        // Graphics -> Ground-pound shockwave: a ripple across the ground from a ground pound's landing (wave_kernel)
    int motion_blur = 0;       // Graphics -> Motion blur: fast moments (a slide, a long fall, a cannon's flight) blurred by the camera's motion (mblur_kernel)
    int light_shafts = 0;      // Graphics -> Light shafts: daylight beams from the castle's stained glass, a glow in the air round lamps (shafts_kernel)
    int eye_adapt = 0;         // Graphics -> Eye adaptation: from light into dark (or back) the 3D picture's exposure catches up a moment (adapt_kernel)
    int dof = 1;               // depth of field: 0 off, 1 subtle, 2 strong           // colour grading by level: 0 off, 1 subtle, 2 full         // a soft light round the edges of characters, enemies and items        // a player hidden by the scenery shown as a silhouette through it
    int impact_fx = 1;         // sparkles from coins and stars, dust rings on ground pounds and long falls        // footprints in sand and snow
    // Audio
    int sound_mode = 0;        // the game's Sound option (the title's wrench page on the DS): 0 Stereo, 1 Surround, 2 Headphones
    int spatial = 0;           // 0 follow the game's Sound option, 1 always, 2 never
    int reverb = 1;            // reverb by stage
    int native_effects = 1;    // the Mac renders the game's Sound option
    int audio_quality = 1;     // 0 Original (the DS's own playback), 1 Enhanced, 2 Cinematic
    int ambient_sound = 2;     // the ambient bed (Enhanced / Cinematic): 0 off, 1 subtle, 2 full
    int volume = 10;           // 0..10
    // Controls
    int gyro = 1;              // the controller's gyro moves the pointer
    int pointer_speed = 1;     // 0 slow, 1 normal, 2 fast
    int movement = 0;          // how the stick moves the player: 0 the DS's rules, 1 the N64's, 2 a modern 3D Mario's (game_rt.cpp sm64ds_move_*)
    int cam_style = 1;         // 0 the DS's camera as it is, 1 modern: kept off walls, thin things faded
    int mouse_speed = 2;       // a mouse drag's camera turn: 0 very slow .. 2 normal .. 4 very fast (kMouseTurn, core/session/input.cpp)
    int cam_speed = 1;         // the right stick's camera turn: 0 slow, 1 normal, 2 fast
    int cam_invert = 0;        // 1: the camera turns the other way
    int swim_invert = 1;       // 1: the stick's up and down swapped while swimming (up swims upward; the DS dives)
    int cannon_invert = 1;     // 1: the stick's up and down swapped while aiming a cannon
    int rumble = 2;            // controller rumble: 0 off, 1 light, 2 normal, 3 strong
    int cam_arrows = 0;        // the game's camera arrows (touch buttons, turn indicator): 0 auto (hidden with a controller), 1 hidden, 2 shown
    // Add-ons (not saved here: the packs chosen are SM64DS.pack / SM64DS.voice_pack, core/pack/addons.cpp; the rest are actions)
    int pack = 0;              // a row of settings_pack_ids(): the texture pack (from the next start)
    int voice_pack = 0;        // a row of settings_voice_pack_ids(): the voice pack (at once)
    int ctl_buttons = 0, ctl_sticks = 0;   // Controls' two pages (the menu opens them; never changed)
    int addon_get = 0, addon_install = 0, addon_remove = 0, addon_remove_voices = 0, addon_folder = 0;   // actions: any change runs them
};

extern Settings g_set;

extern const int go_level_sublevel[];   // Go to level: each row's sublevel (settings.cpp)
struct SettingRow {
    const char *key;                       // the saved name (SM64DS.<key>), and the CLI-facing name
    const char *label;
    std::vector<const char *> values;      // shown for 0, 1, 2... (or a range for numeric rows)
    int *value;
    const char *help;
    int lo = 0, hi = -1;                   // numeric rows: lo..hi shown as numbers
    std::vector<int> order;                // the menu's order of the values, when not 0, 1, 2... (the saved numbers kept)
};
struct SettingTab {
    const char *name;
    std::vector<SettingRow> rows;
};

std::vector<SettingTab> &settings_tabs();
// The Add-ons tab's packs: their ids by row of the Texture pack setting ("none" last), refreshed
// from what is installed (after an install or removal), g_set.pack set to the active one
const std::vector<std::string> &settings_pack_ids();
const std::vector<std::string> &settings_voice_pack_ids();   // (the Voice pack row's, likewise)
void settings_refresh_packs();

// What this Mac can do, found once at start (device_caps_detect, before settings_load). The
// menu greys out what it cannot (setting_note): a value that needs it is stepped past, and a
// saved one falls back to what works here (not saved over -- on another Mac it still applies).
// The rest only carry a note: they work, slower or once a display or controller is there.
struct DeviceCaps {
    int rt = 2;            // ray tracing: 0 none (most Intel Macs), 1 on the GPU's general cores (M1, M2), 2 in hardware (M3 on)
    bool metalfx = true;   // Apple's MetalFX upscaler
    bool edr = true;       // a display with extended dynamic range (HDR) -- as at start; displays come and go
    bool gyro = false;     // a controller with a gyro connected (the app keeps it current)
};
extern DeviceCaps g_caps;
void device_caps_detect();
// Why a row's value is not (or not fully) available here, else null; *blocked: it cannot be chosen at all
const char *setting_note(const SettingRow &r, int v, bool *blocked = nullptr);
// v, or the nearest value below it this Mac can use
// a value the menu no longer offers: the one that took its place (Shadows' Both: Ray traced)
int setting_fix(const SettingRow &r, int v);
int setting_usable(const SettingRow &r, int v);

// The game's language (the EUR cartridge's five), as the code SM64DS_LANG carries to the game
// (port/game/arm7.cpp writes it into the firmware settings the game reads at boot): "en" "fr" "de" "it" "es".
// row: a Language row (0 auto: the system's language when it is one of the five, else -- or when !follow_system -- English)
const char *language_code(int row, bool follow_system = true);
int language_row(const char *code);           // "fr" (or "fr-FR", "French"...) -> its row; -1 if none
extern std::string g_language_running;        // the language the game started in (the menu notes a change needs a restart)
// Before the game starts (every platform's start-up, after the settings and the command line): the language to the
// game, as SM64DS_LANG -- SM64DS_LANG if set (a test run's), else the setting; --set language wins over both. A test
// run's Auto is English (runs repeat on any machine), unless asked for (SM64DS_LANG=auto, --set language=auto).
void language_start(bool test_run);

// Graphics -> Preset: the preset's values (each the nearest this computer can use) into its rows; save: kept (live
// changes), else for this run only (--set). Ray tracing likewise into Shadows, Ambient occlusion and Reflections.
// settings_preset_sync: g_set.preset and g_set.raytrace from the rows as they are.
void settings_preset_apply(int q, bool save);
void settings_raytrace_apply(int v, bool save);
void settings_ds_apply(int on, bool save);     // Display -> Play as on the DS: on, or what was there before back
void settings_preset_sync();
// The 3D's share of the window by the Resolution row (1 at the window's; the DS's own size: 1 too, drawn small)
float resolution_scale();
// Resolution and Upscaling from the old High-resolution 3D and Upscaling numbers (saved ones, --set hires= / upscale=)
void resolution_from_old(int hires, int upscale);
// After a row changes (the menu, a shortcut key): saved, a Preset or Ray tracing choice carried into its rows (and a
// row of theirs changed by hand turns them to Custom / Mixed), then g_settings_changed for each row that changed
void settings_changed(const char *key);
void settings_load();                          // the saved values (live runs only); the first start: a preset picked
extern int g_preset_auto;                      // the preset picked by this computer's speed (0: none yet; pacing.h)
void settings_save(const char *key);
// called after any change, with the row's key
extern std::function<void(const char *key)> g_settings_changed;

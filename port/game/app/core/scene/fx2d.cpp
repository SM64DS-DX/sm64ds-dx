// The 2D effects (fx2d.h): the effect list read, and each frame a screen's groups and local mask.
#include "core/scene/fx2d.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include "core/scene/mg_figures.h"
#include "core/pack/pack.h"
#include "core/scene/tiles2d.h"
#include "core/util/json.h"

namespace scene {

namespace {

// SM64DS_FX2D_TRACE=<frame> or <first>-<last>: is this frame traced
bool trace_frame(uint32_t frame) {
    static long a = -1, b = -1;
    static const bool read = [] {
        if (const char *e = std::getenv("SM64DS_FX2D_TRACE")) {
            char *end = nullptr;
            a = b = std::strtol(e, &end, 10);
            if (end && *end == '-') b = std::strtol(end + 1, nullptr, 10);
        }
        return true;
    }();
    (void)read;
    return a >= 0 && (long)frame >= a && (long)frame <= b;
}

// a JSON number or a "0x.." string
bool num(const json::Value &v, double &out) {
    if (v.type == json::Value::number) { out = v.num; return true; }
    if (v.is_string() && !v.str.empty()) { out = (double)std::strtoll(v.str.c_str(), nullptr, 0); return true; }
    return false;
}
bool range(const json::Value &v, int &lo, int &hi) {   // n, or [first, last]
    double a, b;
    if (v.is_array() && v.size() == 2 && num(v[(size_t)0], a) && num(v[(size_t)1], b)) { lo = (int)a; hi = (int)b; return true; }
    if (num(v, a)) { lo = hi = (int)a; return true; }
    return false;
}
bool rgb(const json::Value &v, float out[3]) {
    if (!v.is_array() || v.size() != 3) return false;
    for (size_t i = 0; i < 3; ++i) out[i] = v[i].as_float();
    return true;
}

}  // namespace

bool fx2d_parse(const json::Value &root, Fx2DSet &out) {
    out.list.clear();
    const json::Value &arr = root.is_array() ? root : root["effects"];
    if (!arr.is_array()) { std::fprintf(stderr, "fx2d: no \"effects\" list\n"); return false; }
    for (size_t i = 0; i < arr.size(); ++i) {
        const json::Value &e = arr[i];
        if (!e.is_object()) continue;
        Fx2DEffect f;
        f.name = e["name"].is_string() ? e["name"].str : "effect " + std::to_string(i);
        double d;
        if (e["screen"].is_string()) f.t.screen = e["screen"].str == "top" ? 0 : e["screen"].str == "bottom" ? 1 : -1;
        if (e["scene"].is_string() && e["scene"].str == "game") f.t.scene = kFxGame;
        else if (e["scene"].is_string() && e["scene"].str == "minigame") f.t.scene = kFxMinigame;
        else if (num(e["scene"], d)) f.t.scene = (uint32_t)d;
        if (e["layers"].is_array())
            for (size_t k = 0; k < e["layers"].size(); ++k) {
                const std::string &l = e["layers"][k].str;
                if (l.size() == 3 && l.compare(0, 2, "bg") == 0 && l[2] >= '0' && l[2] <= '3') f.t.layers |= 1u << (l[2] - '0');
                else if (l == "obj") f.t.layers |= 16;
                else if (l == "ds") f.t.layers |= 32;
                else std::fprintf(stderr, "fx2d: %s: no layer \"%s\" (bg0-bg3, obj, ds)\n", f.name.c_str(), l.c_str());
            }
        if (e["rect"].is_array() && e["rect"].size() == 4) {
            f.t.rect = true;
            f.t.x = e["rect"][(size_t)0].as_int(); f.t.y = e["rect"][(size_t)1].as_int();
            f.t.w = e["rect"][(size_t)2].as_int(); f.t.h = e["rect"][(size_t)3].as_int();
        }
        range(e["oam"], f.t.oam_lo, f.t.oam_hi);
        range(e["tiles"], f.t.tile_lo, f.t.tile_hi);
        if (num(e["pal"], d)) f.t.pal = (int)d;
        if (e["affine"].type == json::Value::boolean) f.t.affine = e["affine"].b ? 1 : 0;
        if (num(e["chroma"], d)) f.t.chroma = std::clamp((float)d, 0.0f, 1.0f);
        if (num(e["sublevel"], d) && d >= 0 && d < 64) f.t.sublevels |= 1ull << (int)d;
        else if (e["sublevel"].is_array())
            for (size_t k = 0; k < e["sublevel"].size(); ++k) {
                const int n = e["sublevel"][k].as_int();
                if (n >= 0 && n < 64) f.t.sublevels |= 1ull << n;
            }
        if (e["hud"].is_string()) {
            if (e["hud"].str == "stars") f.t.hud = 1;
            else if (e["hud"].str == "power") f.t.hud = 2;
            else if (e["hud"].str == "coins") f.t.hud = 3;
            else if (e["hud"].str == "lives") f.t.hud = 4;
            else std::fprintf(stderr, "fx2d: %s: no HUD group \"%s\" (stars, power, coins, lives)\n", f.name.c_str(), e["hud"].str.c_str());
        }
        if (e["drive"].is_string()) {
            if (e["drive"].str == "star_get") f.drive = Fx2DEffect::star_get;
            else if (e["drive"].str == "low_health") f.drive = Fx2DEffect::low_health;
            else if (e["drive"].str == "paused") f.drive = Fx2DEffect::paused;
            else if (e["drive"].str == "hit") f.drive = Fx2DEffect::hit;
            else if (e["drive"].str == "text_box") f.drive = Fx2DEffect::text_box;
            else if (e["drive"].str == "power_up") f.drive = Fx2DEffect::power_up;
            else if (e["drive"].str == "count_up") f.drive = Fx2DEffect::count_up;
            else if (e["drive"].str == "got") f.drive = Fx2DEffect::got;
            else std::fprintf(stderr, "fx2d: %s: no drive \"%s\" (star_get, low_health, paused, hit, text_box, power_up, count_up, got)\n", f.name.c_str(), e["drive"].str.c_str());
        }
        if (e["count"].is_string()) {
            if (e["count"].str == "stars") f.count = 1;
            else if (e["count"].str == "coins") f.count = 3;
            else if (e["count"].str == "lives") f.count = 4;
            else std::fprintf(stderr, "fx2d: %s: no count \"%s\" (stars, coins, lives)\n", f.name.c_str(), e["count"].str.c_str());
        }
        if (num(e["every"], d)) f.every = std::clamp((int)d, 1, 1000);
        if (num(e["small"], d)) f.small = std::clamp((float)d, 0.0f, 1.0f);
        if (e["power"].is_string()) {
            static const char *const names[] = {"fire", "metal", "vanish", "balloon", "wings", "mega"};
            for (int b = 0; b < 6; ++b)
                if (e["power"].str == names[b]) f.power = 1u << b;
            if (!f.power) std::fprintf(stderr, "fx2d: %s: no power-up \"%s\" (fire, metal, vanish, balloon, wings, mega)\n", f.name.c_str(), e["power"].str.c_str());
        }
        if (num(e["rise"], d)) f.rise = std::clamp((float)d, 0.0f, 10.0f);
        if (num(e["fall"], d)) f.fall = std::clamp((float)d, 0.01f, 30.0f);
        if (num(e["period"], d)) f.period = std::clamp((float)d, 0.1f, 30.0f);
        if (num(e["low"], d)) f.low = std::clamp((int)d, 1, 8);
        if (rgb(e["tint"], f.tint)) f.grade = true;
        if (num(e["exposure"], d)) { f.exposure = (float)d; f.grade = true; }
        if (num(e["saturation"], d)) { f.saturation = (float)d; f.grade = true; }
        if (num(e["bloom"], d)) f.bloom = (float)d;
        rgb(e["bloom_tint"], f.bloom_tint);
        if (num(e["radius"], d)) f.radius = std::clamp((float)d, 0.5f, 64.0f);
        if (num(e["shadow"], d)) f.shadow = std::clamp((float)d, 0.0f, 1.0f);
        if (e["shadow_offset"].is_array() && e["shadow_offset"].size() == 2) {
            f.shadow_offset[0] = std::clamp(e["shadow_offset"][(size_t)0].as_float(), -16.0f, 16.0f);
            f.shadow_offset[1] = std::clamp(e["shadow_offset"][(size_t)1].as_float(), -16.0f, 16.0f);
        }
        if (num(e["shadow_radius"], d)) f.shadow_radius = std::clamp((float)d, 0.25f, 16.0f);
        if (num(e["world_blur"], d)) { f.world_blur = std::clamp((float)d, 0.0f, 32.0f); f.world = true; }
        if (num(e["world_saturation"], d)) { f.world_saturation = std::clamp((float)d, 0.0f, 4.0f); f.world = true; }
        if (num(e["world_exposure"], d)) { f.world_exposure = std::clamp((float)d, -8.0f, 8.0f); f.world = true; }
        if (rgb(e["world_edge"], f.world_edge)) f.world = true;
        if (num(e["world_edge_amount"], d)) { f.world_edge_amount = std::clamp((float)d, 0.0f, 1.0f); f.world = true; }
        if (num(e["world_glow"], d)) { f.world_glow = std::clamp((float)d, 0.0f, 8.0f); f.world = true; }
        rgb(e["world_glow_tint"], f.world_glow_tint);
        if (num(e["world_glow_from"], d)) f.world_glow_from = std::clamp((float)d, 0.0f, 0.99f);
        if (num(e["world_glow_radius"], d)) f.world_glow_radius = std::clamp((float)d, 0.5f, 32.0f);
        if (num(e["world_frost"], d)) { f.world_frost = std::clamp((float)d, 0.0f, 1.0f); f.world = true; }
        rgb(e["world_frost_tint"], f.world_frost_tint);
        if (num(e["world_frost_radius"], d)) f.world_frost_radius = std::clamp((float)d, 0.5f, 32.0f);
        if (num(e["box_frost"], d)) { f.box_frost = std::clamp((float)d, 0.0f, 32.0f); f.box = true; }
        if (num(e["box_shadow"], d)) { f.box_shadow = std::clamp((float)d, 0.0f, 1.0f); f.box = true; }
        if (num(e["box_shadow_radius"], d)) f.box_shadow_radius = std::clamp((float)d, 0.5f, 32.0f);
        if (e["box_shadow_offset"].is_array() && e["box_shadow_offset"].size() == 2) {
            f.box_shadow_offset[0] = std::clamp(e["box_shadow_offset"][(size_t)0].as_float(), -16.0f, 16.0f);
            f.box_shadow_offset[1] = std::clamp(e["box_shadow_offset"][(size_t)1].as_float(), -16.0f, 16.0f);
        }
        f.keep = e["keep"].b;
        f.override_ = e["override"].b;
        out.list.push_back(f);
    }
    return true;
}

bool fx2d_parse_text(const char *text, Fx2DSet &out) {
    json::Value v;
    if (!json::parse(text, std::strlen(text), v)) { std::fprintf(stderr, "fx2d: not JSON\n"); return false; }
    return fx2d_parse(v, out);
}

// The demos (Debug -> 2D effects), on Bob-omb sorting (scene 0x172; DS pixels; SM64DS_FX2D_TRACE found the sprites).
// Local -- micro, the touch screen: the green wall lights and the foot light glow (a sprite group: OBJ palette 1,
// the lit pieces' tiles, 26 and 28 -- the dim ones, 90 and 27, do not; kept out of any broader look: override), the
// control panel's coloured lamps glow (a region, masked to its saturated pixels: the grey housing does not), the two
// green Bowser panels turned alarm red (a sprite group: their eight OAM entries by tile number), the right bin's floor tinted blue (a region of the BG layers only: Bob-ombs over it
// as they are).
// Scene -- macro: both screens graded to a cool, dim night; the touch screen's sprites lifted a little over it (a
// layer); the top screen's SCORE kept as it is (its two sprite palettes: keep).
// Both: the two together -- the lights glow, vivid, inside the night; the red panels graded on top of it.
static const char *const kDemoLocal = R"J({"effects": [
  {"name": "wall lights glow", "scene": "0x172", "screen": "bottom", "layers": ["obj"], "pal": 1, "tiles": 26,
   "bloom": 6, "radius": 10, "bloom_tint": [0.7, 1.0, 0.7], "override": true},
  {"name": "foot light glow", "scene": "0x172", "screen": "bottom", "layers": ["obj"], "pal": 1, "tiles": 28,
   "bloom": 6, "radius": 10, "bloom_tint": [0.7, 1.0, 0.7], "override": true},
  {"name": "panel lamps glow", "scene": "0x172", "screen": "bottom", "rect": [10, 5, 21, 13], "chroma": 0.45,
   "bloom": 1.6, "radius": 6, "override": true},
  {"name": "Bowser panels alarm red", "scene": "0x172", "screen": "bottom", "layers": ["obj"], "pal": 1, "tiles": [20, 22],
   "tint": [1.8, 0.14, 0.12], "exposure": 0.35, "saturation": 0},
  {"name": "Bowser panels alarm red (lower)", "scene": "0x172", "screen": "bottom", "layers": ["obj"], "pal": 1, "tiles": [84, 86],
   "tint": [1.8, 0.14, 0.12], "exposure": 0.35, "saturation": 0},
  {"name": "right bin blue", "scene": "0x172", "screen": "bottom", "rect": [192, 65, 57, 64], "layers": ["bg0", "bg1", "bg2", "bg3", "ds"],
   "tint": [0.6, 0.85, 1.6], "exposure": 0.8}
]})J";
static const char *const kDemoScene = R"J({"effects": [
  {"name": "night", "scene": "0x172", "tint": [0.75, 0.85, 1.2], "exposure": -0.9, "saturation": 0.5},
  {"name": "sprites lifted", "scene": "0x172", "screen": "bottom", "layers": ["obj"], "exposure": 0.45},
  {"name": "SCORE kept", "scene": "0x172", "screen": "top", "layers": ["obj"], "pal": 14, "keep": true},
  {"name": "score digits kept", "scene": "0x172", "screen": "top", "layers": ["obj"], "pal": 13, "keep": true}
]})J";

// Display -> HUD shadows: every sprite outside the minigames (play's HUD and the bottom screen's icons, VS's boards,
// the menus') casts a soft drop shadow down and right, one look everywhere; the art itself stays sharp. In the
// minigames, their HUD alone: the shared minigame HUD sheet's sprites (d_2d_mg_common_ncg -- the score, time and coin
// digits, SCORE / HIGH SCORE / TIME, the coin and hearts, the Start RULES button), which every minigame loads at OBJ
// tile 512 (its 256 tiles, palettes 8-15; each minigame's own sprites lie below 512 or past 767 -- traced in all 36
// rows); the play sprites stay as they are. First in the list: an effect list's own entries for the sprites come
// after it and win
static const char *const kHudShadow = R"J({"effects": [
  {"name": "HUD shadow", "scene": "game", "layers": ["obj"], "shadow": 0.45, "shadow_offset": [0.75, 0.75], "shadow_radius": 1.0},
  {"name": "minigame HUD shadow", "scene": "minigame", "layers": ["obj"], "tiles": [512, 767],
   "shadow": 0.45, "shadow_offset": [0.75, 0.75], "shadow_radius": 1.0}
]})J";

// Display -> HUD highlights: the star counter glows a moment when it shows a new star (up fast, out over half a second);
// the POWER meter pulses gently, once a second, while it shows two wedges or fewer. Driven by the game's state
// (HiresPresent::hud_state, its clock): with nothing to show, not there
static const char *const kHudHighlights = R"J({"effects": [
  {"name": "star glow", "scene": "game", "layers": ["obj"], "hud": "stars", "drive": "star_get", "rise": 0.08, "fall": 0.5,
   "bloom": 0.9, "radius": 6, "bloom_tint": [1.0, 0.85, 0.45]},
  {"name": "low-health pulse", "scene": "game", "layers": ["obj"], "hud": "power", "drive": "low_health", "low": 2, "period": 1.0,
   "bloom": 0.9, "radius": 6, "bloom_tint": [1.0, 0.35, 0.3], "exposure": 0.2}
]})J";

// Display -> Pause blur: while the game is paused the world behind the pause screen is softened -- the 3D blurred a
// little, less colourful and a touch darker -- easing in over a quarter second from the frame the game pauses and out
// as fast when it carries on; the pause screen's own 2D stays sharp
static const char *const kPauseBlur = R"J({"effects": [
  {"name": "pause blur", "scene": "game", "drive": "paused", "rise": 0.25, "fall": 0.15,
   "world_blur": 3.0, "world_saturation": 0.65, "world_exposure": -0.25}
]})J";

// Display -> Hit flash: when the picture's player is hurt (hit, burnt, shocked, squashed) its 3D picture's edges flash a
// soft red for a moment -- up at once on the step it happens, gone in about a third of a second
static const char *const kHitFlash = R"J({"effects": [
  {"name": "hit flash", "scene": "game", "drive": "hit", "rise": 0.03, "fall": 0.35,
   "world_edge": [1.0, 0.15, 0.1], "world_edge_amount": 0.7}
]})J";

// Display -> Text box shadow: while a dialogue or sign box shows, the world seen through it is frosted (the 3D under
// its window blurred) and the box casts a soft shadow down and to the right -- following its window as it opens and
// closes, on the screen it is on
static const char *const kTextBox = R"J({"effects": [
  {"name": "text box shadow", "drive": "text_box",
   "box_frost": 6.0, "box_shadow": 0.5, "box_shadow_radius": 10, "box_shadow_offset": [2.0, 3.0]}
]})J";

// Display -> Power-up tint: while the picture's player has a power-up its 3D picture's edges take on the power-up's
// colour -- faint, easing in when it starts and out when it ends, pulsing in its last two seconds (as the DS blinks the
// power-up): wings sky gold, metal steel blue, vanish violet, balloon pink, mega warm, Fire Yoshi orange. A hit's red
// flash (stronger) shows over it
static const char *const kPowerTint = R"J({"effects": [
  {"name": "wings tint", "drive": "power_up", "power": "wings", "rise": 0.5, "fall": 0.6, "world_edge": [1.0, 0.78, 0.35], "world_edge_amount": 0.55},
  {"name": "metal tint", "drive": "power_up", "power": "metal", "rise": 0.5, "fall": 0.6, "world_edge": [0.55, 0.68, 0.95], "world_edge_amount": 0.55},
  {"name": "vanish tint", "drive": "power_up", "power": "vanish", "rise": 0.5, "fall": 0.6, "world_edge": [0.7, 0.5, 1.0], "world_edge_amount": 0.55},
  {"name": "balloon tint", "drive": "power_up", "power": "balloon", "rise": 0.5, "fall": 0.6, "world_edge": [1.0, 0.55, 0.8], "world_edge_amount": 0.5},
  {"name": "mega tint", "drive": "power_up", "power": "mega", "rise": 0.5, "fall": 0.6, "world_edge": [1.0, 0.62, 0.35], "world_edge_amount": 0.55},
  {"name": "fire tint", "drive": "power_up", "power": "fire", "rise": 0.3, "fall": 0.5, "world_edge": [1.0, 0.5, 0.25], "world_edge_amount": 0.5}
]})J";

// Display -> Coin and 1-up flashes: the coin counter pops a little gold light with each coin it counts and flashes
// brighter, longer, at each hundred; the lives counter flashes green when it shows a life more. Driven by the counts
// the counters show (HiresPresent::hud_counts), from the frame they change on screen
static const char *const kCountFlash = R"J({"effects": [
  {"name": "coin pop", "scene": "game", "layers": ["obj"], "hud": "coins", "drive": "count_up", "count": "coins",
   "every": 100, "small": 0.4, "rise": 0.04, "fall": 0.8, "bloom": 1.6, "radius": 8, "bloom_tint": [1.0, 0.82, 0.4],
   "exposure": 0.25},
  {"name": "1-up flash", "scene": "game", "layers": ["obj"], "hud": "lives", "drive": "count_up", "count": "lives",
   "rise": 0.05, "fall": 0.9, "bloom": 1.4, "radius": 8, "bloom_tint": [0.55, 1.0, 0.5], "exposure": 0.25}
]})J";

// Display -> Star glow: when the picture's player collects a star or a Bowser key the world's bright parts glow warm
// gold a moment -- up at once, out over about a second and a half (the fanfare's start)
static const char *const kGotGlow = R"J({"effects": [
  {"name": "star glow", "drive": "got", "rise": 0.1, "fall": 1.5,
   "world_glow": 0.9, "world_glow_tint": [1.0, 0.8, 0.45], "world_glow_from": 0.35, "world_glow_radius": 10,
   "world_exposure": 0.12}
]})J";

// Display -> Frost corners: on the snow courses (Cool, Cool Mountain, Snowman's Land) the 3D picture's corners faintly
// frosted -- a little softer and cooler there, the frost's inner edge gently uneven. Faint on purpose: no sparkle, no
// crystals drawn
static const char *const kFrostCorners = R"J({"effects": [
  {"name": "frost corners", "scene": "game", "sublevel": [10, 19],
   "world_frost": 0.5, "world_frost_tint": [0.86, 0.94, 1.0], "world_frost_radius": 4}
]})J";

// Display -> Minigame effects: light given to the minigames' own lit things, game by game -- shown only when the game
// lights them (the DS's own sprites: nothing new is drawn). Pinball (scene 0x178, both tables; SM64DS_FX2D_TRACE over
// played balls): the board's lit number (top screen, OBJ palette 7 -- a lit cell is its unlit digit's tile + 40: 1-4
// tiles 448-455, 5-8 384-391, 9 512; table 2's slot reels, also palette 7 at 406-439, left out) glows warm; the
// sparkles of a ball landing in a pocket or hitting a target (palette 7, tiles 128-255, both screens: about a second and
// a half) flash with a soft gold halo. The big side stars are the gate kickers: the DS draws them lit (palette 3, tiles
// 18 / 22 / 146 / 150 for 12 / 16 / 140 / 144) for 20 frames when the ball kicks one (dScMgSmartball_c::KickGate) and
// blinking while the round's last balls burst -- a warm halo round them then. Table 2's Piranha that catches a ball spins
// away for 97 frames drawn rotated / scaled (cMgSmartball_pakkun_c mActionTimer; idle ones are plain sprites: palette 6,
// tiles 388 / 392) -- a gold halo round it while it does. The spinner always spins (a kick only reverses it): left as
// it is. Hide and Boo Seek (0x183): the torch's round spot and beam (top screen, palette 6: nothing else there) give a
// soft warm halo on the dark wall. Super Mario Slot (0x16c, both): on a win the DS blinks the red lamp frame round the
// reels (bottom BG1: gSubScreenLayers bit 1, SlotLamp_Tick, 72 frames, 8 on / 8 off; on at no other time) -- it glows red
// as it blinks. (The paying row's lit box on the top screen is left: its halo browned the row's text, which shows through
// it.) "keep" on the newer ones: their light spreads round them, their own art stays exactly as drawn. Roulette (0x17f):
// the winning cell's highlight (bottom, pal 0, tiles 0-7 / 36: Render's blinking box on mStopTile; the racers are tile 8)
// is lit a little (+0.35 stops, softer colour, a pale halo) -- the DS draws it as a dark green box; the 3D wheel and the
// dealer get a faint warm edge (casino light), as Picture Poker's dealer does. The casino games' YOU WIN (the shared
// banner 9: OBJ tiles 896-919, palette 10 -- red; TOO BAD and GAME OVER are palette 9, and START, also red, shows at the
// top) gets a warm halo, in the lower part of the screen where the win banner sits. Loves Me (0x186): the low sun
// warms the 3D's bright parts (the stone, Yoshi's highlights); the sunset painting is 2D and left as painted.
// Not done: the flying petal (every petal, on the flower or off, is the same rotated sprite) and the hand-name banners.
static const char *const kMinigameFx = R"J({"effects": [
  {"name": "pinball lit cell 1-4", "scene": "0x178", "screen": "top", "layers": ["obj"], "pal": 7, "tiles": [448, 455],
   "bloom": 0.9, "radius": 7, "bloom_tint": [1.0, 0.8, 0.45]},
  {"name": "pinball lit cell 5-8", "scene": "0x178", "screen": "top", "layers": ["obj"], "pal": 7, "tiles": [384, 391],
   "bloom": 0.9, "radius": 7, "bloom_tint": [1.0, 0.8, 0.45]},
  {"name": "pinball lit cell 9", "scene": "0x178", "screen": "top", "layers": ["obj"], "pal": 7, "tiles": [512, 513],
   "bloom": 0.9, "radius": 7, "bloom_tint": [1.0, 0.8, 0.45]},
  {"name": "pinball sparkles", "scene": "0x178", "layers": ["obj"], "pal": 7, "tiles": [128, 255],
   "bloom": 0.9, "radius": 7, "bloom_tint": [1.0, 0.85, 0.5]},
  {"name": "pinball lit star", "scene": "0x178", "layers": ["obj"], "pal": 3, "tiles": [18, 23], "keep": true,
   "bloom": 0.8, "radius": 9, "bloom_tint": [1.0, 0.85, 0.45]},
  {"name": "pinball lit star foot", "scene": "0x178", "layers": ["obj"], "pal": 3, "tiles": [146, 151], "keep": true,
   "bloom": 0.8, "radius": 9, "bloom_tint": [1.0, 0.85, 0.45]},
  {"name": "pinball Piranha catch", "scene": "0x178", "layers": ["obj"], "pal": 6, "tiles": [388, 395], "affine": true, "keep": true,
   "bloom": 0.8, "radius": 7, "bloom_tint": [1.0, 0.8, 0.5]},
  {"name": "Hide and Boo Seek torch light", "scene": "0x183", "screen": "top", "layers": ["obj"], "pal": 6, "keep": true,
   "bloom": 1.1, "radius": 12, "bloom_tint": [1.0, 0.92, 0.6]},
  {"name": "slot payout lamp", "scene": "0x16c", "screen": "bottom", "layers": ["bg1"], "keep": true,
   "bloom": 0.8, "radius": 8, "bloom_tint": [1.0, 0.7, 0.5]},
  {"name": "roulette winning cell", "scene": "0x17f", "screen": "bottom", "layers": ["obj"], "pal": 0, "tiles": [0, 7],
   "exposure": 0.35, "saturation": 0.8, "bloom": 0.9, "radius": 8, "bloom_tint": [1.0, 1.0, 0.75]},
  {"name": "roulette winning cell edge", "scene": "0x17f", "screen": "bottom", "layers": ["obj"], "pal": 0, "tiles": 36,
   "exposure": 0.35, "saturation": 0.8, "bloom": 0.9, "radius": 8, "bloom_tint": [1.0, 1.0, 0.75]},
  {"name": "roulette casino light", "scene": "0x17f", "world_edge": [1.0, 0.8, 0.55], "world_edge_amount": 0.35,
   "world_exposure": -0.08},
  {"name": "loves me low sun", "scene": "0x186", "world_glow": 0.35, "world_glow_tint": [1.0, 0.75, 0.45],
   "world_glow_from": 0.6, "world_glow_radius": 12},
  {"name": "poker casino light", "scene": "0x17b", "world_edge": [1.0, 0.8, 0.55], "world_edge_amount": 0.35,
   "world_exposure": -0.08},
  {"name": "YOU WIN poker", "scene": "0x17b", "layers": ["obj"], "pal": 10, "tiles": [896, 919], "rect": [0, 128, 256, 64],
   "keep": true, "bloom": 0.8, "radius": 9, "bloom_tint": [1.0, 0.8, 0.5]},
  {"name": "YOU WIN roulette", "scene": "0x17f", "layers": ["obj"], "pal": 10, "tiles": [896, 919], "rect": [0, 128, 256, 64],
   "keep": true, "bloom": 0.8, "radius": 9, "bloom_tint": [1.0, 0.8, 0.5]},
  {"name": "YOU WIN concentration", "scene": "0x16a", "layers": ["obj"], "pal": 10, "tiles": [896, 919], "rect": [0, 128, 256, 64],
   "keep": true, "bloom": 0.8, "radius": 9, "bloom_tint": [1.0, 0.8, 0.5]},
  {"name": "YOU WIN concentration 2", "scene": "0x16b", "layers": ["obj"], "pal": 10, "tiles": [896, 919], "rect": [0, 128, 256, 64],
   "keep": true, "bloom": 0.8, "radius": 9, "bloom_tint": [1.0, 0.8, 0.5]},
  {"name": "YOU WIN card match", "scene": "0x17d", "layers": ["obj"], "pal": 10, "tiles": [896, 919], "rect": [0, 128, 256, 64],
   "keep": true, "bloom": 0.8, "radius": 9, "bloom_tint": [1.0, 0.8, 0.5]},
  {"name": "YOU WIN card match 2", "scene": "0x17e", "layers": ["obj"], "pal": 10, "tiles": [896, 919], "rect": [0, 128, 256, 64],
   "keep": true, "bloom": 0.8, "radius": 9, "bloom_tint": [1.0, 0.8, 0.5]},
  {"name": "YOU WIN bet cards", "scene": "0x184", "layers": ["obj"], "pal": 10, "tiles": [896, 919], "rect": [0, 128, 256, 64],
   "keep": true, "bloom": 0.8, "radius": 9, "bloom_tint": [1.0, 0.8, 0.5]}
]})J";

static const Fx2DSet &fx2d_list_for(int choice, const std::string &pack_dir);
// (each picture's 2D asks from its own core -- split screen's builds at once: each set made once, under the lock)
static std::recursive_mutex g_sets_lock;

const Fx2DSet &fx2d_set_for(int choice, int hud, const std::string &pack_dir) {
    if (choice < 0 || choice > 4) choice = 0;
    hud &= 2047;
    std::lock_guard<std::recursive_mutex> lock(g_sets_lock);
    if (!hud) return fx2d_list_for(choice, pack_dir);
    static Fx2DSet with[5][2048];
    static bool made[5][2048];
    if (!made[choice][hud]) {
        made[choice][hud] = true;
        Fx2DSet &w = with[choice][hud];
        Fx2DSet part;
        std::string src;
        auto add = [&](const char *text, const char *name) {
            fx2d_parse_text(text, part);
            w.list.insert(w.list.end(), part.list.begin(), part.list.end());
            src += (src.empty() ? "" : " + ") + std::string(name);
        };
        if (hud & 1) add(kHudShadow, "HUD shadows");
        if (hud & 2) add(kHudHighlights, "HUD highlights");
        if (hud & 4) add(kPauseBlur, "pause blur");
        if (hud & 8) add(kHitFlash, "hit flash");
        if (hud & 16) add(kTextBox, "text box shadow");
        if (hud & 32) add(kPowerTint, "power-up tint");
        if (hud & 64) add(kCountFlash, "coin and 1-up flashes");
        if (hud & 128) add(kGotGlow, "star glow");
        if (hud & 256) add(kFrostCorners, "frost corners");
        if (hud & 512) add(kMinigameFx, "minigame effects");
        if (hud & 1024) { w.art = true; src += (src.empty() ? "" : " + ") + std::string("glowing art"); }
        const Fx2DSet &rest = fx2d_list_for(choice, pack_dir);
        w.list.insert(w.list.end(), rest.list.begin(), rest.list.end());
        w.source = src + (rest.empty() ? std::string() : " + " + rest.source);
    }
    return with[choice][hud];
}

static const Fx2DSet &fx2d_list_for(int choice, const std::string &pack_dir) {
    static Fx2DSet sets[5];
    static bool read[5];
    static const Fx2DSet none;
    if (choice <= 0 || choice > 4) return none;
    std::lock_guard<std::recursive_mutex> lock(g_sets_lock);
    if (!read[choice]) {
        read[choice] = true;
        Fx2DSet &s = sets[choice];
        if (choice == 4) {
            const char *e = std::getenv("SM64DS_FX2D");
            s.source = e && *e ? e : pack_dir + "/fx2d.json";
            json::Value v;
            if (!json::parse_file(s.source, v) || !fx2d_parse(v, s)) std::fprintf(stderr, "fx2d: %s: no effects read\n", s.source.c_str());
        } else {
            s.source = choice == 1 ? "demo: local" : choice == 2 ? "demo: scene" : "demo: both";
            Fx2DSet a, b;
            if (choice & 1) fx2d_parse_text(kDemoLocal, a);
            if (choice & 2) fx2d_parse_text(kDemoScene, b);
            s.list = a.list;
            s.list.insert(s.list.end(), b.list.begin(), b.list.end());
        }
        std::fprintf(stderr, "fx2d: %s, %zu effects\n", s.source.c_str(), s.list.size());
    }
    return sets[choice];
}

namespace {

uint32_t r16(const uint8_t *mem, uint32_t a) { return (uint32_t)(mem[a] | mem[a + 1] << 8); }

// one OAM entry as its tiles and place (as ntr's render_obj_line and tiles2d's decode read them)
struct ObjBox {
    bool on = false;
    int x, y, bw, bh, w, h;
    uint32_t tile, pal;
    bool bpp8, affine;
};
ObjBox obj_box(const uint8_t *mem, int e, int n) {
    static const int sizes[3][4][2] = {
        {{8, 8}, {16, 16}, {32, 32}, {64, 64}}, {{16, 8}, {32, 8}, {32, 16}, {64, 32}}, {{8, 16}, {8, 32}, {16, 32}, {32, 64}}};
    ObjBox o;
    const uint32_t oam = 0x07000000u + e * 0x400u;
    const uint32_t a0 = r16(mem, oam + n * 8), a1 = r16(mem, oam + n * 8 + 2), a2 = r16(mem, oam + n * 8 + 4);
    const unsigned shape = (a0 >> 14) & 3, sz = (a1 >> 14) & 3;
    if ((!(a0 & 0x100) && (a0 & 0x200)) || shape == 3) return o;   // (hidden)
    o.on = true;
    o.w = sizes[shape][sz][0];
    o.h = sizes[shape][sz][1];
    o.bw = (a0 & 0x300) == 0x300 ? o.w * 2 : o.w;
    o.bh = (a0 & 0x300) == 0x300 ? o.h * 2 : o.h;
    o.y = (int)(a0 & 0xFF);
    o.x = (int)(a1 & 0x1FF);
    o.tile = a2 & 0x3FF;
    o.pal = a2 >> 12;
    o.bpp8 = (a0 & 0x2000) != 0;
    o.affine = (a0 & 0x100) != 0;
    return o;
}
// whether tile data at `data` is one of the entry's tiles
bool obj_has(const uint8_t *mem, int e, const ObjBox &o, uint32_t data) {
    const uint32_t ov = e ? 0x06600000u : 0x06400000u, reg = 0x04000000u + e * 0x1000u;
    const uint32_t dispcnt = r16(mem, reg) | r16(mem, reg + 2) << 16;
    const uint32_t tb = o.bpp8 ? 64 : 32;
    if (dispcnt & 0x10) {   // 1D: one run
        const uint32_t start = ov + o.tile * (32u << ((dispcnt >> 20) & 3));
        return data >= start && data < start + (uint32_t)(o.w / 8) * (o.h / 8) * tb;
    }
    for (int r = 0; r < o.h / 8; ++r) {   // 2D: a row of 32 tiles a row of the sprite
        const uint32_t start = ov + (o.tile + r * 32) * 32;
        if (data >= start && data < start + (uint32_t)(o.w / 8) * tb) return true;
    }
    return false;
}
bool in_box(const ObjBox &o, int X, int Y) {
    return ((X - o.x) & 511) < o.bw && ((Y - o.y) & 255) < o.bh;
}

// SM64DS_FX2D_TRACE=<frame>: the sprites on the screen that frame, for writing effect lists -- each palette's pixels'
// box and tiles, and the OAM entries showing
void trace(const uint8_t *mem, const TileRefs *tr, int screen, uint32_t scene, uint32_t frame) {
    if (!trace_frame(frame)) return;
    struct Acc { int x0 = 999, y0 = 999, x1 = -1, y1 = -1, t0 = 1 << 30, t1 = -1, n = 0; };
    std::map<uint32_t, Acc> by_pal;   // e << 16 | pal (0xFF 256-colour); tiles: its pixels' tile data, 32-byte units
    int eng = -1;
    for (int s = 4; s < 8; ++s)
        for (int i = 0; i < DS_PX; ++i) {
            if (!(tr->lay[s][i] & 0x40000000u)) continue;
            const uint64_t ref = tr->ref[s][i];
            const uint32_t data = 0x06000000u + (uint32_t)(((ref >> 10) & 0xFFFFF) << 5);
            if (data < 0x06400000u || data >= 0x06800000u) continue;
            const int e = (int)((data >> 21) & 1);
            eng = e;
            const uint32_t pa = 0x05000000u + (uint32_t)(((ref >> 34) & 0xFFFFFF) << 1), base = 0x05000200u + e * 0x400u;
            const uint32_t pal = (ref & 0x100) || pa < base || pa >= base + 512 ? 0xFF : (pa - base) / 32;
            Acc &a = by_pal[(uint32_t)e << 16 | pal];
            const int X = i % 256, Y = i / 256, t = (int)((data - (e ? 0x06600000u : 0x06400000u)) / 32);
            a.x0 = std::min(a.x0, X); a.y0 = std::min(a.y0, Y); a.x1 = std::max(a.x1, X); a.y1 = std::max(a.y1, Y);
            a.t0 = std::min(a.t0, t); a.t1 = std::max(a.t1, t); ++a.n;
        }
    std::fprintf(stderr, "fx2d trace f%u screen %d (scene 0x%x, engine %c):\n", frame, screen, scene, eng < 0 ? '-' : "AB"[eng]);
    for (auto &[k, a] : by_pal)
        std::fprintf(stderr, "  pal %3u: box [%d, %d, %d, %d], tiles %d-%d, %d px\n", k & 0xFFFF, a.x0, a.y0, a.x1 - a.x0 + 1,
                     a.y1 - a.y0 + 1, a.t0, a.t1, a.n);
    if (eng >= 0)
        for (int n = 0; n < 128; ++n) {
            const ObjBox o = obj_box(mem, eng, n);
            if (!o.on || (o.y >= 192 && o.y + o.bh <= 256)) continue;
            std::fprintf(stderr, "  oam %3d: x %d y %d %dx%d tile %u pal %u%s%s\n", n, o.x >= 256 ? o.x - 512 : o.x,
                         o.y >= 192 ? o.y - 256 : o.y, o.bw, o.bh, o.tile, o.pal, o.bpp8 ? " (256-colour)" : "",
                         o.affine ? " affine" : "");
        }
}

}  // namespace

namespace {

float smooth01(float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * (3 - 2 * x); }

// how strongly an entry applies this frame (0-1; 0: not at all): its drive by the game's state and clock (fx2d.h DRIVE).
// Kept once a frame (both screens ask: the same answer)
float drive_strength(const Fx2DEffect &e, const HiresPresent *hp) {
    if (e.drive == Fx2DEffect::always) return 1;
    if (!hp) return 0;
    const float now = hp->hud_time;
    if (now == e.d_last) return e.d_s;
    const float dt = e.d_last < 0 || now < e.d_last ? 0.0f : std::min(now - e.d_last, 0.1f);   // (this step, game time)
    if (now < e.d_last) { e.d_t0 = e.d_off = e.d_seen = -1; e.d_stars = -1; e.d_s = 0; e.d_hold = 0; }   // (the clock went back: start over)
    e.d_last = now;
    const bool hud = (hp->hud_state >> 31) & 1;
    float s = 0;
    if (e.drive == Fx2DEffect::star_get) {
        // the count as the counter shows it: when it shows a higher one than it last did -- the moment it changes on
        // screen (a star got while it was away: when it shows again). Away 20 s, forgotten (a file chosen anew)
        const int stars = (int)((hp->hud_state >> 4) & 0x3FF);
        const bool shown = hud && (hp->hud_group[0][0][0] | hp->hud_group[0][0][1] | hp->hud_group[0][1][0] | hp->hud_group[0][1][1]);
        if (!shown && e.d_seen >= 0 && now - e.d_seen > 20) e.d_stars = -1;
        // (SM64DS_FX2D_STAR=<frame>, test runs: as if a new star showed on that frame)
        static const long test = std::getenv("SM64DS_FX2D_STAR") ? std::atol(std::getenv("SM64DS_FX2D_STAR")) : -1;
        static bool tested = false;   // (the first picture on or after that frame: pictures come once an update)
        if (shown && test >= 0 && !tested && (long)hp->frame >= test) { e.d_t0 = now; tested = true; }
        if (shown) {
            if (e.d_stars >= 0 && stars > e.d_stars) e.d_t0 = now;
            e.d_stars = stars;
            e.d_seen = now;
        }
        if (e.d_t0 >= 0) {
            const float t = now - e.d_t0;
            s = t < e.rise ? smooth01(e.rise > 0 ? t / e.rise : 1) : 1 - smooth01((t - e.rise) / e.fall);
            if (t >= e.rise + e.fall) { e.d_t0 = -1; s = 0; }
        }
    } else if (e.drive == Fx2DEffect::hit) {   // a moment from the step the picture's player is hurt (hud_state 14-21: hits taken)
        const int seq = (int)((hp->hud_state >> 14) & 0xFF);
        static const long test = std::getenv("SM64DS_FX2D_HIT") ? std::atol(std::getenv("SM64DS_FX2D_HIT")) : -1;   // (test runs)
        static bool tested = false;
        if (test >= 0 && !tested && (long)hp->frame >= test) { e.d_t0 = now; tested = true; }
        if (e.d_stars >= 0 && seq != e.d_stars) e.d_t0 = now;
        e.d_stars = seq;
        if (e.d_t0 >= 0) {   // (its first picture already a step in: lit on the step it happens)
            const float t = now - e.d_t0 + 1 / 30.0f;
            s = t < e.rise ? (e.rise > 0 ? t / e.rise : 1.0f) : 1 - smooth01((t - e.rise) / e.fall);
            if (t >= e.rise + e.fall) { e.d_t0 = -1; s = 0; }
        }
    } else if (e.drive == Fx2DEffect::text_box) {   // while the message box shows (its window opening and closing: its size)
        s = (hp->text_box >> 31) & 1;
    } else if (e.drive == Fx2DEffect::got) {   // a moment from the step the picture's player collects a star or a key (hud_state 22-25)
        const int seq = (int)((hp->hud_state >> 22) & 0xF);
        if (e.d_stars >= 0 && seq != e.d_stars) e.d_t0 = now;
        e.d_stars = seq;
        if (e.d_t0 >= 0) {   // (its first picture already a step in)
            const float t = now - e.d_t0 + 1 / 30.0f;
            s = t < e.rise ? smooth01(e.rise > 0 ? t / e.rise : 1) : 1 - smooth01((t - e.rise) / e.fall);
            if (t >= e.rise + e.fall) { e.d_t0 = -1; s = 0; }
        }
    } else if (e.drive == Fx2DEffect::count_up) {
        // a count going up as its counter shows it (hud_counts; the stars from hud_state): a flash from that step --
        // full past a multiple of `every`, `small` of one otherwise, its fall as long as the flash is big. A count
        // going down (a new course's coins) only noted
        const int c = e.count == 3 ? (int)(hp->hud_counts & 0xFFFF) : e.count == 4 ? (int)((hp->hud_counts >> 16) & 0xFF)
                                                                                   : (int)((hp->hud_state >> 4) & 0x3FF);
        const int g = std::clamp(e.count, 1, 4) - 1;
        const bool shown = hud && (hp->hud_group[g][0][0] | hp->hud_group[g][0][1] | hp->hud_group[g][1][0] | hp->hud_group[g][1][1]) != 0;
        if (shown) {
            if (e.d_stars >= 0 && c > e.d_stars) {
                e.d_t0 = now;
                e.d_hold = c / e.every > e.d_stars / e.every ? 1.0f : e.small;   // (how big this one is)
            }
            e.d_stars = c;
        }
        if (e.d_t0 >= 0) {   // (its first picture already a step in: lit on the picture the count shows, not after it)
            const float t = now - e.d_t0 + 1 / 30.0f, fall = e.fall * std::max(e.d_hold, 0.35f);
            s = e.d_hold * (t < e.rise ? smooth01(e.rise > 0 ? t / e.rise : 1) : 1 - smooth01((t - e.rise) / fall));
            if (t >= e.rise + fall) { e.d_t0 = -1; s = 0; }
        }
    } else if (e.drive == Fx2DEffect::power_up) {   // toward 1 while the player has it (~`rise`), toward 0 after (~`fall`)
        // (an exponential ease, as "paused"); running out (bit 8: the DS blinks it) a pulse three times a second
        const bool on = (hp->power & (e.power ? e.power : 63u)) != 0;
        const float tau = std::max(1e-3f, (on ? e.rise : e.fall) / 3), step = std::max(dt, 1 / 60.0f);
        e.d_hold += ((on ? 1.0f : 0.0f) - e.d_hold) * (1 - std::exp(-step / tau));
        if (!on && e.d_hold < 0.01f) e.d_hold = 0;
        if (on && e.d_hold > 0.995f) e.d_hold = 1;
        s = e.d_hold;
        if (on && (hp->power & 256u)) {
            if (e.d_t0 < 0) e.d_t0 = now;
            s *= 0.6f + 0.4f * std::cos(6.2831853f * 3.0f * (now - e.d_t0));
        } else e.d_t0 = -1;
    } else if (e.drive == Fx2DEffect::paused) {   // toward 1 while paused (~`rise`), toward 0 after (~`fall`)
        // (an exponential ease: most of the way in its first steps both ways -- the first paused picture already
        //  softened, the first one back in play mostly clear -- settled in about rise / fall)
        const bool on = (hp->hud_state >> 30) & 1;
        const float tau = std::max(1e-3f, (on ? e.rise : e.fall) / 3), step = std::max(dt, 1 / 60.0f);
        e.d_hold += ((on ? 1.0f : 0.0f) - e.d_hold) * (1 - std::exp(-step / tau));
        if (!on && e.d_hold < 0.01f) e.d_hold = 0;
        if (on && e.d_hold > 0.995f) e.d_hold = 1;
        s = e.d_hold;
    } else {   // low_health: a pulse while the meter shows few wedges, from 0 when it starts; out over 0.15 s after
        const int w = (int)(hp->hud_state & 15);
        if (hud && w > 0 && w <= e.low) {
            if (e.d_t0 < 0) e.d_t0 = now;
            e.d_off = -1;
            s = 0.5f - 0.5f * std::cos(6.2831853f * (now - e.d_t0) / e.period);
        } else {
            if (e.d_t0 >= 0) { e.d_off = now; e.d_hold = e.d_s; e.d_t0 = -1; }
            if (e.d_off >= 0) {
                s = e.d_hold * (1 - smooth01((now - e.d_off) / 0.15f));
                if (now - e.d_off >= 0.15f) e.d_off = -1;
            }
        }
    }
    e.d_s = s;
    return s;
}

}  // namespace

void fx2d_frame(const Fx2DSet &set, const uint8_t *mem, const TileRefs *tr, const Fx2DLayers &L, int screen, uint32_t scene,
                uint32_t frame, Fx2DFrame &out) {
    const int LX = L.lx, LW = DS_W + 2 * LX;
    out.lw = LW;
    out.params = Fx2DParams{};
    out.on = out.local = out.bloom = out.shadow = false;
    out.radius = out.shadow_radius = 0;
    out.shadow_off[0] = out.shadow_off[1] = 0;
    out.world_blur = out.world_mix = out.world_exp = 0;
    out.world_sat = 1;
    out.world_edge_amount = 0;
    out.world_glow = out.world_glow_radius = 0;
    out.world_frost = out.world_frost_radius = 0;
    out.box = false;
    out.box_frost = out.box_mix = out.box_shadow = 0;
    out.mask.clear();
    if (tr) trace(mem, tr, screen, scene, frame);
    if (trace_frame(frame) && L.hp)
        std::fprintf(stderr, "  hud: state %08x (shown %d, wedges %u, stars %u), time %.3f s; stars A %016llx%016llx B %016llx%016llx, "
                     "power A %016llx%016llx B %016llx%016llx\n", L.hp->hud_state, (int)(L.hp->hud_state >> 31), L.hp->hud_state & 15,
                     (L.hp->hud_state >> 4) & 0x3FF, L.hp->hud_time,
                     (unsigned long long)L.hp->hud_group[0][0][1], (unsigned long long)L.hp->hud_group[0][0][0],
                     (unsigned long long)L.hp->hud_group[0][1][1], (unsigned long long)L.hp->hud_group[0][1][0],
                     (unsigned long long)L.hp->hud_group[1][0][1], (unsigned long long)L.hp->hud_group[1][0][0],
                     (unsigned long long)L.hp->hud_group[1][1][1], (unsigned long long)L.hp->hud_group[1][1][0]);
    // this screen's entries, a group each (1-15), in the list's order
    struct Use { const Fx2DEffect *e; uint8_t g; };
    std::vector<Use> uses;
    for (const Fx2DEffect &e : set.list) {
        if (e.t.screen >= 0 && e.t.screen != screen) continue;
        if (e.t.scene && (e.t.scene == kFxGame ? scene != 0 : e.t.scene == kFxMinigame ? scene == 0 : e.t.scene != scene)) continue;
        if (e.t.sublevels && !(L.hp && L.hp->sublevel < 64 && ((e.t.sublevels >> L.hp->sublevel) & 1))) continue;
        const float k = drive_strength(e, L.hp);   // (driven by the game's state: not there at 0)
        if (k <= 0.001f) continue;
        if (e.box && L.hp && (L.hp->text_box >> 31) && (screen == (int)L.hp->sprite_ovr_screen ? 1 : 0) == (int)(L.hp->text_box & 1)) {
            // the message box, when it is on this screen's engine: its window this frame; the strongest frost and shadow
            const uint32_t r = L.hp->text_rect;
            out.box = true;
            for (int c = 0; c < 4; ++c) out.box_rect[c] = (float)((r >> (8 * c)) & 0xFF);
            if (e.box_frost * k > out.box_frost * out.box_mix) { out.box_frost = e.box_frost; out.box_mix = k; }
            if (e.box_shadow * k > out.box_shadow) {
                out.box_shadow = e.box_shadow * k;
                out.box_radius = e.box_shadow_radius;
                out.box_off[0] = e.box_shadow_offset[0];
                out.box_off[1] = e.box_shadow_offset[1];
            }
        }
        if (e.world) {   // the 3D's look on this screen: the strongest blur, the grades multiplied (each toward none by k)
            if (e.world_blur > 0 && k * e.world_blur > out.world_mix * out.world_blur) { out.world_blur = e.world_blur; out.world_mix = k; }
            out.world_sat *= 1 + (e.world_saturation - 1) * k;
            out.world_exp += e.world_exposure * k;
            if (e.world_edge_amount * k > out.world_edge_amount) {
                out.world_edge_amount = e.world_edge_amount * k;
                for (int c = 0; c < 3; ++c) out.world_edge[c] = e.world_edge[c];
            }
            if (e.world_glow * k > out.world_glow) {
                out.world_glow = e.world_glow * k;
                for (int c = 0; c < 3; ++c) out.world_glow_tint[c] = e.world_glow_tint[c];
                out.world_glow_from = e.world_glow_from;
                out.world_glow_radius = e.world_glow_radius;
            }
            if (e.world_frost * k > out.world_frost) {
                out.world_frost = e.world_frost * k;
                for (int c = 0; c < 3; ++c) out.world_frost_tint[c] = e.world_frost_tint[c];
                out.world_frost_radius = e.world_frost_radius;
            }
            // (an entry for the 3D alone is no 2D group: no compose pass for it)
            if (!e.grade && e.bloom <= 0 && e.shadow <= 0 && !e.keep && !e.override_) continue;
        }
        if (e.box && !e.world && !e.grade && e.bloom <= 0 && e.shadow <= 0 && !e.keep && !e.override_) continue;   // (nor one for the box alone)
        if (uses.size() >= 15) {
            static bool told;
            if (!told) std::fprintf(stderr, "fx2d: more than 15 effects on a screen: the rest left out\n");
            told = true;
            break;
        }
        const uint8_t g = (uint8_t)(uses.size() + 1);
        Fx2DGroup &G = out.params.g[g];
        const bool whole = k >= 1;   // (its own values exactly; a drive part-way: each toward none)
        for (int c = 0; c < 3; ++c) G.grade[c] = whole ? e.tint[c] : 1 + (e.tint[c] - 1) * k;
        G.grade[3] = e.exposure * k;
        for (int c = 0; c < 3; ++c) G.emit[c] = e.bloom > 0 ? e.bloom * e.bloom_tint[c] * k : 0.0f;
        G.sat = whole ? e.saturation : 1 + (e.saturation - 1) * k;
        G.shade = e.shadow * k;
        G.flags = (e.grade ? 1u : 0u) | (e.override_ ? 2u : 0u) | (e.keep ? 4u : 0u);
        uses.push_back(Use{&e, g});
    }
    if (uses.empty() && !set.art) return;
    // the scene's and the layers' groups (the later entry wins)
    for (const Use &u : uses) {
        if (u.e->t.local()) continue;
        if (u.e->t.layers == 0) { out.params.layer[10] = u.g; continue; }
        for (int s = 0; s < kFxSlices; ++s) {
            const uint32_t bit = s < 4 ? 1u << s : s < 9 ? 16u : 32u;
            if (u.e->t.layers & bit) out.params.layer[s] = u.g;
        }
    }
    // the local ones: regions, then sprites, each in the list's order -- the last to claim a pixel's slot has it
    std::vector<const Use *> local;
    for (const Use &u : uses) if (u.e->t.local() && !u.e->t.sprite()) local.push_back(&u);
    for (const Use &u : uses) if (u.e->t.sprite()) local.push_back(&u);
    if (!local.empty() && tr) {
        const size_t slice = (size_t)LW * DS_H;
        out.mask.assign(slice * kFxSlices, 0);
        for (const Use *u : local) {
            const Fx2DTarget &t = u->e->t;
            const uint32_t layers = t.layers ? t.layers : 0x3F;
            const int x0 = t.rect ? std::max(0, t.x) : 0, y0 = t.rect ? std::max(0, t.y) : 0;
            const int x1 = t.rect ? std::min(DS_W, t.x + t.w) : DS_W, y1 = t.rect ? std::min(DS_H, t.y + t.h) : DS_H;
            // a sprite entry's OAM entries this frame, both engines (each pixel's own engine picks): those its oam, tiles
            // (their tile number) and pal name
            std::vector<std::pair<int, ObjBox>> objs;
            bool sel[2][128] = {};
            if (t.sprite())
                for (int e = 0; e < 2; ++e)
                    for (int n = 0; n < 128; ++n) {
                        if (t.oam_lo >= 0 && (n < t.oam_lo || n > t.oam_hi)) continue;
                        const ObjBox o = obj_box(mem, e, n);
                        if (!o.on) continue;
                        if (t.tile_lo >= 0 && ((int)o.tile < t.tile_lo || (int)o.tile > t.tile_hi)) continue;
                        if (t.pal >= 0 && (o.bpp8 || (int)o.pal != t.pal)) continue;
                        if (t.affine >= 0 && (int)o.affine != t.affine) continue;
                        if (t.hud && !(L.hp && ((L.hp->hud_group[t.hud - 1][e][n >> 6] >> (n & 63)) & 1))) continue;
                        objs.push_back({e << 8 | n, o});
                        sel[e][n] = true;
                    }
            if (t.sprite() && objs.empty()) continue;
            // a minigame figure in 3D is one picture of several sprites: one of them chosen, all of them are (their
            // pixels drawn from the figure too -- else a foot of another OAM entry kept its old look, cut straight)
            if (t.sprite() && L.figures)
                for (int e = 0; e < 2; ++e)
                    for (const FigureFrame::Inst &in : L.figures[e].insts) {
                        bool any = false;
                        for (int piece : in.pieces) any |= piece >= 0 && piece < 128 && sel[e][piece];
                        if (!any) continue;
                        for (int piece : in.pieces)
                            if (piece >= 0 && piece < 128 && !sel[e][piece])
                                if (ObjBox o = obj_box(mem, e, piece); o.on) { objs.push_back({e << 8 | piece, o}); sel[e][piece] = true; }
                    }
            // a minigame figure's own entries (drawn over its model's box, where its sprites have no pixel): the figure
            // is the sprite group of its pieces, so it is in the target if one of its pieces is
            auto fig_in = [&](uint16_t src) -> bool {
                const int e = (src >> 8) & 1, n = src & 0xFF;
                if (!L.figures || n >= (int)L.figures[e].insts.size()) return false;
                for (int piece : L.figures[e].insts[(size_t)n].pieces)
                    if (piece >= 0 && piece < 128 && sel[e][piece]) return true;
                return false;
            };
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) {
                    const size_t m = (size_t)y * LW + (size_t)(x + LX);
                    for (int s = 0; s < kFxSlices; ++s) {
                        const uint32_t bit = s < 4 ? 1u << s : s < 9 ? 16u : 32u;
                        if (!(layers & bit)) continue;
                        const uint32_t lay = s < 8 ? L.llay[s * slice + m] : 0;
                        if (s < 8 && !(lay & 0x40000000u)) continue;   // (the layers that are here, as drawn)
                        if (t.sprite()) {   // a sprite's own pixels: its tiles, its palette, its OAM entries'
                            if (s < 4 || s > 7) continue;
                            const uint16_t src = L.lsrc[s * slice + m];
                            if (src & 0x8000) {
                                if (!fig_in(src)) continue;
                            } else {
                                if (src == 0) continue;
                                const uint64_t ref = tr->ref[src - 1][y * DS_W + x];
                                const uint32_t data = 0x06000000u + (uint32_t)(((ref >> 10) & 0xFFFFF) << 5);
                                if (data < 0x06400000u || data >= 0x06800000u) continue;
                                const int e = (int)((data >> 21) & 1);
                                bool hit = false;   // (a pixel of one of the entries: in its box, one of its tiles)
                                // (fig_in's own entries take the figures' pieces just added too: sel)
                                for (const auto &[k, o] : objs)
                                    if ((k >> 8) == e && in_box(o, x, y) && obj_has(mem, e, o, data)) { hit = true; break; }
                                if (!hit) continue;
                            }
                        }
                        if (t.chroma > 0) {   // (only its coloured pixels: the layer's DS colour that saturated)
                            if (s >= 8 || !(lay & 0x8000u)) continue;
                            const uint32_t c = lay;
                            const int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
                            const int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
                            if (mx == 0 || (float)(mx - mn) / (float)mx < t.chroma) continue;
                        }
                        out.mask[s * slice + m] = u->g;
                    }
                }
        }
    }
    // the art's own light (ArtEmitTable, Display -> Glowing art): each layer pixel whose art carries an "emit" -- found
    // by its tile, address, palette (and this minigame) as the art is, lit in its mask at the stored texel -- into a
    // group of its light, where no entry's own group is
    float art_radius = 0;
    size_t art_px = 0;
    if (set.art && L.art && !L.art->empty() && tr && L.lsrc &&
        (L.art->any_scene || (scene >= 0x168u && scene < 0x168u + 64 && ((L.art->scenes >> (scene - 0x168u)) & 1)))) {
        const size_t slice = (size_t)LW * DS_H;
        uint8_t next = (uint8_t)(uses.size() + 1);
        std::vector<uint8_t> gid(L.art->list.size(), 0);
        for (int s = 0; s < LAYER_SLOTS; ++s)
            for (int y = 0; y < DS_H; ++y) {
                uint64_t last = ~0ull;
                int id = 0;
                for (int x = 0; x < DS_W; ++x) {
                    const size_t m = (size_t)s * slice + (size_t)y * LW + (size_t)(x + LX);
                    if (!(L.llay[m] & 0x40000000u)) continue;
                    if (!out.mask.empty() && out.mask[m]) continue;   // (an entry's own group here: it wins)
                    const uint16_t src = L.lsrc[m];
                    if (src == 0 || (src & 0x8000)) continue;   // (none, or a minigame figure's own entry)
                    const uint64_t ref = tr->ref[src - 1][y * DS_W + x];
                    if (!(ref & 0x200)) continue;   // (a clear texel gives no light)
                    if (const uint64_t tile = ref & 0x03FFFFFC3FFFFFC0ull; tile != last) {   // (tiles2d's kCacheMask: the tile, palette, flips)
                        last = tile;
                        id = 0;
                        const uint32_t data = 0x06000000u + (uint32_t)(((ref >> 10) & 0xFFFFF) << 5);
                        const uint32_t pal = 0x05000000u + (uint32_t)(((ref >> 34) & 0xFFFFFF) << 1);
                        const uint64_t key = pack::ui_tile_key(mem, ref | 0x200);
                        auto it = scene ? L.art->by_key.find(ui_scoped_key(key, data, pal, scene)) : L.art->by_key.end();
                        if (it == L.art->by_key.end()) it = L.art->by_key.find(ui_scoped_key(key, data, pal));
                        if (it != L.art->by_key.end()) id = it->second;
                    }
                    if (!id) continue;
                    const ArtEmit &a = L.art->list[(size_t)id - 1];
                    if (!((a.mask >> (ref & 63)) & 1)) continue;
                    uint8_t &g = gid[(size_t)id - 1];
                    if (!g) {   // its group: one already made for the same light, else a new one
                        for (size_t j = 0; j < gid.size() && !g; ++j) {
                            const ArtEmit &b = L.art->list[j];
                            if (gid[j] && b.emit[0] == a.emit[0] && b.emit[1] == a.emit[1] && b.emit[2] == a.emit[2] && b.radius == a.radius) g = gid[j];
                        }
                        if (!g) {
                            if (next > 15) continue;
                            g = next++;
                            Fx2DGroup &G = out.params.g[g];
                            G = Fx2DGroup{};
                            for (int c = 0; c < 3; ++c) { G.grade[c] = 1; G.emit[c] = a.emit[c]; }
                            G.sat = 1;
                        }
                    }
                    if (out.mask.empty()) out.mask.assign(slice * kFxSlices, 0);
                    out.mask[m] = g;
                    art_radius = std::max(art_radius, a.radius);
                    ++art_px;
                }
            }
    }
    // what applies at all: a used group (a local one that has a pixel left), and the bloom's radius (the largest)
    bool used[16] = {};
    for (int s = 0; s < 11; ++s) used[out.params.layer[s]] = true;
    bool any_local = false;
    for (uint8_t g : out.mask) if (g) { used[g] = true; any_local = true; }
    out.local = any_local;
    used[0] = false;
    if (trace_frame(frame)) {
        int n[16][kFxSlices] = {};
        const size_t slice = (size_t)LW * DS_H;
        for (size_t k = 0; k < out.mask.size(); ++k) ++n[out.mask[k]][k / slice];
        for (const Use &u : uses) {
            std::fprintf(stderr, "  group %d %s:", u.g, u.e->name.c_str());
            for (int sl = 0; sl < kFxSlices; ++sl) if (n[u.g][sl]) std::fprintf(stderr, " slot %d %d px", sl, n[u.g][sl]);
            std::fprintf(stderr, "%s\n", u.e->t.local() ? "" : " (layer/scene)");
        }
        if (set.art) std::fprintf(stderr, "  glowing art: %zu px\n", art_px);
    }
    if (art_px) { out.on = true; out.bloom = true; out.radius = std::max(out.radius, art_radius); }
    for (const Use &u : uses) {
        if (!used[u.g]) continue;
        out.on = true;
        if (u.e->bloom > 0) { out.bloom = true; out.radius = std::max(out.radius, u.e->radius); }
        if (u.e->shadow > 0) {
            out.shadow = true;
            out.shadow_off[0] = u.e->shadow_offset[0];
            out.shadow_off[1] = u.e->shadow_offset[1];
            out.shadow_radius = std::max(out.shadow_radius, u.e->shadow_radius);
        }
    }
    out.params.flags = (out.local ? 1u : 0u) | (out.bloom ? 2u : 0u);
}

}  // namespace scene

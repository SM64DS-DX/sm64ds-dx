// The VS menus by pad and on one screen, the course menu, the rematch and Practice's exit questions, VS's clock,
// rules and Battle settings.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "battle_music.h"
#include "runtime.h"
#include "split_cam.h"   // (split_cam's views: rt/split_cam.cpp)
#include "touchless.h"
#include "vs_flow.h"

// (declared as game_rt.cpp declares them)
extern "C" uint8_t *data_ov007_0210342c;   // the title menu's work block (WORK)
extern "C" uint16_t data_020a0e5a[];   // per player, two halfwords: the keys pressed this frame
extern "C" uint8_t gActivePlayerSlot;
extern "C" void func_02012790(int sound);
extern "C" int sm64ds_touchless;
using rt::g_frames;   // core's clock (read-only)
using rt::g_rematch_answer; using rt::g_rematch_seq; using rt::g_scores_up_at;   // split_cam's (read-only
using rt::rw::g_tl_bottom_frame;   // touchless's: the writable reference
using rt::menu_tap;   // touchless's

extern "C" int func_0203da9c(void);

// The VS menus with the pad and on one screen (touchless). On the DS the lobby took Start or a tap,
// "Practice alone?" a tap on Yes (Start picked No, nothing moved to Yes), the course select a tap
// on a course's picture -- all on the touch screen, which touchless single-screen play hides.
// Touchless shows the touch screen whole while they run (g_tl_bottom_frame, as the pause's
// touch-screen pages); A confirms with Start (the CheckMenuConfirm fix); A or Start is Yes, B is
// No; the D-pad steps through the courses and A picks.
static uint64_t g_rematch_up_at;   // (the last frame the PLAY AGAIN / QUIT VS question was up)
static int g_vs_go;                     // (game_vs_go, below)
static uint64_t g_vs_solo_yes_until;    // (Practice's "Practice alone?" answered Yes until then, below)
extern "C" void sm64ds_vs_menu(void) {
    // (not while the lobby goes on by itself -- the colour page done, a go pending, Practice's question answered: the
    //  touch screen's WAITING FOR OPPONENTS / TOUCH TO START flashed up whole for a step)
    if (g_vs_go > 0 || g_frames < g_vs_solo_yes_until) return;
    if (sm64ds_touchless && g_rematch_up_at != g_frames) g_tl_bottom_frame = g_frames;   // (that question: asked on the hall)
}
// The course select on the hall (use the lobby page to select the course too): the top
// screen stays -- the hall, SELECT COURSE, the Yoshis -- its painting the course chosen (the host app,
// game_vs_course), not the touch screen's pictures. It opens on the first course, not on none (TOUCH
// TO START); the chosen course is kept until the match, the Yoshis jumping into its painting.
extern "C" int func_0203d9b4(void);
extern "C" uint8_t gGamePaused, data_0209f20c, gVsExitScreenActive;
static int g_vs_course = -1;
static uint64_t g_vs_course_at;
// Past the DS's four, the adventure maps made VS courses (Bob-omb Battlefield first): shown as course
// 4 on, the DS's own course index kept on the last (Battle Fort) -- the match loads the map's sublevel instead
// (sm64ds_vs_level). One game only: over the link the others would load the DS's course.
static int g_vs_level_over = -1;   // an adventure map chosen as the VS course (its sublevel), -1 none
static const int kVsExtraLevels[] = {6, 3, 7, 36, 13};   // Bob-omb Battlefield, the castle courtyard, Whomp's Fortress, Bowser's arena (Dark World), Hazy Maze Cave
static int g_vs_extra;   // 0 the DS's course; k the k'th of kVsExtraLevels
extern "C" int sm64ds_link_icon(void);   // (-1: no link, or every player on this Mac)
static bool vs_extras_offered() { return sm64ds_link_icon() < 0; }
extern "C" void sm64ds_vs_course_menu(unsigned char *course) {
    if (*course > 3 && func_0203d9b4()) *course = 0;   // (the host's pick: the others' comes over the link)
    if (*course != 3 || !vs_extras_offered()) g_vs_extra = 0;
    g_vs_level_over = g_vs_extra ? kVsExtraLevels[g_vs_extra - 1] : -1;
    g_vs_course = *course <= 3 ? *course + g_vs_extra : -1;
    g_vs_course_at = g_frames;
}
// The touch screen's course page with an added course chosen: its four pictures and the name over them are the DS's own
// four's -- the name hidden (sm64ds_vs_course_extra: the host app writes the course's), the pictures the added ones'
// (the host app, over the frames: drawCourseTouch), four at a time from the first shown (4, or 5 with the ninth chosen).
// A tap picks the course under it; on the DS's page Battle Fort's own, not the added one chosen last.
static int vs_course_first() { return g_vs_extra > 4 ? g_vs_extra : 4; }
extern "C" int sm64ds_vs_course_extra(void) { return g_vs_extra; }
extern "C" int sm64ds_vs_course_slot(int course) { return course == 3 && g_vs_extra ? 3 + g_vs_extra - vs_course_first() : course; }
extern "C" void sm64ds_vs_course_tap(unsigned char *course) {
    if (*course > 3) return;
    const int k = g_vs_extra ? vs_course_first() + *course : *course;
    g_vs_extra = k > 3 ? k - 3 : 0;
    *course = static_cast<unsigned char>(k > 3 ? 3 : k);
}
// The colour page done (game_vs_go, from the host app): the lobby starts by itself once that many
// are in it, as a full lobby does -- no TOUCH TO START to press (we don't need step 3)
EXPORT("game_vs_go") void game_vs_go(uint32_t players) { g_vs_go = static_cast<int>(players); }
// Practice (that flow is broken as it still shows the screen waiting for opponent): game_vs_go(1) -- the
// lobby goes on by itself with the one player, and its "Practice alone?" is answered Yes (sm64ds_vs_yesno), as the
// 2-4 player choices go straight on
extern "C" int sm64ds_vs_go(int players) {
    if (g_vs_go < 1 || players < g_vs_go) return 0;
    if (g_vs_go == 1) g_vs_solo_yes_until = g_frames + 240;
    g_vs_go = 0;
    return 1;
}
// After a match, CONTINUE or QUIT VS: on one Mac, player 1 decides for everyone ("Player 1 decides" -- the
// others' games ask too, but nobody sees them). This game's own answer (sm64ds_vs_rematch_done: the step it takes) is
// counted for the host app to pass on; a split player's game is handed player 1's (game_vs_rematch) and gives it as
// soon as its own question is up.
static int g_rematch_force = -1;
static uint8_t g_rematch_sel;   // (the question's pick: 0 PLAY AGAIN, 1 QUIT VS)
// On one Mac (split screen: arg bit 8) QUIT VS goes straight to the title: the DS's "Cancel wireless
// communications?" means nothing there, and is answered Yes in every game (sm64ds_vs_quit_confirm).
static bool g_vs_local, g_quit_from_rematch;
extern bool g_vs_versus_sounds;   // (below, with sm64ds_sound_pos)
static uint64_t g_vs_exit_up_at;   // Practice's end asked on one screen (sm64ds_vs_exit_nav, below)
static uint8_t g_vs_exit_sel;
EXPORT("game_vs_rematch") uint32_t game_vs_rematch(int32_t arg) {
    g_vs_local = (arg & 0x100) != 0;
    g_vs_versus_sounds = g_vs_local;
    const int force = arg & 0xFF;
    if (force != 0xFF) g_rematch_force = force;
    if (data_ov007_0210342c) g_quit_from_rematch = false;
    // bit 31: the question is up (this frame or the last); bit 30: the title menu's program runs; bit 29: QUIT VS
    // picked (else PLAY AGAIN); bits 8-28 the answers counted; 0-7 the last answer
    // bit 28: the results are up (the counts over the Yoshis)
    // (4: the results draw every other frame, and stop a few frames before the question is up -- the counts went for
    //  two frames between them, then came back on the host's board)
    const bool scores = (g_scores_up_at && g_frames - g_scores_up_at <= 4) || (g_rematch_up_at && g_frames - g_rematch_up_at <= 2);
    const bool exit_up = sm64ds_touchless && g_vs_exit_up_at && g_frames - g_vs_exit_up_at <= 2;   // (Practice's end: asked alike)
    return ((g_frames - g_rematch_up_at <= 2 && g_rematch_up_at) || exit_up ? 0x80000000u : 0u) | (data_ov007_0210342c ? 0x40000000u : 0u) |
           ((exit_up ? g_vs_exit_sel : g_rematch_sel) ? 0x20000000u : 0u) | (scores ? 0x10000000u : 0u) | (g_rematch_seq & 0xFFFFF) << 8 |
           static_cast<uint32_t>(g_rematch_answer & 0xFF);
}
// ... and on one screen the question is asked on the hall (Prompt on the hall): the top screen stays,
// the host app lays "Play Again?" and the buttons over it (A and B answer it, sm64ds_vs_yesno)
// The VS exit screen after Practice (dScStage_c::VE_Update: TIME UP, TOUCH TO SELECT): two buttons on the touch screen --
// CONTINUE (x 8-247, y 56-87: back to the VS lobby) and QUIT VS (y 104-135: the title) -- that the DS takes by a tap, or
// Start / Select for the first; A only buzzed (the practice stuck at its end). The DS ends Practice there, not
// on the results hall the 2-4 player matches end on. Touchless: asked as those are -- the host app's PLAY AGAIN /
// QUIT VS buttons over the picture (game_vs_rematch bit 31, the pick bit 29), Left / Right choosing, A or Start
// taking the one picked, B moving to QUIT VS; the pick then tapped. Two screens: the DS's own, A or Start tapping
// CONTINUE, B QUIT VS. Continuing from Practice, the lobby goes straight on again (game_vs_go(1): its "Practice
// alone?" Yes) -- back to the course select.
extern "C" uint8_t data_0209fc50;   // the lobby's player count
extern "C" void sm64ds_vs_exit_nav(void) {
    uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
    if (g_vs_exit_up_at + 2 < g_frames) g_vs_exit_sel = 0;   // (a new end: PLAY AGAIN first)
    g_vs_exit_up_at = g_frames;
    int take = -1;
    if (sm64ds_touchless) {
        extern uint8_t gMainScreenLayers;
        gMainScreenLayers &= static_cast<uint8_t>(~(1u << 2));   // (the DS's TOUCH TO SELECT, main BG2: the buttons ask instead)
        if (pressed & (0x20 | 0x40)) { if (g_vs_exit_sel != 0) func_02012790(0x96); g_vs_exit_sel = 0; }
        else if (pressed & (0x10 | 0x80 | 0x02)) { if (g_vs_exit_sel != 1) func_02012790(0x96); g_vs_exit_sel = 1; }
        else if (pressed & (0x01 | 0x08)) take = g_vs_exit_sel;
    } else {
        if (pressed & (0x01 | 0x08)) take = 0;
        else if (pressed & 0x02) take = 1;
    }
    if (take == 0) { menu_tap(0x80, 0x48); if (data_0209fc50 <= 1) g_vs_go = 1; }
    else if (take == 1) menu_tap(0x80, 0x78);
    pressed &= static_cast<uint16_t>(~(0x01 | 0x02 | 0x08 | 0x10 | 0x20 | 0x40 | 0x80));
}
extern "C" void sm64ds_vs_rematch(unsigned char *sel) {   // UpdateRematchPrompt: the pad, and player 1's answer for all
    g_rematch_up_at = g_frames;
    uint16_t &pressed = data_020a0e5a[func_0203da9c() * 2];
    if (sm64ds_touchless) {   // (one screen: the two buttons on the results hall -- Left / Right choose, A or Start
        //  takes the one picked, B moves to QUIT VS; on two screens the DS's own)
        if (pressed & (0x20 | 0x40)) { if (*sel != 0) func_02012790(0x96); *sel = 0; }
        else if (pressed & (0x10 | 0x80)) { if (*sel != 1) func_02012790(0x96); *sel = 1; }
        else if (pressed & 0x02) { if (*sel != 1) func_02012790(0x96); *sel = 1; }
        pressed = static_cast<uint16_t>(pressed & ~(0x02 | 0x10 | 0x20 | 0x40 | 0x80));
    }
    g_rematch_sel = *sel;
    if (g_rematch_force < 0) return;
    *sel = static_cast<unsigned char>(g_rematch_force);
    pressed = static_cast<uint16_t>(pressed | 0x08);   // (Start: confirms, in either mode's mask)
    g_rematch_force = -1;
}
// The results on one screen: no results board over the hall, no counts at their feet -- the host app
// draws each player's over their Yoshi (game_vs_score)
// ---- split screen as ONE game: the HUD per player (phase 4) -------------------------------------
// The game's VS HUD is player 1's; with a picture per player the host app draws each player's own --
// the time (shared), their stars and coins, their place -- and player 1's picture leaves out the game's
// top strip (TIME and the counters: their sprites above y 40; the banners -- GET THE STAR, the count, TIME
// UP -- stay). game_vs_time: the seconds left | 0x10000 time up.
static int g_vs_time = -1;
extern "C" void sm64ds_vs_timer(int t) {
    if (t != g_vs_time) if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr)
        std::fprintf(stderr, "vstime %llu: %d\n", (unsigned long long)g_frames, t);
    g_vs_time = t;
}
// The game's Sound option (0 Surround, 1 Headphones, 2 Stereo -- the title's wrench page on the DS), from the host's
// Audio menu: want (-1 none) set as that page sets it; the current one back (the wrench page, still on two
// screens, may change it -- the host follows)
extern "C" unsigned char data_0209d4b4;
extern "C" void SetSoundMode(int mode);
EXPORT("game_sound_mode") uint32_t game_sound_mode(int32_t want) {
    if (want >= 0 && want <= 2 && want != data_0209d4b4) SetSoundMode(want);
    return data_0209d4b4;
}
EXPORT("game_vs_time") uint32_t game_vs_time(void) {
    extern uint8_t data_0209f204;
    if (g_vs_time < 0) return 0xFFFFFFFFu;
    return static_cast<uint32_t>(g_vs_time) | (data_0209f204 ? 0x10000u : 0u);
}
// ---- VS stars: more spots, a fresh order every match, stars until TIME UP, a Super Star -----------------
// The DS has five spots a course, each a marker (STARBASE, 180) and a star (STAR, 178) with the same id (0-4); a
// list says which id is next (data_0209f344, one of six orders), a count steps it (data_0209f208). After the fifth
// star nothing more appears. With More star spots (game_vs_rules 1): the list counts 0,1,2,3,4,0,1... and as each
// turn comes up that id's marker and star are moved to the next spot of the course's pool (its five, plus the
// user's nine on Castle Grounds; downhill order on the slide), a star made afresh where the last one of that id was
// collected. Once the clock shows 5 (15 seconds left) the star that's up is the Super Star: worth 3, the last.
static int g_vs_rules = 1;
static bool g_battle;      // VS Battle Mode: the mode page's pick
static int g_battle_lives = 3;
static int g_battle_n;   // (the match's players -- the VS choice's count: the game keeps four player actors whatever)
static int g_battle_time;   // (the menu's Battle time: 0 by course, 1 two minutes, 2 three, 3 five, 4 none -- last one standing)
EXPORT("game_vs_rules") void game_vs_rules(uint32_t r) {
    g_vs_rules = static_cast<int>(r & 1);
    g_battle = (r >> 1) & 1;
    if (g_battle) g_battle_lives = std::clamp(static_cast<int>((r >> 4) & 0xF), 1, 9);
    g_battle_n = static_cast<int>((r >> 8) & 7);
    g_battle_time = static_cast<int>((r >> 11) & 7);
    battle_music_pick(!g_battle ? BattleMusic::Courses : (r >> 15) & 1 ? BattleMusic::Medley : (r >> 14) & 1 ? BattleMusic::Theme : BattleMusic::Courses);
}
// Battle by course: the time limit with three lives (seconds -- doubled), and the course's size for its ? blocks (0
// small: one more than the players; 1 medium, two more; 2 large, three more) and how often things drop from the sky
static int bt_course(int what) {
    extern int8_t gCurrentSublevel;
    struct C { int8_t sub; int16_t secs; int8_t size; };
    static const C kC[] = {{36, 240, 0},   // Bowser's arena
                           {3, 360, 0},    // the castle courtyard (6:00, longer)
                           {29, 240, 1},   // the slide (4:00, shorter)
                           {42, 360, 1},   // Battle Fort
                           {43, 420, 1},   // Sunshine Isles
                           {7, 420, 1},    // Whomp's Fortress
                           {51, 480, 2},   // Castle Grounds
                           {6, 480, 2},    // Bob-omb Battlefield
                           {13, 420, 1}};  // Hazy Maze Cave
    for (const C &c : kC) if (c.sub == gCurrentSublevel) return what == 0 ? c.secs : c.size;
    return what == 0 ? 360 : 1;
}
bool g_vs_versus_sounds;   // a VS match on one Mac (split screen): sounds at a player are theirs (sm64ds_sound_pos)

// vs_flow.h's views, forwarders and writable references
namespace rt {
const bool &g_battle = ::g_battle;
const int &g_vs_time = ::g_vs_time;
const int &g_battle_lives = ::g_battle_lives;
const int &g_battle_n = ::g_battle_n;
const int &g_battle_time = ::g_battle_time;
int bt_course(int what) { return ::bt_course(what); }
const bool &g_vs_versus_sounds = ::g_vs_versus_sounds;
const uint64_t &g_vs_course_at = ::g_vs_course_at;
const uint64_t &g_vs_solo_yes_until = ::g_vs_solo_yes_until;
const int (&kVsExtraLevels)[5] = ::kVsExtraLevels;
bool vs_extras_offered() { return ::vs_extras_offered(); }
int &g_vs_course = ::g_vs_course;
int &g_vs_extra = ::g_vs_extra;
const int &g_vs_rules = ::g_vs_rules;
int &g_vs_level_over = ::g_vs_level_over;
const bool &g_vs_local = ::g_vs_local;
bool &g_quit_from_rematch = ::g_quit_from_rematch;
namespace rw {
int &g_vs_time = ::g_vs_time;
}
}

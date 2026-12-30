// The adventure's maps as VS courses: which objects the map keeps, the entrance, the object overlays, the cavern's
// start and floor, the walls, and the course map's fills.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ntr/mmio.h"

#include "runtime.h"
#include "split_cam.h"   // (split_cam's views: rt/split_cam.cpp)
#include "vs_flow.h"   // (vs_flow's views and writable references: rt/vs_flow.cpp
#include "vs_course.h"
#include "vs_play.h"   // (vs_bomb_files, vs_level_over: rt/vs_play.cpp

// (declared as game_rt.cpp declares them)
struct OvlSlot { uint32_t id, start, size; };
using rt::g_frames;   // the runtime's clock, read-only here
using rt::g_battle; using rt::g_vs_time;   // VS's mode and clock (game_rt.cpp's, read-only here)
using rt::vs_bomb_files; using rt::vs_level_over; using rt::bt_cam_behind;   // (game_rt.cpp's, through rt::)

// ... and its VS mission: what the adventure puts there that VS leaves out -- NPCs, enemies, signs, warps,
// the race, 1-ups, red and secret coins, its own stars (VS's own are put in: vs_mission_stars)
extern "C" uint8_t gGameMode;
extern "C" int8_t gCurrentSublevel;
// ... the entrance it's entered by: the DS's VS courses' 0; an adventure map's own start (the courtyard's 0 is the arrival in
// the fountain, a sequence that never ends in VS: the match never began)
extern "C" int sm64ds_vs_entrance(void) {
    if (const char *e = std::getenv("SM64DS_VS_ENTRANCE")) return std::atoi(e);
    const int over = vs_level_over();
    return over == 3 ? 1 : 0;   // (the courtyard: 1, out of the castle door -- 1-4 all start, by the door)
}
// ... its object overlays (LoadOrUnloadObjectOverlays, rerun as the adventure's): VS keeps its own loaded for the session
// (the lobby's 100 and 102, from the title on) -- those not loaded twice (the game stops on an overlay over one loaded:
// the courtyard, entered from the title), and on the way out only the ones loaded here unloaded
extern "C" OvlSlot data_0209d3c4[12];
extern "C" void LoadOverlay(int id);
extern "C" void UnloadOverlay(int id);
extern "C" void overlay_restore_data(int32_t id);   // (overlay.cpp)
static int g_vs_ovl[16], g_vs_ovl_n;
static bool vs_ovl_loaded(int id) { for (const OvlSlot &r : data_0209d3c4) if (r.id == static_cast<uint32_t>(id)) return true; return false; }
extern "C" void sm64ds_vs_ovl_load(int id) {
    if (vs_level_over() == 36 && id != 102) sm64ds_vs_ovl_load(102);   // (Bowser's arena: its Bob-ombs' code, vs_bombs_step -- the DS's VS
                                                                       //  courses have it, for their item blocks; the arena hasn't)
    if (vs_ovl_loaded(id)) return;
    LoadOverlay(id);
    // (100 and 102, the lobby's, are VS's for the session: loaded here when the lobby hadn't, they stay -- unloaded with
    //  the course, the results' scene called into them and the game stopped: Hazy Maze Cave's TIME UP)
    if (id == 100 || id == 102) return;
    if (g_vs_ovl_n < 16) g_vs_ovl[g_vs_ovl_n++] = id;
}
extern "C" void sm64ds_vs_ovl_unload(int id) {
    vs_bomb_files(false);   // (the stage going: the arena's Bob-omb files let go with it, before its heap goes)
    for (int i = 0; i < g_vs_ovl_n; ++i)
        if (g_vs_ovl[i] == id) {
            UnloadOverlay(id);
            g_vs_ovl[i] = g_vs_ovl[--g_vs_ovl_n];
            // (the course's last: the hall's overlay 75 -- the results' scene -- its data as the cartridge has it again; the
            //  course's overlays over its RAM had mirrored theirs over it: Hazy Maze Cave stopped at TIME UP)
            if (g_vs_ovl_n == 0) overlay_restore_data(75);
            return;
        }
}
extern "C" int sm64ds_vs_mission(void) { return gGameMode == 1 && vs_level_over() >= 0 && gCurrentSublevel == vs_level_over() ? 1 : 0; }
extern "C" int sm64ds_vs_keep(unsigned id) {
    if (!sm64ds_vs_mission()) return 1;
    static const unsigned kOut[] = {206, 181, 200, 184, 188, 205, 347, 276, 289, 329, 178, 180, 189, 220, 299, 300, 41, 297,
                                    269};   // (the level's own caps: VS puts its own, vs_mission_stars)
    for (unsigned o : kOut) if (o == id) return 0;
    if (gCurrentSublevel == 3 && id == 349 && !std::getenv("SM64DS_VS_KEEP_EXITS")) return 0;
    if (gCurrentSublevel == 7) {   // Whomp's Fortress (its revolving plank stays, held still: sm64ds_vs_rotebar): Thwomps, Whomps, the Whomp King,
        // Piranha Plants, the Bullet Bill blaster, the star switch, blue coins and their switch, 1-up tags, the ? block
        static const unsigned kWhompOut[] = {161, 164, 165, 250, 253, 43, 12, 290, 10, 321, 20};
        for (unsigned o : kWhompOut) if (o == id) return 0;
    }   // the courtyard: its scene changes (the castle door's, the one under the bricks)
    if (gCurrentSublevel == 36 && (id == 279 || id == 280 || id == 278)) return 0;   // Bowser's arena: Bowser (his speech froze everyone), his fire, his tail
    if (gCurrentSublevel == 13) {   // Hazy Maze Cave (the big cavern and the gas maze): Scuttlebugs, Swoopers, Snufits, Monty
        // Moles, Mr. I, the flamethrowers, Dorrie, the rolling rocks, the work elevator (down to Dorrie's lake), the star and
        // cap switches, blue coins and their switch, 1-up tags, the scene changes
        // ... and its other lifts: the one along its track by the ceiling, the up-and-down ones (a lift still took
        // them away down the corridor)
        static const unsigned kCaveOut[] = {255, 237, 236, 310, 262, 318, 168, 221, 68, 31, 33, 12, 11, 10, 290, 322, 349};
        for (unsigned o : kCaveOut) if (o == id) return 0;
    }
    if (const char *e = std::getenv("SM64DS_VS_OUT"))   // (test runs: more ids left out, "15,286")
        for (const char *q = e; *q; ) { if (std::strtoul(q, nullptr, 10) == id) return 0; q = std::strchr(q, ','); if (!q) break; ++q; }
    return 1;
}
// Hazy Maze Cave as a VS course (the big cavern with the gas): the landing spot under the entrance (area 0),
// the big cavern (1) and the gas maze beside it (2) shown all match long, for every player's picture -- the game shows the
// room player 1 is in, so another player in the next room saw no walls round them; the doors on to the rest of the cave
// stay shut (sm64ds_vs_door_shut), only the two between the cavern and the maze open
extern "C" void ShowArea(int idx);
extern "C" unsigned char IsAreaShowing(int idx);
// Everyone starts on the cavern floor (the landing spot only joins it the long way round, and its ledge drops into the
// pits), and a fall below the gas maze's floor -- toward Dorrie's lake, not shown -- drops them back in, as off a course
// (in Battle the life lost, its own respawn place: bt_spot)
static const int32_t kCaveStart[4][3] = {{1500, 0, 3200}, {5000, 0, 6800}, {5000, 0, 3200}, {1500, 0, 6800}};
static void *g_cave_started;
static bool g_cave_snap[4];   // (a drop-in begun: its camera brought behind them once it has -- bt_cam_behind)
static void vs_cave_step() {
    if (!sm64ds_vs_mission() || gCurrentSublevel != 13) return;
    for (int a = 0; a <= 2; ++a) if (!IsAreaShowing(a)) ShowArea(a);
    extern void *gPlayers[];
    if (!gPlayers[0]) return;
    const bool start = g_cave_started != gPlayers[0] && g_vs_time >= 0;
    if (start) g_cave_started = gPlayers[0];
    for (int k = 0; k < 4; ++k) {
        uint8_t *p = static_cast<uint8_t *>(gPlayers[k]);
        if (!p) continue;
        uint16_t &flags = *reinterpret_cast<uint16_t *>(p + 0x6ce);   // (mStateFlags: 0x80 the VS drop-in after this step)
        if (g_cave_snap[k] && !(flags & 0x80)) { g_cave_snap[k] = false; bt_cam_behind(k, p); }
        const int32_t y = reinterpret_cast<const int32_t *>(p + 0x5c)[1];
        const bool fell = y < -(1300 << 12) && !(flags & 0x80);
        if (!(start && !g_battle) && !fell) continue;   // (Battle's start: its own spread, battle_step)
        const int32_t at[3] = {kCaveStart[k][0] << 12, kCaveStart[k][1] << 12, kCaveStart[k][2] << 12};
        std::memcpy(p + 0x53c, at, sizeof at);   // (mSpawnPos: dropped in over it)
        flags |= 0x80;
        if (!g_battle) g_cave_snap[k] = true;   // (Battle's: its own, battle_step)
        if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr)
            std::fprintf(stderr, "vscave %llu: player %d %s\n", (unsigned long long)g_frames, k + 1, fell ? "fell -- back in on the cavern floor" : "in on the cavern floor");
    }
}
extern "C" int sm64ds_vs_door_shut(const void *door) {
    if (!sm64ds_vs_mission() || gCurrentSublevel != 13 || !door) return 0;
    const int32_t *p = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(door) + 0x5c);
    const int x = p[0] >> 12, z = p[2] >> 12;
    const bool between = std::abs(z - 850) < 60 && (std::abs(x - 3727) < 60 || std::abs(x - 5772) < 60);   // (the cavern and the maze)
    return between ? 0 : 1;
}
// Whomp's Fortress's revolving plank in VS (the route to the fence: up the Thwomp ramp, over the falling bridge and
// the wooden plank to the right wall top, onto this plank to its pivot, then a big jump at the fence): held still where it
// starts, pointing at the right wall top. 1: don't turn it.
extern "C" int sm64ds_vs_rotebar(short *prev, short *now) {
    if (!sm64ds_vs_mission() || gCurrentSublevel != 7) return 0;
    static short *done;
    if (done != prev) { done = prev; *now = *prev; }   // (its start: pointing at the right wall top)
    return 1;
}
// ... and its holes made floors: the courtyard's grate under the bricks (Wario's to break) is a frame round an open square
// over a pit to y -600 -- a black hole with no way out. The first ground query of a VS match there
// (dBgW_Kc::DetectClsn) raises the pit's flat floor triangles in the stage's collision to the grate's height: a real
// floor, for every collision test. (SM64DS_FLOOR_TRACE: what it found)
struct KclTri { int32_t length; uint16_t pos, normal, e1, e2, e3, attr; };
struct KclFile { int32_t (*positions)[3]; int16_t (*normals)[3]; KclTri *tris; char *octree; int32_t prism; int32_t ox, oy, oz; uint32_t xm, ym, zm, shift, ys, zs; };
extern "C" int32_t sm64ds_vs_floor(void *kcl, int32_t x, int32_t y, int32_t z, int32_t clsnY) {
    static void *patched;
    if (kcl == patched || gCurrentSublevel != 3 || !sm64ds_vs_mission()) return clsnY;
    patched = kcl;
    KclFile *f = static_cast<KclFile *>(kcl);
    static const bool tr = std::getenv("SM64DS_FLOOR_TRACE") != nullptr;
    if (tr) std::fprintf(stderr, "kcl %p: origin %d %d %d masks %08x %08x %08x shift %u\n", kcl, f->ox / 64, f->oy / 64, f->oz / 64, f->xm, f->ym, f->zm, f->shift);
    // (positions in 1/64 of a Fix12i: game units * 64)
    const int count = static_cast<int>((f->octree - reinterpret_cast<char *>(f->tris)) / static_cast<int>(sizeof(KclTri)));   // (the octree follows the triangles)
    if (tr) std::fprintf(stderr, "kcl: %d triangles\n", count);
    // (the octree's leaf at a point: as DetectClsn walks it)
    auto leaf = [&](int ux, int uy, int uz, uint32_t **wordp, char **nodep) -> uint16_t * {
        const int32_t rx = ux * 64 - f->ox, ry = uy * 64 - f->oy, rz = uz * 64 - f->oz;
        const int32_t cx = rx >> 6, cy = ry >> 6, cz = rz >> 6;
        if (cx < 0 || cy < 0 || cz < 0) return nullptr;
        uint32_t sh = f->shift;
        uint32_t idx = (static_cast<uint32_t>(cz) >> sh) << f->zs | (static_cast<uint32_t>(cy) >> sh) << f->ys | (static_cast<uint32_t>(cx) >> sh);
        char *node = f->octree;
        uint32_t *wp = reinterpret_cast<uint32_t *>(node) + idx;
        int32_t word = static_cast<int32_t>(*wp);
        while (word >= 0) {
            node = node + word;
            --sh;
            wp = reinterpret_cast<uint32_t *>(node) + ((((static_cast<uint32_t>(cz) >> sh) & 1) << 2) | (((static_cast<uint32_t>(cy) >> sh) & 1) << 1) | ((static_cast<uint32_t>(cx) >> sh) & 1));
            word = static_cast<int32_t>(*wp);
        }
        *wordp = wp; *nodep = node;
        return reinterpret_cast<uint16_t *>(node + (word & 0x7fffffff));
    };
    // The pit (x 3150-3350, z -2800 to -2600): its floor triangles, flat at -600, and its walls; found, not assumed
    int floor_tris[4], nf = 0;
    uint16_t walls[8]; int nw = 0;
    for (int i = 1; i < count; ++i) {
        const KclTri &t = f->tris[i];
        const int32_t *v = f->positions[t.pos];
        const int16_t *nm = f->normals[t.normal];
        if (v[0] / 64 < 3140 || v[0] / 64 > 3360 || v[2] / 64 < -2810 || v[2] / 64 > -2590 || v[1] / 64 != -600) continue;
        if (nm[1] > 1000 && nf < 4) floor_tris[nf++] = i;
        else if (nm[1] == 0 && nw < 8) walls[nw++] = static_cast<uint16_t>(i);
    }
    if (nf != 2) { if (tr) std::fprintf(stderr, "kcl: pit floor not found (%d)\n", nf); return clsnY; }
    // the floor's own vertex at the grate's height (its corner shared with the walls: they stay where they are) --
    // the positions copied with one more on the end
    const int npos = static_cast<int>((reinterpret_cast<char *>(f->normals) - reinterpret_cast<char *>(f->positions)) / 12);
    static int32_t pos_copy[4096][3];
    if (npos + 1 > 4096) return clsnY;
    std::memcpy(pos_copy, f->positions, static_cast<size_t>(npos) * 12);
    const int32_t *v0 = f->positions[f->tris[floor_tris[0]].pos];
    pos_copy[npos][0] = v0[0]; pos_copy[npos][1] = -5 * 64; pos_copy[npos][2] = v0[2];
    f->positions = pos_copy;
    for (int k = 0; k < 2; ++k) f->tris[floor_tris[k]].pos = static_cast<uint16_t>(npos);
    // ... and listed where the grate is: in the octree's leaves over the opening at that height, the pit's walls (now
    // 5 units tall, nothing to meet) give their places to the floor
    int swapped = 0;
    for (int uy : {-40, 0, 60, 150})
        for (int ux = 3160; ux <= 3340; ux += 45)
            for (int uz = -2790; uz <= -2610; uz += 45) {
                uint32_t *wp; char *node;
                uint16_t *l = leaf(ux, uy, uz, &wp, &node);
                if (!l) continue;
                bool has[2] = {false, false};
                for (uint16_t *q = l + 1; *q; ++q) for (int k = 0; k < 2; ++k) has[k] |= *q == floor_tris[k];
                for (int k = 0; k < 2; ++k) {
                    if (has[k]) continue;
                    for (uint16_t *q = l + 1; *q; ++q) {
                        bool wall = false;
                        for (int w = 0; w < nw; ++w) wall |= *q == walls[w];
                        if (!wall) continue;
                        *q = static_cast<uint16_t>(floor_tris[k]); ++swapped; has[k] = true; break;
                    }
                }
            }
    if (tr) std::fprintf(stderr, "kcl: pit floor %d %d raised to -5 (vertex %d), %d leaf entries swapped\n", floor_tris[0], floor_tris[1], npos, swapped);
    (void)x; (void)y; (void)z;
    return clsnY;
}
// ... its walls: openings closed off (Bob-omb Battlefield's fence gap at the top of the stone tunnel, where
// the path goes up the hill). A wall a segment on the ground (x0, z0)-(x1, z1) with a floor height: a player near it
// on the play side (the left of the segment's direction, game units) can't cross -- held at its face
struct VsWall { float x0, z0, x1, z1, y; };
static const VsWall *vs_walls(int sub, int *n) {
    static const VsWall kBob[] = {{-2402, -5036, -2233, -4701, 980}};   // (the fence gap: the rail ends' play-side faces, where the fill is drawn)
    static const VsWall kCourtyard[] = {{300, 380, -300, 380, 0}};      // (the castle door, at z 450: held off it, so it never opens)
    // Whomp's Fortress (the cyan line): the left wall top's edge over the pit, x -1000, its flat top (2497) from the
    // tower wall to the ledge's point (z 2996) -- held off from the pit's side
    static const VsWall kWhomp[] = {{-1000, 2996, -1000, 1498, 2497}};
    if (sub == 7) { *n = 1; return kWhomp; }
    if (sub == 6) { *n = 1; return kBob; }
    if (sub == 3) { *n = 1; return kCourtyard; }
    *n = 0; return nullptr;
}
extern "C" void func_02035860(void *mesh, const void *pos);
static void vs_walls_step() {
    extern void *gPlayers[];
    if (!sm64ds_vs_mission()) return;
    {   // (the caps put in (vs_mission_stars) came after the map's cap manager first looked and found none -- its
        //  request byte 2, "no map caps", which it works out only while 0: asked again once there are caps; the
        //  DS's VS courses have theirs from the level's own load)
        extern uint8_t gCapIconCounts[4], gCapIconRequestFlags[];
        for (int c = 0; c < 3; ++c) if (gCapIconRequestFlags[c] == 2 && gCapIconCounts[c] > 0) gCapIconRequestFlags[c] = 0;
    }
    int n = 0;
    const VsWall *w = vs_walls(gCurrentSublevel, &n);
    for (int i = 0; i < n; ++i) {
        const float dx = w[i].x1 - w[i].x0, dz = w[i].z1 - w[i].z0, len = std::sqrt(dx * dx + dz * dz);
        const float ux = dx / len, uz = dz / len;
        for (int k = 0; k < 4; ++k) {
            uint8_t *pl = static_cast<uint8_t *>(gPlayers[k]);
            if (!pl) continue;
            int32_t *pp = reinterpret_cast<int32_t *>(pl + 0x5c);
            const float px = pp[0] / 4096.0f, py = pp[1] / 4096.0f, pz = pp[2] / 4096.0f;
            if (py < w[i].y - 150 || py > w[i].y + 500) continue;
            const float t = (px - w[i].x0) * ux + (pz - w[i].z0) * uz;
            if (t < -60 || t > len + 60) continue;
            const float side = ux * (pz - w[i].z0) - uz * (px - w[i].x0);   // (> 0: the play side)
            static const float kFace = 45;   // (the player's half width: held this far off the line)
            if (side >= kFace) continue;
            const float push = kFace - side;
            // (the play side's normal: (-uz, ux) turned so side grows -- side = ux*dz' - uz*dx', so along (-uz, ux))
            int32_t np[3] = {pp[0] + static_cast<int32_t>(-uz * push * 4096), pp[1], pp[2] + static_cast<int32_t>(ux * push * 4096)};
            pp[0] = np[0]; pp[2] = np[2];
            func_02035860(pl + 0x380, np);   // (its collision there too)
        }
    }
}
// ... and drawn closed too (fill the fence gap): the missing bars and bottom rail, in the level's own
// fence materials. ModelComponents::func_02044b30 (the hostfix) hands each material it applies here -- the stage's
// bars ("fence") and rail textures noted -- and the end of ModelComponents::Render draws the fill after the
// stage's model, on the camera's matrix (data_0209b3ec, view units = game units / 8), as daPicGate_c::DrawFlat does.
// Measured from the stage's own triangles (SM64DS_TRI_DUMP): the bars' plane runs mid-rail, u 320 texels per 1500
// units, v 16 at y 1050 to -48 at 1650; the rail 49 tall, its faces u 352 per 1500, v 20 at the foot to 12.
// Each course's fill: quads, each in a material of the stage's (by texture name), or none (a solid colour). The stage's
// model file is the one with the first quad's texture. Measured from the stage's own triangles (SM64DS_TRI_DUMP).
struct FillV { float x, y, z, u, v; };
struct FillQuad { const char *tex; FillV p[4]; uint16_t rgb555; };   // (tex null: untextured, the colour alone)
static const FillQuad kFillBob[] = {
    // the bars' plane runs mid-rail, u 320 texels per 1500 units, v 16 at y 1050 to -48 at 1650
    {"fence", {{-2379.5f, 1050, -5047, 324, 16}, {-2210.5f, 1050, -4712.5f, 404, 16}, {-2210.5f, 1650, -4712.5f, 404, -48}, {-2379.5f, 1650, -5047, 324, -48}}, 0x7fff},
    // the rail 49 tall, its faces u 352 per 1500, v 20 at the foot to 12 -- brown (ce844a) over the grey rock, as the stage's vertices
    {"rock_b", {{-2402, 1001, -5036, 384, 20}, {-2233, 1001, -4701, 472, 20}, {-2233, 1050, -4701, 472, 12}, {-2402, 1050, -5036, 384, 12}}, 25 | 16 << 5 | 9 << 10},
    {"rock_b", {{-2357, 1001, -5058, 384, 20}, {-2188, 1001, -4724, 472, 20}, {-2188, 1050, -4724, 472, 12}, {-2357, 1050, -5058, 384, 12}}, 25 | 16 << 5 | 9 << 10},
    {"rock_b", {{-2402, 1050, -5036, 32, 12}, {-2233, 1050, -4701, -56, 12}, {-2188, 1050, -4724, -56, 20}, {-2357, 1050, -5058, 32, 20}}, 25 | 16 << 5 | 9 << 10},
};
// the courtyard's grate (replace the texture with the full grate texture too rather than one with a hole): its
// opening (x 3150-3350, z -2800 to -2600, where the floor is raised: sm64ds_vs_floor) gone dark, the rusty rim round it
// under that, and the grate's bars across it, on the outer grate's own mapping (u -17 at x 3100 to 49 at 3400, v -16 at
// z -2850 to 50 at -2550: 0.22 a unit), its tint (a5b5d6) -- a little above the stage's -5, over its rim
static const FillQuad kFillCourtyard[] = {
    {nullptr, {{3150, -4.6f, -2800, 0, 0}, {3350, -4.6f, -2800, 0, 0}, {3350, -4.6f, -2600, 0, 0}, {3150, -4.6f, -2600, 0, 0}}, 0},
    {"mg_net", {{3150, -4.2f, -2800, -6, -5}, {3350, -4.2f, -2800, 38, -5}, {3350, -4.2f, -2600, 38, 39}, {3150, -4.2f, -2600, -6, 39}}, 20 | 22 << 5 | 26 << 10},
};
// Whomp's Fortress: the course's own walkway fence (use the fence textures that already exist in that course) --
// the chain-link mesh bk_ami01, 80 tall from the floor, its lattice mapped on the diagonal (u +0.16, v -0.16 a unit along
// it; -16, -16 up its height), with the ami_tesuri handrail strip on top (6 tall, u 0.16 a unit, v 8 to 0 upward), as it
// runs along the left tier and ends at (-1500, 1500) -- here level along the left wall top's whole edge, x -1003, from the
// tower wall (z 1498) to the ledge's point (z 2996). It marks the line; the wall (vs_walls) does the holding.
static const FillQuad kFillWhomp[] = {
    {"bk_ami01", {{-1003, 2499, 1498, 0, 0}, {-1003, 2499, 2996, 239.7f, -239.7f}, {-1003, 2579, 2996, 223.7f, -255.7f}, {-1003, 2579, 1498, -16, -16}}, 0x7fff},
    {"ami_tesuri", {{-1003, 2579, 1498, 0, 8}, {-1003, 2579, 2996, 239.7f, 8}, {-1003, 2585, 2996, 239.7f, 0}, {-1003, 2585, 1498, 0, 0}}, 0x7fff},
};
static const FillQuad *vs_fill_quads(int sub, int *n) {
    if (sub == 7) { *n = static_cast<int>(sizeof kFillWhomp / sizeof kFillWhomp[0]); return kFillWhomp; }
    if (sub == 6) { *n = static_cast<int>(sizeof kFillBob / sizeof kFillBob[0]); return kFillBob; }
    if (sub == 3) { *n = static_cast<int>(sizeof kFillCourtyard / sizeof kFillCourtyard[0]); return kFillCourtyard; }
    *n = 0; return nullptr;
}
static const void *g_fill_file;      // the stage's model file
static const char *g_fill_name[4];   // the materials noted: TEXIMAGE_PARAM, TEXPLTT_BASE, POLYGON_ATTR, DIF_AMB, SPE_EMI
static uint32_t g_fill_mat[4][5];
static int g_fill_sub = -1;
extern "C" void sm64ds_vs_fill_mat(const void *file, const char *name, const uint32_t *st) {
    if (!name || !sm64ds_vs_mission()) return;
    static const bool trace = std::getenv("SM64DS_FILL_TRACE") != nullptr;
    if (trace) { static int n; if (n < 400) { ++n; std::fprintf(stderr, "fillmat %p %s tex %08x pal %08x attr %08x dif %08x\n", file, name, st[0], st[1], st[2], st[3]); } }
    int nq = 0;
    const FillQuad *q = vs_fill_quads(gCurrentSublevel, &nq);
    if (!q) return;
    if (g_fill_sub != gCurrentSublevel) { g_fill_sub = gCurrentSublevel; g_fill_file = nullptr; for (auto &nm : g_fill_name) nm = nullptr; }
    const char *first = nullptr;
    for (int i = 0; i < nq && !first; ++i) first = q[i].tex;
    if (first && !std::strcmp(name, first)) g_fill_file = file;
    if (file != g_fill_file && !(first && !std::strcmp(name, first))) return;
    for (int i = 0; i < nq; ++i) {
        if (!q[i].tex || std::strcmp(name, q[i].tex)) continue;
        for (int k = 0; k < 4; ++k)
            if (!g_fill_name[k] || !std::strcmp(g_fill_name[k], name)) { g_fill_name[k] = q[i].tex; std::memcpy(g_fill_mat[k], st, sizeof g_fill_mat[k]); break; }
        return;
    }
}
extern "C" int32_t data_0209b3ec[12];   // the camera's matrix (Matrix4x3)
static inline void fill_reg(uint32_t a, uint32_t v) { NTR_MMIO(uint32_t, a) = v; }
extern "C" void sm64ds_vs_fill_draw(const void *file) {
    if (!file || file != g_fill_file || g_fill_sub != gCurrentSublevel || !sm64ds_vs_mission() || std::getenv("SM64DS_NO_FILL")) return;
    int nq = 0;
    const FillQuad *q = vs_fill_quads(gCurrentSublevel, &nq);
    if (!q) return;
    fill_reg(0x04000440, 2);   // MTX_MODE: position & vector
    for (int i = 0; i < nq; ++i) {
        const uint32_t *m = nullptr;
        if (q[i].tex) {
            for (int k = 0; k < 4; ++k) if (g_fill_name[k] && !std::strcmp(g_fill_name[k], q[i].tex)) m = g_fill_mat[k];
            if (!m) continue;   // (its material not seen yet)
        }
        const FillV &o = q[i].p[0];   // (each quad on its own first corner: the offsets in VTX_16's range)
        fill_reg(0x04000444, 0);   // MTX_PUSH
        for (int k = 0; k < 12; ++k) fill_reg(0x0400045c, static_cast<uint32_t>(data_0209b3ec[k]));   // MTX_LOAD_4x3
        fill_reg(0x04000470, static_cast<uint32_t>(static_cast<int32_t>(o.x * 512)));   // MTX_TRANS (view units, fx32)
        fill_reg(0x04000470, static_cast<uint32_t>(static_cast<int32_t>(o.y * 512)));
        fill_reg(0x04000470, static_cast<uint32_t>(static_cast<int32_t>(o.z * 512)));
        for (int k = 0; k < 3; ++k) fill_reg(0x0400046c, 0x20000);   // MTX_SCALE 32: a vertex unit 16 to the game unit
        if (m) {
            fill_reg(0x040004a4, m[2]); fill_reg(0x040004c0, m[3]); fill_reg(0x040004c4, m[4]);
            fill_reg(0x040004ac, m[1]); fill_reg(0x040004a8, m[0]);
        } else {
            fill_reg(0x040004a4, 0x001f00c0u);   // POLYGON_ATTR: opaque, both sides, no lights
            fill_reg(0x040004a8, 0);             // TEXIMAGE_PARAM: none
        }
        fill_reg(0x04000480, q[i].rgb555);   // COLOR: as the stage's own vertices
        fill_reg(0x04000500, 1);   // BEGIN quads
        for (int c = 0; c < 4; ++c) {
            const FillV &p = q[i].p[c];
            fill_reg(0x04000488, static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(std::lround(p.u * 16)))) |
                                     static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(std::lround(p.v * 16)))) << 16);
            const int16_t x = static_cast<int16_t>(std::lround((p.x - o.x) * 16)), y = static_cast<int16_t>(std::lround((p.y - o.y) * 16)),
                          z = static_cast<int16_t>(std::lround((p.z - o.z) * 16));
            fill_reg(0x0400048c, static_cast<uint32_t>(static_cast<uint16_t>(x)) | static_cast<uint32_t>(static_cast<uint16_t>(y)) << 16);
            fill_reg(0x0400048c, static_cast<uint16_t>(z));
        }
        fill_reg(0x04000504, 0);   // END
        fill_reg(0x04000448, 1);   // MTX_POP
    }
}

// vs_course.h's names for core, bound to the statics above
namespace rt {
void vs_cave_step() { ::vs_cave_step(); }
void vs_walls_step() { ::vs_walls_step(); }
}

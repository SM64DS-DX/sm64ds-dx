// Actor probe: one real actor (daKrb_c, the Goomba) through the game's own
// actor system on an Itanium-ABI host -- dActor_c::Spawn, the process lists'
// create / execute / draw passes (func_02044120), and its Behavior moving it.
#include <cstdio>
#include <cstring>
#include <cstdlib>

#include "dActor_c.h"
#include "SpawnInfo.h"
#include "daKrb_c.h"
#include "dBase_c.h"
#include "dBgW_Kc.h"
#include "dClipper.h"

#include "ntr/gx.h"
#include "ntr/mmio.h"

extern "C" {
void *_ZN5mHeap6Heap_t13SetupRootHeapEv(void);
void *_ZN7dBgW_KcC1Ev(void *self);
struct SharedFilePtrC { u16 fileID; u8 numRefs; void *filePtr; };
SharedFilePtrC *_ZN13SharedFilePtr9ConstructEj(SharedFilePtrC *self, u32 ov0FileID);
extern Matrix4x3 data_0209b3ec;
extern SpawnInfo<daKrb_c> g_profile_KURIBO;
extern char g_profile_BOMBHEI[], g_profile_COIN[], g_profile_RED_COIN[], g_profile_SECRET_COIN[];
}
extern char g_profile_RED_BOMBHEI[];
extern "C" {
void func_02044120(void);            // one frame: every process list in turn
}
extern void **data_020a4bb8;
extern "C" dClipper data_0209f43c;   // the camera's frustum clipper         // actor id -> SpawnInfo (func_0201a054 installs it)
extern u8 gNumPlayers;
extern void *gPlayers[4];

static void *g_actor_table[400];

// The Goomba's placement comes from the level data at run time
// (port/viewer/tools/level_objects.py --tsv build/viewer/bob_objects.tsv):
// ROM-derived numbers stay out of git.
static int GOOMBA_X = 0, GOOMBA_Y = 0, GOOMBA_Z = 0;
// PROBE_ACTOR / PROBE_PARAM pick another hosted actor (default: the Goomba,
// actor 200, BoB's usual param 0xffff); it spawns at the Goomba's placement.
static u32 getenv_actor() { const char *v = getenv("PROBE_ACTOR"); return v ? (u32)atoi(v) : 200; }
static u32 getenv_param() { const char *v = getenv("PROBE_PARAM"); return v ? (u32)strtoul(v, 0, 0) : 0xffff; }
static bool load_goomba_placement() {
    FILE *f = std::fopen(PORT_REPO_ROOT "/build/viewer/bob_objects.tsv", "r");
    if (!f) return false;
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
        int area, star, cat, obj, actor, x, y, z;
        char name[128];
        if (std::sscanf(line, "%d\t%d\t%d\t%d\t%d\t%127s\t%d\t%d\t%d", &area, &star, &cat, &obj, &actor,
                        name, &x, &y, &z) == 9 && actor == 200) {
            GOOMBA_X = x; GOOMBA_Y = y; GOOMBA_Z = z;
            std::fclose(f);
            return true;
        }
    }
    std::fclose(f);
    return false;
}

// The viewer's scene: the root process actors spawn under (the game's stage
// scene, dScStage_c, plays this part). It accepts every lifecycle call.
struct ViewerScene : dBase_c {
    s32 InitResources() override { return 1; }
    s32 Behavior() override { return 1; }
    s32 Render() override { return 1; }
    s32 CleanupResources() override { return 1; }
};
static ViewerScene *ViewerScene_classInit() { return new ViewerScene(); }
static SpawnInfo<ViewerScene> g_profile_VIEWER_SCENE = {
    ViewerScene_classInit, 0, 0, 0, 0, 0, 0x7fffffff, 0x7fffffff,
};
constexpr u32 ACTOR_VIEWER_SCENE = 390;   // the table's last id; no ROM actor uses it
extern "C" fBase_c *gCurrentScene;

int main() {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (!load_goomba_placement()) {
        std::fprintf(stderr, "actor_probe: run port/viewer/tools/level_objects.py --tsv build/viewer/bob_objects.tsv\n");
        return 2;
    }
    if (!ntr::io_init()) return 2;
    if (!_ZN5mHeap6Heap_t13SetupRootHeapEv()) return 2;
    // camera: looking down -Z at the Goomba from 60 drawn units away (actors
    // draw at mPos >> 3), and the clipper set up as the game camera does it
    std::memset(&data_0209b3ec, 0, sizeof data_0209b3ec);
    int *cam = (int *)&data_0209b3ec;
    cam[0] = cam[4] = cam[8] = 0x1000;
    cam[9] = -(GOOMBA_X << 12) / 8;
    cam[10] = -(GOOMBA_Y << 12) / 8;
    cam[11] = -(GOOMBA_Z << 12) / 8 - (60 << 12);
    data_0209f43c.Func_020156DC(0x1555, 0x1555, 0x1000, 0x1388000);   // 4:3, ~30 deg half-FOV

    data_020a4bb8 = g_actor_table;
    g_actor_table[200] = &g_profile_KURIBO;   // ACTOR_KURIBO
    g_actor_table[206] = g_profile_BOMBHEI;
    g_actor_table[181] = g_profile_RED_BOMBHEI;
    g_actor_table[288] = g_profile_COIN;
    g_actor_table[289] = g_profile_RED_COIN;
    g_actor_table[329] = g_profile_SECRET_COIN;
    g_actor_table[ACTOR_VIEWER_SCENE] = &g_profile_VIEWER_SCENE;
    gCurrentScene = (fBase_c *)fBase_c::createRoot(ACTOR_VIEWER_SCENE, 0, 0);
    std::printf("scene %p\n", (void *)gCurrentScene);

    // a stand-in player far away: actors read gPlayers without null checks
    static char fake_player[0x800] __attribute__((aligned(8)));
    gPlayers[0] = fake_player;
    gNumPlayers = 1;
    // stand it 1500 units from the Goomba: inside the actor's farDistance
    // (4096), so it stays awake, but not on top of it
    ((dActor_c *)fake_player)->mPos = Vector3((GOOMBA_X + 1500) << 12, GOOMBA_Y << 12, GOOMBA_Z << 12);

    // the stage's collision, registered the way the stage scene does it
    static SharedFilePtrC kcl_ptr;
    _ZN13SharedFilePtr9ConstructEj(&kcl_ptr, 1763);           // bombhei_map.kcl
    alignas(8) static char kcl_storage[0x60];
    dBgW_Kc *stage = (dBgW_Kc *)kcl_storage;
    _ZN7dBgW_KcC1Ev(kcl_storage);
    char *kcl = dBgW_Kc::LoadFile(*(SharedFilePtr *)&kcl_ptr);
    alignas(8) static char clps_storage[0x100];
    stage->dBgW_Kc::SetFile((KCL_File *)kcl, *(CLPS_Block *)clps_storage);
    std::printf("stage collision enabled: %d\n", stage->Enable(nullptr));

    const Vector3 pos(GOOMBA_X << 12, GOOMBA_Y << 12, GOOMBA_Z << 12);   // its level placement
    const u32 probe_actor = getenv_actor();
    const u32 probe_param = getenv_param();
    dActor_c *goomba = dActor_c::Spawn(probe_actor, probe_param, pos, nullptr, 0, 0);
    std::printf("spawned goomba %p\n", (void *)goomba);
    if (!goomba) return 1;

    for (int f = 0; f < 60; ++f) {
        ntr::gx_reset();
        func_02044120();
        if (f % 10 == 0) {
            size_t tris = 0;
            ntr::gx_polygons(tris);
            std::printf("frame %2d: flags %08x pos (%.2f, %.2f, %.2f) tris %zu\n", f, (unsigned)goomba->mFlags, goomba->mPos.x / 4096.0,
                        goomba->mPos.y / 4096.0, goomba->mPos.z / 4096.0, tris);
        }
    }
    return 0;
}

// Viewer guest: the game's own model, animation and collision code, built as a
// wasm32 reactor module that a native host drives one frame at a time.
//
// The host (port/viewer/host) owns the window, the camera and the GPU. Each
// frame it writes a ViewerInput into this module's memory, calls viewer_frame,
// and reads back a flat triangle list in EYE space -- the GX layer's output
// before the DS projection -- plus any textures decoded since the last frame.
// Everything between those two points is decomp code: SharedFilePtr loading,
// dExtSimpleModel_c / dExtAnmModel_c rendering, dExtFrameCtrl_c animation and the
// dBgW_Kc octree raycast that puts Mario on the ground.
//
// Layouts below are the host contract (port/viewer/host/guest_abi.h mirrors
// them): fixed-width fields only, so wasm32 and the 64-bit host agree.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "dExtSimpleModel_c.h"
#include "dExtFrameCtrl_c.h"
#include "dExtAnmModel_c.h"
#include "dBgW_Kc.h"
#include "dActor_c.h"
#include "dBase_c.h"
#include "dClipper.h"
#include "SpawnInfo.h"
#include "daKrb_c.h"
#include "daPly_c.h"
#include "dCcAc_c.h"
#include "dBgCh_Actr.h"
#include "dBgCh_Lin.h"
#include "fListNode.h"
#include <new>
#include "../../hal/hal_player.h"

#include "ntr/gx.h"
#include "ntr/mmio.h"

#define EXPORT(name) extern "C" __attribute__((export_name(name)))

extern "C" {
/* wasm's C++ ABI returns `this` from constructors */
void *_ZN17dExtSimpleModel_cC1Ev(void *self);
void *_ZN14dExtAnmModel_cC1Ev(void *self);
void *_ZN7dBgW_KcC1Ev(void *self);
struct SharedFilePtrC { u16 fileID; u8 numRefs; void *filePtr; };
SharedFilePtrC *_ZN13SharedFilePtr9ConstructEj(SharedFilePtrC *self, u32 ov0FileID);
void *_ZN5mHeap6Heap_t13SetupRootHeapEv(void);
extern Matrix4x3 data_0209b3ec;   /* the camera the render walk composes */
void MTX_Concat43(const Matrix4x3 *a, const Matrix4x3 *b, Matrix4x3 *dst);
u16 hal_fs_register_archive_member(const char *archive, const char *member);   /* hal/fs.cpp */
void func_02044120(void);                 /* one frame of the actor system: every process list */
extern fBase_c *gCurrentScene;
extern dClipper data_0209f43c;            /* the camera's frustum clipper */
extern SpawnInfo<daKrb_c> g_profile_KURIBO;
/* the other hosted profiles, by address only */
extern char g_profile_BOMBHEI[], g_profile_COIN[], g_profile_RED_COIN[], g_profile_SECRET_COIN[];
}
extern char g_profile_RED_BOMBHEI[];   /* C++ linkage in d_a_red_bombhei.cpp */
extern void **data_020a4bb8;              /* actor id -> SpawnInfo (func_0201a054 installs it) */
extern "C" SharedFilePtrC *data_ov002_020ff028[3];   /* the cap models enemies wear (dCapEnemy_c) */
extern "C" SharedFilePtrC *data_ov002_020ff060[3], *data_ov002_020ff06c[3];   /* coin models: yellow, red, blue */
extern u8 gNumPlayers;
extern void *gPlayers[4];

// ---- host contract -------------------------------------------------------
struct ViewerInput {
    int32_t camera[12];        // Matrix4x3, fx12, row-vector (NitroSDK MtxFx43)
    int32_t mario_pos[3];      // world, fx12
    int32_t mario_rot_y;       // DS angle units (0x10000 = full turn)
    float light_eye[3];        // unit vector TOWARD the sun, eye space
    int32_t advance_anim;      // 0 pauses the animation
    int32_t anim;              // player assets only: 0 wait, 1 walk, 2 run
    int32_t clip_aspect;       // fx12 width/height, for the actors' frustum clipper
    int32_t clip_fov;          // DS angle units, HALF the vertical field of view
    int32_t mario_air;         // 1 while jumping or falling: render at mario_pos[1], not the ground
    int32_t mario_vy;          // fx12 GAMEPLAY units/frame, up positive (stomps need it < 0)
    int32_t mario_hspeed;      // fx12 gameplay units/frame
    float alpha;               // viewer_draw: 0..1 of the way from the previous tick to the last
};

struct ViewerVertex { float ex, ey, ez, u, v; uint32_t color; };   // 24 bytes
struct ViewerTri {
    ViewerVertex v[3];
    uint32_t tex;              // 0 = untextured, else viewer texture id
    uint32_t teximage;         // TEXIMAGE_PARAM (repeat/flip bits 16..19)
    uint32_t polyattr;         // POLYGON_ATTR (alpha bits 16..20)
    uint32_t object;           // 0 = stage, 1 = Mario
};                             // 88 bytes

struct ViewerFrame {
    uint32_t tri_count;
    uint32_t tris;             // guest pointer to ViewerTri[tri_count]
    uint32_t tex_count;        // textures registered so far (ids 1..tex_count)
    int32_t mario_ground_y;    // fx12, what the raycast found under Mario
    uint32_t mario_on_ground;
    // what the actors did to Mario (hal_player.h), and the contact pass's push
    int32_t coins, red_coins, health, invuln;
    int32_t bounce;            // fx12 gameplay units/frame upward, 0 if no stomp this frame
    int32_t hurt;              // 1 on the frame a hit landed
    int32_t hurt_dir[2];       // fx12 unit x/z, away from what hit him
    int32_t hurt_speed;        // fx12 gameplay units/frame
    int32_t push[2];           // fx12 gameplay units: the cylinder pass's pushback x/z
    int32_t mario_xz[2];       // fx12 drawn: where the level's walls let him go
    uint32_t mario_wall;       // 1 while a wall is holding him back
    int32_t floor_normal[3];   // fx12 unit normal of the floor under him (0,1,0 if none)
    int32_t floor_class;       // its CLPS floor class, 0..5: how slippery (daPly_c::mFloorClass)
};

struct ViewerTexture { uint32_t width, height, rgba; };   // rgba: 0xAARRGGBB words

// ---- state ---------------------------------------------------------------
namespace {

ViewerInput g_in;
ViewerFrame g_frame;
std::vector<ViewerTri> g_tris;

struct Tex { uint32_t w, h; std::vector<uint32_t> rgba; ViewerTexture desc; };
std::unordered_map<uint64_t, uint32_t> g_tex_ids;   // GX tex_key -> id
std::vector<Tex> g_texes;                            // id - 1

alignas(8) char g_stage_storage[0x50];
alignas(8) char g_mario_storage[0x70];
alignas(8) char g_kcl_storage[0x60];
alignas(8) char g_head_storage[0x50];
dExtSimpleModel_c *g_stage;
dExtAnmModel_c *g_mario;
dExtSimpleModel_c *g_head;             // the player's separate head, at bone face_1
void *g_anims[3];                      // wait / walk / run (player assets)
int g_anim_now = -1;
dBgW_Kc *g_kcl;
bool g_have_kcl;

void ident_fx(void *m) {
    std::memset(m, 0, 48);
    ((int *)m)[0] = ((int *)m)[4] = ((int *)m)[8] = 0x1000;
}

void reset_scene() {
    ntr::gx_reset();
    NTR_MMIO(uint32_t, 0x04000440) = 0;          // MTX_MODE proj
    NTR_MMIO(uint32_t, 0x04000454) = 0;          // MTX_IDENTITY
    NTR_MMIO(uint32_t, 0x04000440) = 1;          // MTX_MODE pos
    NTR_MMIO(uint32_t, 0x04000454) = 0;
    NTR_MMIO(uint32_t, 0x04000580) = 0u | (0u << 8) | (255u << 16) | (191u << 24);
    // The sun lights Mario the same way the host's ray tracer shadows him.
    ntr::gx_set_light(0, -g_in.light_eye[0], -g_in.light_eye[1], -g_in.light_eye[2], 0x7FFF);
    ntr::gx_enable_lights(0x1);
}

void *load(u32 handle, SharedFilePtrC &ptr) {
    _ZN13SharedFilePtr9ConstructEj(&ptr, handle);
    return &ptr;
}

// An archive member (arc0.narc holds the player's real model and animations):
// a SharedFilePtr whose file ID hal/fs.cpp maps to the unpacked member.
void *load_member(const char *archive, const char *member, SharedFilePtrC &ptr) {
    // archive "" resolves a plain NitroFS path to its catalog id
    ptr.fileID = hal_fs_register_archive_member(archive, member);
    ptr.numRefs = 0;
    ptr.filePtr = nullptr;
    return &ptr;
}

// ---- level objects -------------------------------------------------------
// The actor framework is not hosted, so placed objects are posed, not run: one
// model instance per object TYPE (shared animation state, as SharedFilePtr
// already shares the file) drawn once per placement through the game's own
// render walk. port/viewer/tools/level_objects.py supplies types and placements.
struct ObjType {
    alignas(8) char storage[0x70];
    dExtSimpleModel_c *model = nullptr;   // also the dExtAnmModel_c when animated
    bool animated = false;
    SharedFilePtrC model_ptr{}, anim_ptr{};
};
struct ObjInstance { uint32_t type; int32_t x, y, z, rot_y; uint32_t flags; };
std::vector<ObjType *> g_types;
std::vector<ObjInstance> g_objects;
char g_scratch[1024];
uint32_t g_tick;

// "archive:member" or a plain NitroFS path, as level_objects.py writes them.
void *load_spec(const char *spec, SharedFilePtrC &ptr) {
    const char *colon = std::strchr(spec, ':');
    if (!colon) return load_member("", spec, ptr);
    char archive[32] = {};
    std::memcpy(archive, spec, std::min<size_t>(sizeof archive - 1, (size_t)(colon - spec)));
    return load_member(archive, colon + 1, ptr);
}

void set_yaw_matrix(int32_t *m, int32_t rot_y, int32_t x, int32_t y, int32_t z) {
    const double a = rot_y * (2.0 * 3.14159265358979 / 65536.0);
    const int32_t c = (int32_t)std::lround(std::cos(a) * 4096.0);
    const int32_t s = (int32_t)std::lround(std::sin(a) * 4096.0);
    m[0] = c; m[1] = 0;      m[2] = -s;
    m[3] = 0; m[4] = 0x1000; m[5] = 0;
    m[6] = s; m[7] = 0;      m[8] = c;
    m[9] = x; m[10] = y;     m[11] = z;
}

// ---- the actor system ----------------------------------------------------------
// Hosted actors run their own decompiled code: dActor_c::Spawn, then the
// process lists' create / execute / draw passes every frame (func_02044120).
// Hosted = the actor's class and link closure are in port/slice_actors.txt.
void *g_actor_table[400];

// The root process actors spawn under -- dScStage_c's part in the game.
struct ViewerScene : dBase_c {
    s32 InitResources() override { return 1; }
    s32 Behavior() override { return 1; }
    s32 Render() override { return 1; }
    s32 CleanupResources() override { return 1; }
};
ViewerScene *ViewerScene_classInit() { return new ViewerScene(); }
SpawnInfo<ViewerScene> g_profile_VIEWER_SCENE = {
    ViewerScene_classInit, 0, 0, 0, 0, 0, 0x7fffffff, 0x7fffffff,
};
constexpr u32 ACTOR_VIEWER_SCENE = 390;   // the table's last id; no ROM actor uses it

// Mario, as the actors see him. They find the player by unique ID through the
// actor list (dActor_c::FindWithID on a dCc_c hit's otherOwner), check
// actorID == PLAYER, and read daPly_c fields: mPos, mVertSpeed, mIsAirborne,
// mIsMetal... The player class is not hosted, so this is a real actor of
// daPly_c's size (zeroed fields: no power-ups) at Mario's position, carrying the
// player's body cylinder exactly as daPly_c::func_ov002_020e63a4 sets it up:
// radius 40, height 150, PLAYER|BODY, hit by everything a player can be.
// What its hits make the actors do comes back through the daPly_c entry points
// (hal/actor_stubs.cpp -> hal_player).
constexpr u32 ACTOR_PLAYER = 0xbf;
struct ViewerPlayer : dActor_c {
    char fields[sizeof(daPly_c) - sizeof(dActor_c)];   // daPly_c's, past the actor base
    dCcAc_c body;
    // The player's mesh collider, as daPly_c sets up mMeshClsn: a 50-unit
    // sphere 50 above his feet. Here it does walls only (faces at or below the
    // floor band, normal Y <= 0x600, dBgW_Kc::ClassifyNormalY) and leaves Y to
    // the ground ray the viewer already casts.
    dBgCh_Actr walls;
    bool walls_ready = false;
    ViewerPlayer() { std::memset(fields, 0, sizeof fields); }
    s32 InitResources() override {
        body.Init(this, 0x28000, 0x96000, 0x400008, 0x4f3ffe0);
        return 1;
    }
    void init_walls() {
        walls.Init(this, 0x32000, 0x32000, &mPrevAngle, &mAngle);
        walls.mMaxNormalY = 0x600;
        walls.SetNoUpdatePosYFlag();
        walls_ready = true;
    }
    // Move from where he stood to `want` (gameplay fx12) and return where the
    // walls let him get to.
    Vector3 move_to(const Vector3 &want, bool *blocked) {
        if (!walls_ready) { mPos = want; *blocked = false; return want; }
        mPrevPos = mPos;
        mPos = want;
        walls.UpdateDiscreteNoLava();
        *blocked = walls.IsOnWall() != 0;
        return mPos;
    }
    // re-enter the cylinder list each frame, as every collider does
    s32 Behavior() override { body.Clear(); body.Update(); return 1; }
    s32 Render() override { return 1; }       // the viewer draws Mario itself
    s32 CleanupResources() override { return 1; }
    daPly_c *ply() { return static_cast<daPly_c *>(static_cast<dActor_c *>(this)); }
};
ViewerPlayer *ViewerPlayer_classInit() { return new ViewerPlayer(); }
SpawnInfo<ViewerPlayer> g_profile_VIEWER_PLAYER = {
    ViewerPlayer_classInit, 0, 0, 0, 0, 0, 0x7fffffff, 0x7fffffff,
};
ViewerPlayer *g_player;
uint32_t g_actors_spawned;

constexpr int FACE_BONE = 15;
constexpr int32_t KCL_SCALE = 8;   // gameplay (collision) units per drawn unit   // mario_model.bmd: ... wrist_r1, face_1

uint32_t texture_id(const ntr::GxTriangle &t) {
    if (!t.tex || !t.tex_key) return 0;
    auto it = g_tex_ids.find(t.tex_key);
    if (it != g_tex_ids.end()) return it->second;
    Tex tex;
    tex.w = (uint32_t)t.tw;
    tex.h = (uint32_t)t.th;
    tex.rgba.assign(t.tex, t.tex + (size_t)t.tw * t.th);   // the GX cache resets per frame
    g_texes.push_back(std::move(tex));
    const uint32_t id = (uint32_t)g_texes.size();
    g_tex_ids.emplace(t.tex_key, id);
    return id;
}

void collect(uint32_t object, size_t from) {
    size_t n = 0;
    const ntr::GxTriangle *t = ntr::gx_polygons(n);
    for (size_t i = from; i < n; ++i) {
        ViewerTri out;
        const uint32_t id = texture_id(t[i]);
        const float iu = t[i].tw ? 1.0f / (float)t[i].tw : 0.0f;
        const float iv = t[i].th ? 1.0f / (float)t[i].th : 0.0f;
        for (int k = 0; k < 3; ++k) {
            const ntr::GxVertex &v = t[i].v[k];
            out.v[k] = {v.ex, v.ey, v.ez, v.u * iu, v.v * iv, v.color};
        }
        out.tex = id;
        out.teximage = t[i].teximage;
        out.polyattr = t[i].polyattr;
        out.object = object;
        g_tris.push_back(out);
    }
}

// The game's line raycast, straight down through the stage's KCL: dBgCh_Lin,
// the class the actors' mesh colliders use. Also hands back the floor face's
// normal (fx12, as SurfaceInfo::CopyNormalTo rescales it), which is what the
// player's slope rules read.
bool ground_below(int32_t x, int32_t y_top, int32_t z, int32_t *y_out, Vector3 *normal = nullptr,
                  int *floor_class = nullptr) {
    if (!g_have_kcl) return false;
    alignas(8) static char storage[sizeof(dBgCh_Lin)];
    static dBgCh_Lin *line = new (storage) dBgCh_Lin();   // ctor: detect ordinary surfaces
    line->SetObjAndLine(Vector3(x, y_top, z), Vector3(x, y_top - 0x4000000, z), nullptr);  // 16384 down
    if (!g_kcl->dBgW_Kc::DetectClsn(*line)) return false;
    *y_out = line->GetClsnPos().y;
    if (normal) line->surface.CopyNormalTo(*normal);
    if (floor_class) *floor_class = line->surface.clps.GetFloorClass();   // CLPS bits 12-14
    return true;
}

// What the cylinder pass did to the player's own body: the push out of solid
// actors, and blasts (Bob-omb explosions hit the player's cylinder, and the
// player's own Behavior -- not hosted -- is what hurts him).
void player_contacts() {
    dCcAc_c &b = g_player->body;
    g_frame.push[0] = b.pushback.x;
    g_frame.push[1] = b.pushback.z;
    if ((b.hitFlags & 0x4000) && b.otherOwner) {
        if (dActor_c *src = dActor_c::FindWithID(b.otherOwner))
            g_player->ply()->Hurt(src->mPos, 2, 0x20000, 1, 0, 1);
    }
    g_frame.coins = hal_player.coins;
    g_frame.red_coins = hal_player.red_coins;
    g_frame.health = hal_player.health;
    g_frame.invuln = hal_player.invuln;
    g_frame.bounce = hal_player.bounce;
    g_frame.hurt = hal_player.hurt;
    g_frame.hurt_speed = hal_player.hurt_speed;
    g_frame.hurt_dir[0] = g_frame.hurt_dir[1] = 0;
    if (hal_player.hurt) {
        const double dx = (double)g_player->mPos.x - hal_player.hurt_from[0];
        const double dz = (double)g_player->mPos.z - hal_player.hurt_from[2];
        const double len = std::sqrt(dx * dx + dz * dz);
        const double a = g_in.mario_rot_y * (2.0 * 3.14159265358979 / 65536.0);
        // straight back from the hit; from his own facing when it came from inside him
        const double ux = len > 1.0 ? dx / len : -std::sin(a), uz = len > 1.0 ? dz / len : -std::cos(a);
        g_frame.hurt_dir[0] = (int32_t)std::lround(ux * 4096.0);
        g_frame.hurt_dir[1] = (int32_t)std::lround(uz * 4096.0);
    }
}

}  // namespace

// ---- exports -------------------------------------------------------------
EXPORT("viewer_input") ViewerInput *viewer_input() { return &g_in; }

EXPORT("viewer_init")
int viewer_init(u32 stage_bmd, u32 stage_kcl, u32 mario_bmd, u32 mario_bca) {
    if (!ntr::io_init()) { std::fprintf(stderr, "viewer: io_init failed\n"); return 1; }
    if (!_ZN5mHeap6Heap_t13SetupRootHeapEv()) { std::fprintf(stderr, "viewer: no heap\n"); return 2; }
    ident_fx(&data_0209b3ec);
    g_in.light_eye[1] = 1.0f;
    g_in.advance_anim = 1;

    static SharedFilePtrC stage_ptr, kcl_ptr, mario_ptr, anim_ptr;

    g_stage = (dExtSimpleModel_c *)g_stage_storage;
    _ZN17dExtSimpleModel_cC1Ev(g_stage_storage);
    void *sf = dExtSimpleModel_c::LoadFile(*(SharedFilePtr *)load(stage_bmd, stage_ptr));
    if (!sf || g_stage->dExtSimpleModel_c::DoSetFile((char *)sf, 0, -1) != 1) {
        std::fprintf(stderr, "viewer: stage model %u failed to load\n", stage_bmd);
        return 3;
    }
    ident_fx(&g_stage->mat4x3);

    if (stage_kcl) {
        g_kcl = (dBgW_Kc *)g_kcl_storage;
        _ZN7dBgW_KcC1Ev(g_kcl_storage);
        char *kcl = dBgW_Kc::LoadFile(*(SharedFilePtr *)load(stage_kcl, kcl_ptr));
        if (kcl) {
            // a zeroed CLPS block takes the lookup's default path (smoke_clsn)
            static char clps_storage[0x100];
            g_kcl->dBgW_Kc::SetFile((KCL_File *)kcl, *(CLPS_Block *)clps_storage);
            g_have_kcl = true;
            g_kcl->Enable(nullptr);   // actors' ground and wall checks walk this registry
        }
    }

    // the actor system: hosted profiles, the scene root, the stand-in player
    data_020a4bb8 = g_actor_table;
    g_actor_table[200] = &g_profile_KURIBO;              // KURIBO (Goomba)
    g_actor_table[206] = g_profile_BOMBHEI;              // daBmb_c (Bob-omb)
    g_actor_table[181] = g_profile_RED_BOMBHEI;          // daRedBombhei_c (Bob-omb Buddy)
    g_actor_table[288] = g_profile_COIN;                 // daCoin_c
    g_actor_table[289] = g_profile_RED_COIN;
    g_actor_table[329] = g_profile_SECRET_COIN;          // daSCoin_c
    g_actor_table[ACTOR_VIEWER_SCENE] = &g_profile_VIEWER_SCENE;
    gCurrentScene = (fBase_c *)fBase_c::createRoot(ACTOR_VIEWER_SCENE, 0, 0);
    g_actor_table[ACTOR_PLAYER] = &g_profile_VIEWER_PLAYER;
    {
        Vector3_16 rot;
        rot.x = rot.y = rot.z = 0;
        g_player = static_cast<ViewerPlayer *>(dActor_c::Spawn(ACTOR_PLAYER, 0, Vector3(0, 0, 0), &rot, 0, -1));
        if (!g_player) { std::fprintf(stderr, "viewer: player actor failed to spawn\n"); return 5; }
        if (g_have_kcl) g_player->init_walls();
    }
    gPlayers[0] = g_player;
    gNumPlayers = 1;
    // The three caps a dCapEnemy_c can wear (Goombas in BoB wear them per their
    // spawn param), by character: boot code fills these handles on the DS;
    // here they point at arc0's cap models.
    {
        static const char *caps[3] = {"data/normal_obj/obj_mario_cap/mario_cap.bmd",
                                      "data/normal_obj/obj_mario_cap/luigi_cap.bmd",
                                      "data/normal_obj/obj_mario_cap/wario_cap.bmd"};
        for (int i = 0; i < 3; ++i)
            if (data_ov002_020ff028[i])
                load_member("arc0", caps[i], *data_ov002_020ff028[i]);
    }
    // Yellow and red coins draw from models the level loads up front (daCoin_c
    // only SetFile()s them; blue coins load their own): the near (32-poly) and
    // far (4-poly) model of each, held for the level's life.
    for (int type = 0; type < 2; ++type) {
        if (data_ov002_020ff06c[type]) dExtSimpleModel_c::LoadFile(*(SharedFilePtr *)data_ov002_020ff06c[type]);
        if (data_ov002_020ff060[type]) dExtSimpleModel_c::LoadFile(*(SharedFilePtr *)data_ov002_020ff060[type]);
    }

    g_mario = (dExtAnmModel_c *)g_mario_storage;
    _ZN14dExtAnmModel_cC1Ev(g_mario_storage);
    // mario_bmd 0: the player's real 16-bone model, head and animations, out of
    // arc0.narc. Otherwise any catalog model by handle (the one-bone
    // data/player/b_mario_* meshes are not what the player draws).
    const bool player = mario_bmd == 0;
    void *mf = dExtSimpleModel_c::LoadFile(*(SharedFilePtr *)(player
        ? load_member("arc0", "data/player/mario_model.bmd", mario_ptr)
        : load(mario_bmd, mario_ptr)));
    if (!mf || g_mario->dExtSimpleModel_c::DoSetFile((char *)mf, 0, -1) != 1) {
        std::fprintf(stderr, "viewer: Mario model %u failed to load\n", mario_bmd);
        return 4;
    }
    ident_fx(&g_mario->mat4x3);
    if (player) {
        static SharedFilePtrC head_ptr, anim_ptrs[3];
        static const char *names[3] = {"data/player/wait.bca", "data/player/walk.bca", "data/player/run.bca"};
        for (int i = 0; i < 3; ++i)
            g_anims[i] = dExtFrameCtrl_c::LoadFile(*(SharedFilePtr *)load_member("arc0", names[i], anim_ptrs[i]));
        g_head = (dExtSimpleModel_c *)g_head_storage;
        _ZN17dExtSimpleModel_cC1Ev(g_head_storage);
        void *hf = dExtSimpleModel_c::LoadFile(*(SharedFilePtr *)load_member(
            "arc0", "data/player/mario_head_cap.bmd", head_ptr));
        if (!hf || g_head->dExtSimpleModel_c::DoSetFile((char *)hf, 0, -1) != 1) g_head = nullptr;
    } else if (mario_bca) {
        g_anims[0] = dExtFrameCtrl_c::LoadFile(*(SharedFilePtr *)load(mario_bca, anim_ptr));
    }
    if (!g_anims[0]) {
        std::fprintf(stderr, "viewer: no animation for Mario\n");
        return 5;
    }
    return 0;
}

// ---- 30 Hz ticks, 60 Hz frames ------------------------------------------------
// SM64DS runs its logic at 30 Hz (one tick per two DS vblanks): every speed,
// timer and animation rate in the decompiled code is per tick. So the game
// ticks at 30 Hz (viewer_tick) and the host draws at 60 (viewer_draw).
//
// Every tick records what each draw group put out -- the stage, the posed
// objects, Mario, and each actor by its unique ID -- as WORLD-space triangles,
// keeping that group's previous tick too. viewer_draw blends each group's two
// ticks vertex by vertex and puts the result through the frame's camera. That
// one mechanism makes movement, turning and skeletal animation all smooth,
// whatever the actor; a group whose triangle count changed (spawned, culled,
// switched model) shows its latest tick as is.
namespace {
struct Group {
    std::vector<ViewerTri> prev, cur;   // world space
    bool has_prev = false;
    uint32_t tick = 0;
};
std::unordered_map<uint64_t, Group> g_groups;
std::vector<uint64_t> g_group_order;    // this tick's groups, in draw order
uint32_t g_ticks;

constexpr uint64_t GROUP_STAGE = 1, GROUP_POSED = 2, GROUP_MARIO = 3;
uint64_t actor_group(const fBase_c *a) { return (1ull << 32) | a->uniqueID; }

struct Cam { float r[9], t[3]; };      // row-vector: eye = world * R + t
Cam camera_of(const int32_t *m) {
    Cam c;
    for (int i = 0; i < 9; ++i) c.r[i] = m[i] / 4096.0f;
    for (int i = 0; i < 3; ++i) c.t[i] = m[9 + i] / 4096.0f;
    return c;
}

// The GX polygons from index `from` on become group `key` (object kind for
// the host: 0 stage, 1 Mario, 2 everything else), in world space.
void capture(uint64_t key, uint32_t object, size_t from, const Cam &cam) {
    size_t n = 0;
    const ntr::GxTriangle *t = ntr::gx_polygons(n);
    Group &g = g_groups[key];
    const bool seen_last = g.tick + 1 == g_ticks && !g.cur.empty();
    std::swap(g.prev, g.cur);
    g.cur.clear();
    for (size_t i = from; i < n; ++i) {
        ViewerTri out;
        const uint32_t id = texture_id(t[i]);
        const float iu = t[i].tw ? 1.0f / (float)t[i].tw : 0.0f;
        const float iv = t[i].th ? 1.0f / (float)t[i].th : 0.0f;
        for (int k = 0; k < 3; ++k) {
            const ntr::GxVertex &v = t[i].v[k];
            // world = (eye - t) * R^T  (R orthonormal: the view's rotation)
            const float e0 = v.ex - cam.t[0], e1 = v.ey - cam.t[1], e2 = v.ez - cam.t[2];
            out.v[k] = {e0 * cam.r[0] + e1 * cam.r[1] + e2 * cam.r[2],
                        e0 * cam.r[3] + e1 * cam.r[4] + e2 * cam.r[5],
                        e0 * cam.r[6] + e1 * cam.r[7] + e2 * cam.r[8],
                        v.u * iu, v.v * iv, v.color};
        }
        out.tex = id;
        out.teximage = t[i].teximage;
        out.polyattr = t[i].polyattr;
        out.object = object;
        g.cur.push_back(out);
    }
    g.has_prev = seen_last && g.prev.size() == g.cur.size();
    if (g.tick != g_ticks) g_group_order.push_back(key);
    g.tick = g_ticks;
}

// The actor system's frame (func_02044120), with its draw list walked here
// one process at a time so each actor's triangles are its own group.
struct ProcList { fLiNdBaPr_c *head, *tail; int (fBase_c::*callback)(); };
}  // namespace
extern "C" {
extern ProcList data_020a4ba8, data_020a4b88, data_020a4b78, data_020a4b98;   // delete, create, execute, draw
extern char data_020a4b6c[];                                                 // the connect tree
void *func_02043fdc(void *list);
void *_ZN11ProcessTree5Thing13func_020441ccEv(void *tree);
extern void *data_020a4b68;               // the process running now
extern int data_02099f24;                 // the frame-loop phase
}
namespace {
void actor_frame(const Cam &cam) {
    data_02099f24 = 4; func_02043fdc(&data_020a4ba8);
    data_02099f24 = 2; func_02043fdc(&data_020a4b88);
    data_02099f24 = 3; func_02043fdc(&data_020a4b78);
    data_02099f24 = 5;
    for (fLiNdBaPr_c *node = data_020a4b98.head; node;) {
        fLiNdBaPr_c *next = node->next;
        data_020a4b68 = node;
        size_t before = 0;
        ntr::gx_polygons(before);
        node->owner->drawPack();
        capture(actor_group(node->owner), 2, before, cam);
        node = next;
    }
    data_020a4b68 = nullptr;
    data_02099f24 = 1; _ZN11ProcessTree5Thing13func_020441ccEv(data_020a4b6c);
    data_02099f24 = 0;
}

void tick() {
    ++g_ticks;
    g_group_order.clear();
    std::memcpy(&data_0209b3ec, g_in.camera, sizeof g_in.camera);
    const Cam cam = camera_of(g_in.camera);

    // Mario. First the walls: the host proposes where he goes, the player's
    // mesh collider pushes that back out of whatever he walked into. Then the
    // ground below, cast in KCL (gameplay) units, 8x the drawn level's.
    int32_t mx = g_in.mario_pos[0], mz = g_in.mario_pos[2];
    {
        bool blocked = false;
        const Vector3 got = g_player->move_to(
            Vector3(mx * KCL_SCALE, g_in.mario_pos[1] * KCL_SCALE, mz * KCL_SCALE), &blocked);
        mx = got.x / KCL_SCALE;
        mz = got.z / KCL_SCALE;
        g_frame.mario_wall = blocked ? 1 : 0;
    }
    g_frame.mario_xz[0] = mx;
    g_frame.mario_xz[1] = mz;
    int32_t gy = g_in.mario_pos[1] * KCL_SCALE;
    {
        Vector3 n(0, 0x1000, 0);
        int cls = 0;
        g_frame.mario_on_ground = ground_below(mx * KCL_SCALE, gy + 0x800000, mz * KCL_SCALE, &gy, &n, &cls);
        g_frame.floor_class = cls;
        g_frame.floor_normal[0] = n.x;
        g_frame.floor_normal[1] = n.y;
        g_frame.floor_normal[2] = n.z;
    }
    gy = g_frame.mario_on_ground ? gy / KCL_SCALE : g_in.mario_pos[1];
    g_frame.mario_ground_y = gy;
    // in the air the host's height stands, unless it has sunk into the floor
    if (g_in.mario_air && g_in.mario_pos[1] > gy) gy = g_in.mario_pos[1];
    {
        const double a = g_in.mario_rot_y * (2.0 * 3.14159265358979 / 65536.0);
        const int32_t c = (int32_t)std::lround(std::cos(a) * 4096.0);
        const int32_t s = (int32_t)std::lround(std::sin(a) * 4096.0);
        int32_t *m = (int32_t *)&g_mario->mat4x3;
        m[0] = c;  m[1] = 0;      m[2] = -s;
        m[3] = 0;  m[4] = 0x1000; m[5] = 0;
        m[6] = s;  m[7] = 0;      m[8] = c;
        m[9] = mx; m[10] = gy; m[11] = mz;
    }

    reset_scene();
    // dScStage_c::RenderModel draws the level with the ROM's scale vector
    // data_020755d4 = (125, 125, 125) in fx12; Mario renders at 1.
    static const Vector3 stage_scale = {125 << 12, 125 << 12, 125 << 12};
    g_stage->dExtSimpleModel_c::Render(&stage_scale);
    capture(GROUP_STAGE, 0, 0, cam);

    // level objects: each type advances once, then draws at every placement
    {
        size_t from = 0;
        ntr::gx_polygons(from);
        ++g_tick;
        for (uint32_t t = 0; t < g_types.size(); ++t) {
            ObjType *type = g_types[t];
            if (type->animated) ((dExtAnmModel_c *)type->model)->dExtAnmModel_c::UpdateVerts();
            for (const ObjInstance &o : g_objects) {
                if (o.type != t) continue;
                const int32_t rot = (o.flags & 1) ? (int32_t)(g_tick * 0x300) : o.rot_y;   // coins spin
                set_yaw_matrix((int32_t *)&type->model->mat4x3, rot, o.x, o.y, o.z);
                type->model->dExtSimpleModel_c::Render(NULL);
            }
            if (type->animated) ((dExtAnmModel_c *)type->model)->dExtFrameCtrl_c::Advance();
        }
        capture(GROUP_POSED, 2, from, cam);
    }

    // the hosted actors: they see Mario at his gameplay position (KCL units)
    // and cull against the viewer's frustum, then behave and draw themselves
    g_player->mPos = Vector3(mx * KCL_SCALE, gy * KCL_SCALE, mz * KCL_SCALE);
    g_player->mAngleY = (s16)g_in.mario_rot_y;
    g_player->mVertSpeed = g_in.mario_vy;
    g_player->mHorzSpeed = g_in.mario_hspeed;
    g_player->ply()->mIsAirborne = g_in.mario_air ? 1 : 0;
    hal_player.bounce = 0;
    hal_player.hurt = 0;
    data_0209f43c.Func_020156DC(g_in.clip_aspect ? g_in.clip_aspect : 0x1555,
                                (s16)(g_in.clip_fov ? g_in.clip_fov : 0x1555), 0x1000, 0x1388000);
    actor_frame(cam);
    // the stage's per-tick cylinder pass (dScStage_c after its render): pairs
    // every collider that re-entered the list this tick, sets their hit flags
    // for the actors' next Behavior, and drains the list
    dCc_c::Process();
    player_contacts();
    if (hal_player.invuln > 0) --hal_player.invuln;

    // Mario himself
    {
        size_t from = 0;
        ntr::gx_polygons(from);
        const int want = (g_in.anim >= 0 && g_in.anim < 3 && g_anims[g_in.anim]) ? g_in.anim : 0;
        if (want != g_anim_now) {
            g_mario->dExtAnmModel_c::SetAnim((BCA_File *)g_anims[want], 0, 0x1000, 0);
            g_anim_now = want;
        }
        g_mario->dExtAnmModel_c::UpdateVerts();
        g_mario->dExtSimpleModel_c::Render(NULL);
        if (g_head) {
            // the head rides the body's face_1 bone, as the player draws it
            MTX_Concat43(&g_mario->data.transforms[FACE_BONE], &g_mario->mat4x3, &g_head->mat4x3);
            g_head->dExtSimpleModel_c::Render(NULL);
        }
        capture(GROUP_MARIO, 1, from, cam);
        g_mario->dExtFrameCtrl_c::Advance();
    }

    // groups that drew nothing this tick (destroyed actors) are gone
    for (auto it = g_groups.begin(); it != g_groups.end();)
        it = it->second.tick == g_ticks ? std::next(it) : g_groups.erase(it);
}

// Blend each group's last two ticks at g_in.alpha and view them through
// g_in.camera.
void draw() {
    const Cam cam = camera_of(g_in.camera);
    const float a = g_in.alpha < 0.0f ? 0.0f : g_in.alpha > 1.0f ? 1.0f : g_in.alpha;
    g_tris.clear();
    for (uint64_t key : g_group_order) {
        const Group &g = g_groups[key];
        for (size_t i = 0; i < g.cur.size(); ++i) {
            ViewerTri out = g.cur[i];
            for (int k = 0; k < 3; ++k) {
                float w0 = out.v[k].ex, w1 = out.v[k].ey, w2 = out.v[k].ez;
                if (g.has_prev && a < 1.0f) {
                    const ViewerVertex &p = g.prev[i].v[k];
                    w0 = p.ex + (w0 - p.ex) * a;
                    w1 = p.ey + (w1 - p.ey) * a;
                    w2 = p.ez + (w2 - p.ez) * a;
                }
                out.v[k].ex = w0 * cam.r[0] + w1 * cam.r[3] + w2 * cam.r[6] + cam.t[0];
                out.v[k].ey = w0 * cam.r[1] + w1 * cam.r[4] + w2 * cam.r[7] + cam.t[1];
                out.v[k].ez = w0 * cam.r[2] + w1 * cam.r[5] + w2 * cam.r[8] + cam.t[2];
            }
            g_tris.push_back(out);
        }
    }
    g_frame.tri_count = (uint32_t)g_tris.size();
    g_frame.tris = (uint32_t)(uintptr_t)g_tris.data();
    g_frame.tex_count = (uint32_t)g_texes.size();
}
}  // namespace

// One 30 Hz game tick: Mario's collision, the posed objects, every actor's
// logic and the contact pass. Returns the game state; no triangles until
// viewer_draw.
EXPORT("viewer_tick") ViewerFrame *viewer_tick() { tick(); return &g_frame; }

// One displayed frame: g_in.camera and g_in.alpha.
EXPORT("viewer_draw") ViewerFrame *viewer_draw() { draw(); return &g_frame; }

// Both, at the latest tick (alpha 1).
EXPORT("viewer_frame") ViewerFrame *viewer_frame() {
    tick();
    g_in.alpha = 1.0f;
    draw();
    return &g_frame;
}

EXPORT("viewer_scratch") char *viewer_scratch() { return g_scratch; }

// The level's collision properties (LVL_Overlay.clps, the "CLPS" table): what
// each KCL triangle's attribute word means -- floor class (how slippery),
// surface type, sounds, camera. g_scratch holds the table, `bytes` long; the
// stage collider keeps a reference, as dScStage_c::LoadClsnAndObjects hands
// dBgW_Kc::SetFile the overlay's own copy.
EXPORT("viewer_set_clps") int viewer_set_clps(uint32_t bytes) {
    if (!g_have_kcl || bytes < 8 || bytes > sizeof g_scratch) return 0;
    static std::vector<char> table;
    table.assign(g_scratch, g_scratch + bytes);
    g_kcl->clps = *(CLPS_Block *)table.data();
    return 1;
}

// Spawn a level object through the game's own dActor_c::Spawn when its class is
// hosted. Position in gameplay units (the level data's s16s), as LoadObjects
// passes them. Returns 1 if spawned, 0 if the class is not hosted (the caller
// then poses its model with viewer_add_object instead).
EXPORT("viewer_spawn_actor")
int viewer_spawn_actor(uint32_t actor_id, uint32_t param, int32_t x, int32_t y, int32_t z,
                       int32_t rot_y, int32_t area) {
    if (actor_id >= 390 || !g_actor_table[actor_id]) return 0;
    const Vector3 pos(x << 12, y << 12, z << 12);
    Vector3_16 rot;
    rot.x = 0; rot.y = (s16)rot_y; rot.z = 0;
    dActor_c *a = dActor_c::Spawn(actor_id, param, pos, &rot, (s8)area, (s16)g_actors_spawned);
    if (!a) return 0;
    ++g_actors_spawned;
    return 1;
}

// Register an object type. g_scratch holds "model\0anim\0" (anim "-" for none),
// each "archive:member" or a NitroFS path. Returns the type id, or -1.
EXPORT("viewer_add_type") int viewer_add_type() {
    const char *model = g_scratch;
    const char *anim = model + std::strlen(model) + 1;
    ObjType *type = new ObjType;
    type->animated = std::strcmp(anim, "-") != 0;
    if (type->animated) _ZN14dExtAnmModel_cC1Ev(type->storage);
    else _ZN17dExtSimpleModel_cC1Ev(type->storage);
    type->model = (dExtSimpleModel_c *)type->storage;
    void *file = dExtSimpleModel_c::LoadFile(*(SharedFilePtr *)load_spec(model, type->model_ptr));
    if (!file || type->model->dExtSimpleModel_c::DoSetFile((char *)file, 0, -1) != 1) {
        std::fprintf(stderr, "viewer: object model %s failed to load\n", model);
        delete type;
        return -1;
    }
    if (type->animated) {
        void *bca = dExtFrameCtrl_c::LoadFile(*(SharedFilePtr *)load_spec(anim, type->anim_ptr));
        if (bca) ((dExtAnmModel_c *)type->model)->dExtAnmModel_c::SetAnim((BCA_File *)bca, 0, 0x1000, 0);
        else type->animated = false;
    }
    g_types.push_back(type);
    return (int)g_types.size() - 1;
}

// Place one instance: fx12 drawn-level units (gameplay units / KCL_SCALE).
EXPORT("viewer_add_object")
void viewer_add_object(uint32_t type, int32_t x, int32_t y, int32_t z, int32_t rot_y, uint32_t flags) {
    if (type < g_types.size()) g_objects.push_back({type, x, y, z, rot_y, flags});
}

EXPORT("viewer_texture")
ViewerTexture *viewer_texture(uint32_t id) {
    if (id == 0 || id > g_texes.size()) return nullptr;
    Tex &t = g_texes[id - 1];
    t.desc = {t.w, t.h, (uint32_t)(uintptr_t)t.rgba.data()};
    return &t.desc;
}

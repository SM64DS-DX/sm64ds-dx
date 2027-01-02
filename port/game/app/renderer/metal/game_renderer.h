// The Mac renderer (GameRenderer): its interface, and its ivars as a class extension, so its methods can live in
// several files (renderer/metal/*.mm). The includes its files share come with it.
#pragma once

#include "core/audio/voice_mix.h"
#include "core/audio/acoustics.h"
#include <mutex>
#include <memory>
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <MetalKit/MetalKit.h>
#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <deque>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <cstdarg>
#include <ctime>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/game/game_calls.h"
#include "core/ds.h"                 // DS screen size, refresh, buttons
#include "core/layout/layout.h"      // the screens' boxes in the window
#include "core/app/options.h"        // the command line (g_opt, parse_args)
#include "core/input/replay.h"       // input recording and replay (g_rec, g_replay)
#include "core/input/mapper.h"       // the controllers in the app's terms (pad_read, active_pad, split_pad; the pads: plat::)
#include "core/audio/wav.h"          // --wav (g_wav, write_wav)
#include "core/audio/audio.h"        // the app's own sound (sound::)
#include "core/game/guest.h"         // the game instance (g_game, ok)
#include "core/game/step.h"          // stepping the game (game_step, game_present, the frame rate's sub-steps)
#include "core/app/session.h"        // who is playing and how: split screen, the co-op team, the VS match's state
#include "core/app/pacing.h"         // steady pacing and Dynamic resolution (pacing::Pacer, g_dyn_scale)
#include "core/app/run_batch.h"      // a test run: N frames scripted, pictures, sound (run_batch, BatchHost)
#include "core/pack/pack.h"          // the texture packs (pack::)
#include "platform/platform.h"        // plat::now (the clock), plat::tasks (threads)
#include "core/scene/hires.h"         // the game's hi-res structs (HiresTri, HiresPresent), view_inverse
#include "core/scene/flight.h"        // Graphics -> Cannon flight: the players' flights a picture at a time
#include "core/scene/weld.h"          // T-junctions repaired (scene::Weld)
#include "core/scene/interp.h"        // the in-between frames (scene::Interp)
#include "core/scene/fences.h"        // the solid fences (scene::Fences); the draw batches: core/scene/batch.h
#include "core/scene/frame_scene.h"   // the scene build (scene::FrameScene, _fs: its state; build: core/scene/build.cpp)
#include "core/scene/guest_snap.h"    // a picture's arrays kept for a build on another core (GuestSnap)
#include "core/scene/prints.h"        // the footprints (scene::Prints)
#include "core/scene/grass.h"         // the grass and meadow flowers (scene::Grass); the world they read: core/scene/world.h
#include "core/scene/level_look.h"    // the stages' weather, water, caves
#include "core/scene/lead.h"          // DS-exact's camera lead (scene::Lead)
#include "core/scene/tiles2d.h"       // the 2D layers' tiles resolved to the packs (scene::Tiles2D)
#include "core/scene/fx2d.h"          // the 2D effects (scene::Fx2DFrame): looks and bloom on the 2D, opt-in
#include "core/session/vs_flow.h"     // the VS and co-op boards' flow (session::)
#include "core/session/input.h"       // the controller and the pointer (session::Input)
#include "core/session/clock.h"       // the game's clock (session::Clock)
#include "core/session/spots.h"       // the spot notes (session::note_spot)
#include "renderer/shader_types.h"  // the structs the shaders read too (QuadParams, V3, B3, Frame3, Prints, FxP, GrassP...)
#include "core/ui/menu.h"
#include "renderer/metal/menu_texture.h"
#include "renderer/metal/post/post.h"
#include "core/settings/settings.h"
#include "core/pack/addons.h"
#include "core/session/netlink.h"   // VS between games: Macs on a LAN, or split screen as one game (netlink_local)
#include <mach-o/dyld.h>   // (_NSGetExecutablePath: LAN: join starts the game again as a joining game)
#include "renderer/metal/vs_pictures.h"   // picking VS on the title: who is playing
#include "game_guest.h"
using namespace sound;   // (core/audio/audio.h)
using namespace pack;    // (core/pack/pack.h)

using scene::Print;
using scene::Petal;
using scene::Stride;
using scene::CoverPart;
using scene::Batch;
using scene::GuestSnap;
using scene::g_cam_override_on;
using scene::NoZeroAlloc;
using scene::TreeLook;
using scene::NS;
using SolidMask = scene::FrameScene::SolidMask;
using TreePt = scene::FrameScene::TreePt;
using SinkTpl = scene::FrameScene::SinkTpl;
using scene::FencePost;
using scene::FenceShape;
using scene::FenceStrip;
using scene::FenceOut;
using scene::face_outward;
using scene::lava_swell;
using scene::water_over;
using scene::kKelpRange;
using scene::stage_weather;
using scene::WaterLook;
using scene::stage_water;
using scene::stage_haze;
using scene::stage_cave;

// ---- renderer/metal/shared.mm
extern double g_perf_gpu, g_perf_gpu_max;         // SM64DS_PERF: the window's GPU time (ms)
extern int g_perf_gpu_n;
NSUInteger g_msaa();                              // the 3D pass's samples a pixel
void gpu_note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // what the GPU was given (the stall guard's note)
void gpu_track(id<MTLCommandBuffer> cb);          // a frame's command buffer counted (before its commit)
void gpu_guard_start();                           // the GPU stall guard's thread
extern char g_gpu_what[2][768];                   // (what the last frames drew: two by turns)
extern std::atomic<int> g_gpu_what_i;
extern uint32_t g_pack_gen, g_ui_gen;             // the packs reloaded (player 1's renderer checks them; the others follow)
void split_picture(const int *part, float out[4]);  // (a split part's picture rectangle)
void split_draw_rects(int n, int W, int H, int r[4][4]);   // (split screen's parts' rectangles)
// the hall's painting (128x128, the key as the renderer keys it): the course chosen shows on it
static constexpr uint64_t kHallPaintingKey = 0x0728cbd73714a022ull ^ (128ull << 48) ^ (128ull << 56);
extern std::atomic<bool> g_crack_dump;            // (shared.mm: SM64DS_CRACK_RING's J key, mac_app.mm)

@interface GameRenderer : NSObject   // (an MTKViewDelegate: its Frame category, renderer/metal/frame.mm)
@property(nonatomic) Layout layout;
@property(nonatomic) BOOL swapped;
@property(nonatomic) BOOL follow3D;
@property(nonatomic) int corner;
@end


// the VS / co-op flow's window (core/session/vs_flow.h): GameRenderer's
void vs_exec(bool lan_host, bool lan_join);   // LAN: the game started again as the host or a joining game (mac_main.mm)
struct MacFlowHost : session::FlowHost {
    __unsafe_unretained GameRenderer *r = nil;
    void render_wait() override;
    bool have_frame() override;
    const HiresPresent &frame() override;
    void vs_exec(bool lan_host, bool lan_join) override;
    void set_layout(Layout l) override;
    bool colours_due() override;
};

struct MacSessionHost : session::ClockHost {   // (made per call: wrappers)
    __unsafe_unretained GameRenderer *r = nil;
    MacSessionHost(GameRenderer *g) : r(g) {}
    void set_title(const char *title) override;
    void coop_board_watch() override;
    bool frozen() override;
    void upload() override;
    void vs_ask() override;
    bool have_frame() override;
    const HiresPresent &frame() override;
    void vs_apply(VsChoice c) override;
    void coop_join_pads() override;
    void vs_pause_pads() override;
    void toggle_freeze() override;
};

@interface GameRenderer () {
    MacFlowHost _flow;   // (its r set in init)
    Layout _layout;   // (the properties' own ivars, declared so the category files see them)
    BOOL _swapped, _follow3D;
    int _corner;
    id<MTLDevice> _device;
    id<MTLCommandQueue> _queue;
    id<MTLRenderPipelineState> _pipe, _blend, _blend_pm;
    id<MTLTexture> _screen[2];   // top, bottom
    id<MTLTexture> _screen4x[2];   // Smooth 2D: each screen at 4x (Scale4x)
    // (Smooth's 4x images are made again only when something they are made from changed: a change to a screen, its tile
    //  map or the HUD's zone counts here (flushPuts, upload); prescale keeps what each was made from. The 2D changes once
    //  a DS step -- at 120, made every refresh, three in four were the same image again)
    uint64_t _pre_gen;
    struct PreKey { uint64_t gen; int tiles, hud; const void *src, *map, *zone, *dst; } _pre_made[2];
    id<MTLComputePipelineState> _scale4x;
    id<MTLTexture> _map_zone_blank;   // a zone texture with nothing marked (scale4x's, when no HUD moved)
    id<MTLTexture> _no_map;   // a 1x1 tile map, when there is no 2D pack
    // the 2D composed layer by layer (compose2D, c2d_*.slang): each screen's two pictures, the size of its box in the
    // window -- lo beneath the 3D, hi over it (premultiplied) -- its picture layer's smooth sky, and how they were made
    id<MTLRenderPipelineState> _c2d_base_pipe, _c2d_layer_pipe, _c2d_sky_pipe, _c2d_skyart_pipe, _c2d_skyres_pipe;
    id<MTLTexture> _c2d_lo[2], _c2d_hi[2], _c2d_sky[2], _c2d_skyart[2], _c2d_skyres[2];
    C2DParams _c2d[2];
    bool _c2d_ok[2];
    // where the game's play 2D (the HUD's screen) was last drawn in this renderer's picture (quad:, drawCoopPies): its
    // box as fractions of the picture (x, y, w, h), the DS's share of its width and of its height (q.opt.w, q.tall.x)
    float _hud2d[6];
    bool _hud2d_ok;
    // the 2D effects (core/scene/fx2d.h, port/docs/FX2D.md): each screen's this frame (uploadTiles), the compose's builds
    // that draw them (c2d_*_fx_fs: two more pictures), and each screen's local mask (a group a pixel a slot), emissive
    // buffer (the compose's size, mipmapped: a smaller level the blur's source), keep mask (keep, drop shadow, caster;
    // mipmapped too), the blurred halo quad_fs adds and the blurred, offset drop shadow it darkens by
    id<MTLRenderPipelineState> _c2d_base_fx_pipe, _c2d_layer_fx_pipe;
    id<MTLTexture> _fx_mask[2], _fx_mask_blank, _fx_em[2], _fx_keep[2], _fx_halo[2], _fx_shade[2];
    bool _fx_halo_ok[2], _fx_shade_ok[2];
    // the 2D effects' look on the 3D (worldSoft: the pause blur): the 3D picture made smaller, blurred; quad_fs's q.world
    id<MTLTexture> _world_small, _world_soft;
    // the 2D drawn with the 3D in its look (Graphics -> 2D matches the 3D; match2D): the level grade (render3D's, when the
    // 3D is graded), the 3D bloom's strength (0: none) and radius (DS pixels); the 3D screen's 2D bright pass (half the
    // compose's size) and its blur, quad_fs's q.m2d / c2glow
    scene::FlightState _flight;   // Graphics -> Cannon flight (pass3d: flight_kernel's inputs, the wind's rush)
    // what pass3d_motion keeps from picture to picture: the last camera and level (a cut), how fast player one goes, the
    // eye's clock. Each renderer's own: split screen's parts are different cameras (shared, every picture of a part was a
    // cut, and the second part's eye never adapted: its half stayed darker than the first's in the same place)
    struct { uint32_t cut_sub = ~0u; float cut_view[12] = {}; float fast_t = -1, fast = 0, fast_at[3] = {}; float eye_t = -1, eye_flip = -1; uint32_t eye_sub = ~0u, eye_3d = ~0u; } _moves;
    uint32_t _jitter_turn;   // (MetalFX temporal: this view's pictures, each a part of a pixel off in turn)
    id<MTLComputePipelineState> _m2d_bright;
    id<MTLTexture> _m2d_src[2], _m2d_glow[2];
    float _m2d_g[12], _m2d_k, _m2d_sigma;
    bool _m2d_grade, _m2d_glow_ok[2];
    bool _world_ok;
    float _world_q[4], _world_edge[4], _world_glow[4], _world_frost[4];
    // a minigame figure in real-time 3D (figure.mm): its pass, each screen's picture of it (resolved from 4x
    // multisampling) and what it was drawn from, the models' textures
    id<MTLRenderPipelineState> _fig_pipe;
    id<MTLDepthStencilState> _fig_depth_state;
    id<MTLTexture> _fig_tex[2];
    uint64_t _fig_drawn[2];
    std::map<const void *, id<MTLTexture>> _fig_mats;
    // the minigame figures drawn by the game's 3D pass (mg3d.mm): a renderer for each screen; in such a renderer, its
    // triangles and textures, the materials' keys, the figures' change and the frame it was built for
    GameRenderer *_mg3d[2];
    std::vector<HiresTri> _mg_tris;
    std::vector<HiresTex> _mg_texs;
    std::unordered_map<const void *, uint64_t> _mg_key_of;
    std::unordered_map<const void *, std::vector<uint32_t>> _mg_argb;   // (each material's texels, ARGB: the build reads them)
    std::vector<const uint32_t *> _mg_px;
    uint64_t _mg_built;
    uint32_t _mg_frame;
    // the high-res 3D layer
    id<MTLRenderPipelineState> _tri_eq, _tri_eq_blend, _tri_opaque, _tri_blend, _tri_blend_g, _tri_lens, _tri_add, _tri_mask, _tri_cut, _fx_alpha, _fx_add, _fx_card;
    std::vector<float> silt_age;   // drawWeather's (scratch)
    std::array<float, 4> _devils[2];   // the dust devils' anchors: x, y, z, seed (0: none)
    float _fx_view[12], _prev_view[12];   // the view the particles use (the 60 fps pose's); the last 3D frame's
    struct SinkState { float last[3]; float amt; uint32_t seen; };
    std::unordered_map<uint32_t, SinkState> _sink_state;   // by subject (a player 0xFF000000 | i, an actor its unique id)
    float _sink_amt[20];              // how far each subject has settled in this frame, 0..1
    uint32_t _sink_frame;             // the game frame it was last eased at
    id<MTLTexture> _t3_pos, _t3_nrm, _t3_pos_msaa, _t3_nrm_msaa;   // the G-buffer (resolved, and its samples)
    id<MTLTexture> _t3_cov, _t3_cov_msaa;                           // ... and how much see-through lies over it (R8)
    id<MTLTexture> _t3_out;                     // the 3D layer after post-processing (what the composite shows)
    id<MTLTexture> _mg_glow_tex[2];             // the Bounce games' glow alone, per screen, as last drawn there (after_kernel)
    bool _mg_unshadowed;   // (figures: none casts a shadow on itself -- FigureFrame::unshadowed)
    bool _mg_glow_ok[2];
    // The two-screen 3D games (the 3D on each screen a frame in turn; the other shows the DS's low-res capture of
    // its last frame): each screen's high-res picture, as drawn the frame it had the 3D, shown in the capture's place
    id<MTLTexture> _alt_pic[2];
    uint32_t _alt_at[2];                        // the game frame it was drawn on
    bool _alt_ok[2], _alt_used[2];              // drawn (render3D); shown this frame (encode)
    Box _alt_box[2];                            // where it was drawn, in a window of _alt_wh
    float _alt_wh[2][2];
    uint32_t _alt_frame, _alt_prev3d;           // alternation: the last game frame seen, its 3D screen
    int _alt_run;                               // frames in a row the 3D screen changed
    PostFX *_post;
    scene::FrameScene _fs;   // the scene build's state and this frame's scene (core/scene/frame_scene.h)
    uint32_t _gpu_rt_tris, _gpu_rt_bad, _gpu_views; float _gpu_rt_far;   // (this frame's ray tracing, all its views: the GPU guard's note)
    std::vector<float> _rt_world;                // ... the same in the world (what the ray tracer is given)
    scene::Interp _interp;   // 60 fps: the last two 3D frames' triangles, the in-between (core/scene/interp)
    std::vector<HiresTri> _tex_safe;   // a picture's triangles with a texture past the frame's list made untextured
    scene::Weld _weld;                 // T-junctions repaired (core/scene/weld)
    std::vector<HiresTri> _weld_out;   // (the corner weld's copy of the frame's triangles)
    uint32_t _last_swaps, _swap_frame;
    float _step_view[2][12];   // DS-exact: the last DS step's view and this one's (the in-betweens between)
    float _prev_pl[4][4], _step_pl[2][4][4];   // the players' places likewise (the last frame's; the step's two)
    bool _step_ok;             // (an in-between can be drawn: two steps' pictures in a row)
    scene::Lead _lead;   // DS-exact's camera lead (core/scene/lead)
    std::unordered_map<uint64_t, bool> _tex_cutout;   // textures with see-through texels
    std::unordered_map<uint64_t, bool> _tex_binary_alpha;   // ... whose DS picture is only clear or solid (no graded alpha)
    id<MTLDepthStencilState> _trans_rim;                     // see-through art over clear DS texels: drawn, the polygon ID not claimed
    id<MTLDepthStencilState> _op_write, _op_test;   // opaque polygons: their ID into the stencil
    id<MTLDepthStencilState> _eq_write, _eq_test, _depth_write, _depth_test, _shadow_mask, _shadow_draw, _trans_test, _trans_write;
    id<MTLTexture> _t3_msaa, _t3, _t3_depth;
    // What the hand-off (render3D, encode) took from the game itself, taken at the end of the build instead (upload:
    // captureHandoff) -- the game's exports run its own code, and the hand-off is to run beside the game's next step
    struct HandoffGame {
        bool ammo = false, portal = false, super_ = false, water = false, figs = false, battle0 = false, figpal = false;
        int32_t ammo_d[1 + 6 * 4] = {}, portal_d[4] = {}, water_d[1 + 16 * 5] = {};
        float super_d[7] = {}, figs_d[4][4] = {};
        uint32_t battle0_v = 0, figpal_v = 0;
        bool battle_view = false;   // (one picture: Battle's pieces shown -- whose, their lives and power, what they carry)
        uint32_t battle_view_v = 0, battle_me = 0, battle_me_weapon = 0;
        std::vector<float> waves;    // (the ground pounds' shockwaves: per wave x, y, z (view units), its game frame)
        std::vector<float> bursts;   // (collection / impact effects: per burst x, y, z (view units), start (s); kind, size, seed, 0)
    } _hg;
    id<MTLRenderPipelineState> _sil_pipe;
    id<MTLRenderPipelineState> _sil_pn_pipe;   // (its rounded players' pieces: sil_pn_vs)
    id<MTLDepthStencilState> _sil_dss;
    id<MTLTexture> _sil_z, _sil_depth;
    float _fx_sub;   // (this refresh's place between the DS's frames, seconds back from _hp.frame: the bursts' clock)
    bool _void_done;   // (the void past the room's edge measured at the build's end: render3D need not)
    // (measureVoid's counts of this picture's build -- countVoid, on the build's core -- for measureVoid to hand on)
    struct VoidCount { bool wanted = false; int el = 0, er = 0, ml = 0, mr = 0; } _void_n;
    bool _void_counted;
    // (measureVoid's own history -- the pictures it has lasted -- and the camera it is handed to: g_view_void_l/r[_void_owner],
    //  0 player 1's picture, the player a split part is drawn as for the others; -1 none yet. Each picture's own: one
    //  history for all had a part's clear picture cancel player 1's)
    int _void_seen;
    int _void_owner;
    id<MTLComputePipelineState> _pn_kernel;
    id<MTLBuffer> _pb_ring[4];
    std::unordered_map<uint64_t, id<MTLTexture>> _tex_by_key;
    std::unordered_map<uint64_t, std::pair<id<MTLTexture>, uint32_t>> _moving_tex;   // the moving paintings (core/scene/moving_pictures.h), and the picture each shows
    std::unordered_map<uint64_t, id<MTLTexture>> _mat_by_key;   // material maps (texture(1)), by the same keys
    std::unordered_map<uint64_t, float> _rough_by_key;          // roughness, by the same keys
    std::unordered_map<uint64_t, WaterParams> _water_by_key;    // rippled water, by the same keys
    id<MTLTexture> _ripple[2];                                   // the ripple normal maps (texture(2), (3))
    std::unordered_map<int, std::array<float, 3>> _sun_world; // each area's sun, toward it in the world (once the sky has drawn it)
    std::unordered_map<uint64_t, std::array<float, 3>> _bfly_room;   // each butterfly patch's room to the walls, the ground's rise under its circle, the frame measured
    uint32_t _map_hidden_at;                                        // the last frame the one-screen layout left the corner map out (placement)
    bool _tiles_skip[2];                                            // a screen this picture draws nowhere: its 2D tiles not built (hiddenScreens)
    bool _tiles_held;                                               // the tiles being built are an earlier picture's (scene::TilesIn::held)
    HiresPresent _hp2d;                                             // the picture the 2D tiles were last built from (uploadTiles) ...
    bool _wide_in2d[2];                                             // ... and its screens' widescreen margins then
    std::mutex _put_lock;                                           // put: from two cores at once (uploadHires)
    id<MTLBuffer> _ib_ring[4];                                      // ... and the indexed batches' indices (render3D)
    id<MTLBuffer> _vb_ring[4];                                      // the 3D pass's vertices, in turn (render3D)
    uint32_t _vb_next;
    dispatch_semaphore_t _vb_free;                                  // ... how many of them the GPU is done with
    bool _void_paint;                                               // indoors, the room's edge in view this picture (render3D): painted over
    id<MTLRenderPipelineState> _grass_pipe, _flower_pipe, _flutter_pipe, _butterfly_pipe;
    std::vector<Flutter> _flutters;                           // this frame's butterflies and petals
    float _petal_next[4];                                     // each player's next petal time
    id<MTLTexture> _mat_none;
    std::unordered_map<uint32_t, uint64_t> _key_by_addr;   // guest texels -> key, per texture generation
    uint32_t _tex_generation;
    std::unordered_map<uint32_t, id<MTLSamplerState>> _samplers;
    double _pack_checked;
    unsigned _pack_hits, _pack_misses;
    // the 2D tile pack: its atlas, and per screen the tile map and colours beneath
    id<MTLTexture> _hud_zone, _hud_under;
    id<MTLTexture> _fade_pix;   // the 3D screen's TileRefs::pix while the 3D has a fade (bit 31: the windows keep it off there)
    bool _fade_ok;
    // the 2D's texture updates (put:), applied on the GPU at the start of the next frame's command
    // buffer (flushPuts:) -- written straight in from the CPU, a frame still in flight could read some
    // updated and some not (the star count's picture back after its blink, the move-out to the wide
    // edge not yet: one frame at its 4:3 place)
    std::vector<uint8_t> _put_data;
    size_t _put_used, _put_hint;   // (this frame's bytes so far; the last frame's, the size a shared buffer is made for)
    struct PutLease {   // (a shared buffer the puts write straight into: busy from its first put to its frame's GPU end)
        id<MTLBuffer> buffer = nil;
        std::atomic<bool> busy{false};
    };
    std::shared_ptr<PutLease> _put_slots[2], _put_active;
    struct PutOp { id<MTLTexture> __unsafe_unretained tex; MTLRegion r; size_t off, bpr; NSUInteger slice; };
    std::vector<PutOp> _put_ops;
    std::vector<std::vector<uint8_t>> _put_ref;   // (SM64DS_PUT_VERIFY: each op's rows as the caller gave them, for the read-back)
    NSMutableArray *_put_texs;   // (each texture held until its update is sent)   // widescreen: the top screen's side counters, and what is beneath them
    id<MTLTexture> _map_zone;               // the corner map's screen: where only its backdrop shows (TileRefs::zone bit 7)
    int _map_key_screen;                    // the screen drawn as the see-through corner map this frame (-1 none)
    bool _map_key_hard;                     // ... with no soft edge at its frame (the touchless pause's buttons)
    bool _lr_tried;                         // (made, or there is no font to make it from)
    id<MTLTexture> _lr_tex;                 // the message font's L and R button glyphs (touchless star select)
    // a widescreen title menu's or play's margins (ntr::WideMargins): their own pixels (their layers: the layer maps' columns)
    id<MTLTexture> _wm_px[2];
    id<MTLTexture> _wm_pix[2];   // ... and their TileRefs-style pix (bit 13: an edge column carried on -- smoothed down the margin)
    bool _wide2d[2];             // this screen is 16:9 with its backgrounds carried on (the title menus)
    int _wm_m[2];   // ... their columns a side (WideMargins::m)
    bool _wideplay[2];           // this screen (the 3D one, in play) has margins from the 2D too: its edge column, the HUD's counters drawn out there
    // the 2D tile pack's atlas; per screen its summary map, what lies beneath the sprites at its edge columns, and each
    // layer's tiles (an array, a slice a layer slot), TileRefs::lay (a slice each) and pix (tiles2d's TileTex)
    id<MTLTexture> _ui_atlas, _ui_map[2], _ui_under[2], _ui_lmap[2], _ui_llay[2], _ui_lpix[2], _ui_zone[2];
    id<MTLTexture> _ui_atlas8;   // ui_scoped.json's 8x art (png8), 64x64 cells (Tiles2D::kScoped8); nil: none
    id<MTLTexture> _ui_aobj[2];   // the turned sprites drawn whole (tiles2d's TileTex::aobj)
    id<MTLTexture> _ui_lpick[2];  // the minigame cursor's thing's entries, a bit a layer slot (tiles2d's TileTex::lpick)
    // the minigame cursor's halo traced from the thing's hi-res art (compose.mm haloPick): its art's coverage over the
    // halo's box, the nearest covered point (jump flooding, two to swap), the halo and its glow; drawn by drawPointer
    id<MTLRenderPipelineState> _c2d_pick_pipe;
    id<MTLComputePipelineState> _halo_seed, _halo_jfa, _halo_shade;
    id<MTLTexture> _pick_mask, _pick_near[2], _pick_halo, _pick_glow;
    bool _pick_ok;   // this frame's halo is _pick_halo (else drawPointer traces the DS's pixels, as before)
    // the minigame cursor's halo under a window wipe (drawPointer, quad mode 4): only inside the wipe's shape, as the
    // button it is round -- its screen's place (window pixels: x, y, a DS pixel's size) and the wipe's (q.wipe)
    struct { bool on; float x, y, s, type, size; } _halo_wipe;   // (zeroed with the object)
    id<MTLTexture> _ui_patlas, _ui_paltex;                  // the palette pack's atlases; this frame's palettes
    scene::Tiles2D _t2d;   // the 2D layers' tiles resolved to the packs' cells (core/scene/tiles2d)
    HiresPresent _hp;
    bool _have_hp;
    bool _pic_seen;   // the game has given a picture (either path): before it, Touchless shows the main screen alone
@public
    bool _hires, _filter, _pack_on, _materials_on;
    bool _pack_rebuild;   // the pack was switched: the next upload rebuilds every texture
    bool _hdr_target;            // drawing into an extended-range (half float) target
    bool _wide;                  // the 3D screen is 16:9 this frame
    bool _tallw;                 // ... and taller than 16:9 (split screen's 3-4 player quarters: _yscale)
    bool _ultra;                 // ... or wider than 16:9 (split screen's two parts above and below): more to each side and a
                                 // little less up and down than 16:9, the characters the size they are side by side (_xscale, _yscale)
    bool _hplus;                 // ... or wider than 16:9 with Widescreen's Fill (an ultra-wide window, co-op's shared screen,
                                 // 3-4 player quarters, side-by-side halves on a very wide screen): 16:9's height, more to each side
    float _xscale;               // the 3D's clip x factor: 1 (4:3), 0.75 (16:9), less for a view wider than 16:9 (_ultra, _hplus)
    float _wshare;               // the DS picture's 4:3 share of a wide screen's width: 0.75 in 16:9, more in a 16:10 window (wide_shape)
    bool _main_is_top;           // where the game last drew 3D
@public
    session::Input _in;          // the keyboard, the mouse, the controller and its pointer (touch-screen dots): core/session/input.h
    session::Clock _clock;       // the game at the DS's rate (tick): core/session/clock.h
    bool _frozen;             // the game held still (the controller's star/share button, or *): for screenshots
    // split screen (split.h): the lead's own view, and the shared memory seen as buffers and textures
    id<MTLTexture> _split_pic;   // the split screen's own picture, narrower than the window (split_width)
    id<MTLTexture> _split_own;
    // VS as ONE game (netlink_local): a renderer per other player's picture (game_vs_view), this one player 1's;
    // _split_index the part of the window a renderer draws (0 player 1), _hp_addr a picture handed to upload
    GameRenderer *_views[4];
    // co-op's team message over the split window (coop_msg.mm): its own renderer (the box's picture alone), and whether it
    // is up this frame; _keyed2d: this renderer's 2D always composed see-through where only the backdrop is, as a
    // corner map's (the message view's)
    GameRenderer *_msg_view;
    // the space between a minigame's two screens (mg_gap.mm): what moves there, and the screens' scenery where the game
    // has none between them -- a renderer each; the frame the first has, whether there is one now, the second's picture
    // (both screens, one over the other), the pixels it was made from and its size as made
    GameRenderer *_gap_view, *_gap_field;
    id<MTLRenderPipelineState> _gap_pipe;
    id<MTLTexture> _gap_tex;
    std::vector<uint8_t> _gap_was;
    uint32_t _gap_frame;
    bool _gap_up, _gap_own, _gap_new;   // (_gap_own: the game's own field there; _gap_new: the scenery's picture to draw)
    uint32_t _gap_scene, _gap_have;     // (whose scenery _gap_was is, and which screens' of it)
    int _gap_board, _gap_city;          // (the space's own rows are in the scenery's picture: 1 Pinball's board, 2 Trampoline's city and where
                                        //  its bare row is: rt sm64ds_gap_city)
    float _gap3d;                       // the 3D games' (their two screens in turn): their 3D drawn on into the space, its DS rows; 0 not
    float _gap3d_h;                       // (... its screen's own height in the window)
    id<MTLTexture> _pair_tex;           // ... both screens and the space, whole, of one pair of turns (mg_gap.mm keepPair), the frame it
    uint32_t _pair_at;                  // was made on, and the window as composed
    float _win_w, _win_h;
    // ... each frame both screens, of one moment (mg_gap.mm takeTurn): the other one's own renderer, drawn before the step, and
    // whose it is (its places on the window and the scenery's picture are that one's)
    GameRenderer *_turn;
    __weak GameRenderer *_turn_of;
    bool _gap3d_quad;                   // (... that whole picture being drawn, the 2D a band of it: band2d)
    int _gap_scr;                       // (the one screen its picture is, -1 both)
    int _gap_part;                      // (in those two: 1 what moves, 2 the scenery -- both screens, placed as in _gap_tex)
    bool _msg_up, _keyed2d, _key_smooth;   // (_key_smooth: ... and without hi-res art its pixels smooth: the counters')
    // co-op's counters in split screen (coop_hud.mm): their sheet's own renderer, what it shows, its height as composed
    GameRenderer *_hud_view;
    std::array<uint32_t, 13> _hud_key;
    int _hud_h;
    int _split_index;
    float _line_off[2];   // co-op's moving split line: this picture's 3D slid (its share of the picture), its player in its half
    bool _part_dirty;            // (a part's renderer: a new picture to draw)
    uint32_t _hp_addr;
    GuestSnap _gsnap;            // (a part's renderer: its picture's arrays, built on another core)
    // (a part's renderer built beside the others: what its build and hand-off read of the game, taken on the game's
    //  thread -- the game is one DS, its code never run on two threads at once: see uploadViews)
    bool _handoff_after;         // its captureHandoff runs once the builds are back, not inside its build
    bool _hide_ahead;            // its game_cam_hidden_alpha taken before the build (_hide_alpha_v)
    uint32_t _hide_alpha_v;
    // (player 1's renderer, its 3D built beside the other parts' game passes: upload's overlap)
    bool _present_taken;         // game_present_hires called already this upload: _hp_addr its answer (0 or not)
    struct HeadGate *_head_gate; // uploadHires tells the game's thread its head is done here (globals, 2D, packs)
    const uint8_t *_hw2d;        // its 2D's DS hardware memory (VRAM, palettes, OAM, I/O), copied before the passes: its 2D
                                 // goes on beside them (uploadBeside; null: the game's own, live)
    uint32_t _pack_gen_seen, _ui_gen_seen;
    @public bool _vs_colours_due;   // (test runs: SM64DS_VS_COLOURS_DELAY reached)
    MTLPixelFormat _out_format;   // the format its pipelines draw into (split screen renders a view in it)
    id<MTLTexture> _coop_kept, _coop_fading;   // co-op's last frame, kept to fade from when the screen changes shape
    bool _tall;                   // the main view is taller than 4:3 in play (g_view_tall)
    float _own_aspect[2];         // each screen's picture shape as this renderer's last upload found it (g_aspect is player 1's alone)
    bool _tall_ok, _wide_ok;      // what the last upload knew for the game's view shape (viewTallFor): a tall view allowed
                                  // (widescreen, play, the main screen, one screen); the wide picture before a tall view
    float _view_aspect;           // the last drawn view's width / height
    float _yscale;                // the 3D's clip y factor (1, or a tall view's aspect / (4:3))
    float _yshift;                // ... and its slide (scene::clip_y): the wide halves above and below's lens shift, else 0
    int _draw_w, _draw_h;         // the window's drawable (split screen's lead: its part's shape from it)
    int _map_ext[4];              // the corner map's picture on the touch screen (DS pixels x0 y0 x1 y1), the furthest seen this level
    int _map_ext_level;           // ... in this sublevel (-1 none yet)
    bool _pending2d;                            // native: the game composed a DS step's 2D, not uploaded yet
    double _fps_t;
    unsigned _fps_n;
    // The render thread (single-view play): the hand-off of a picture -- the 2D's puts, the 3D's encode, the composition,
    // its present -- on its own thread while the main thread goes on to the game's next step; the next build (upload)
    // waits for it (renderWait). SM64DS_NO_RENDER_THREAD: on the main thread, as before
    std::unique_ptr<plat::Queue> _render_q;   // the render thread (renderThreaded)
    double _render_ms;            // the last hand-off's CPU time (for pace)
    bool _shot_hold;              // (batch shots: the game holds this picture -- the last one repeated)
}
@end

@interface GameRenderer (Readback)   // renderer/metal/readback.mm
- (bool)shotTo:(const std::string &)path width:(int)W height:(int)H;
- (bool)shotRender:(const std::string &)path width:(int)W height:(int)H;
@end


@interface GameRenderer (WorldFx)   // renderer/metal/world_fx.mm
- (int)weatherStage;
- (void)gatherFlutters;
- (void)dropLeaves:(float)now;
- (void)drawGrass:(id<MTLRenderCommandEncoder>)enc;
- (void)drawSuperStar:(id<MTLRenderCommandEncoder>)enc;
- (void)drawSlidePortal:(id<MTLRenderCommandEncoder>)enc;
- (void)drawAmmoCards:(id<MTLRenderCommandEncoder>)enc;
- (void)drawWaterShadows:(id<MTLRenderCommandEncoder>)enc;
- (void)drawBursts:(id<MTLRenderCommandEncoder>)enc;
- (void)drawBubbles:(id<MTLRenderCommandEncoder>)enc;
- (void)drawWeather:(id<MTLRenderCommandEncoder>)enc;
@end


@interface GameRenderer (Upload)   // renderer/metal/upload.mm
- (void)captureHandoff;
- (void)upload;
- (uint32_t)viewTallFor:(float)aspect;
- (uint32_t)viewPartFor:(float)aspect;
- (void)coopPartsChanged;
- (void)uploadHires;
- (void)loadUiPack;
- (void)makeUiMaps;
- (void)loadUiPackFresh;
- (void)loadUiPackFresh_;
- (void)put:(id<MTLTexture>)tex region:(MTLRegion)r bytes:(const void *)bytes bytesPerRow:(NSUInteger)bpr;
- (void)flushPuts:(id<MTLCommandBuffer>)cb;
- (void)uploadHud;
- (void)uploadTiles;
- (void)uploadFx2D:(const uint8_t *)mem;
- (void)putTile:(scene::TileTex)t layer:(int)k screen:(int)s rect:(scene::Rect)rc bytes:(const void *)bytes bytesPerRow:(size_t)bpr;
- (void)dropPackCaches;
- (void)togglePack;
- (id<MTLSamplerState>)samplerFor:(uint32_t)wrap;
- (void)prescale:(id<MTLCommandBuffer>)cb;
- (void)put:(id<MTLTexture>)tex region:(MTLRegion)r slice:(NSUInteger)slice bytes:(const void *)bytes bytesPerRow:(NSUInteger)bpr;
- (void)put:(id<MTLTexture>)tex region:(MTLRegion)r slice:(NSUInteger)slice bytes:(const void *)bytes bytesPerRow:(NSUInteger)bpr
   rowBytes:(NSUInteger)rb;
- (void)hiddenScreens:(bool *)skip;
@end


@interface GameRenderer (Pass3DVoid)   // renderer/metal/pass3d_void.mm
- (void)countVoid;
- (void)measureVoid;
@end

@interface GameRenderer (Pass3D)   // renderer/metal/pass3d.mm, its steps' files beside it
- (void)render3D:(id<MTLCommandBuffer>)cb width:(int)out_w height:(int)out_h;
- (Box)gap3DBox:(Box)b;
- (void)drawScreen:(id<MTLRenderCommandEncoder>)enc index:(int)i box:(const Box &)box width:(float)W height:(float)H;
- (void)keepAltPicture:(id<MTLCommandBuffer>)cb width:(int)w height:(int)h;
- (void)worldSoft:(id<MTLCommandBuffer>)cb;
@end


@interface GameRenderer (Pipelines)   // renderer/metal/pipelines.mm
- (instancetype)initWithDevice:(id<MTLDevice>)device format:(MTLPixelFormat)format;
// figures: a minigame figures' renderer (mg3d.mm): the 3D layer's shading built for their orthographic view
- (instancetype)initWithDevice:(id<MTLDevice>)device format:(MTLPixelFormat)format figures:(BOOL)figures;
@end


@interface GameRenderer (Compose)   // renderer/metal/compose.mm
- (Box)threeDBox:(float)W height:(float)H;
- (void)bloom2D:(id<MTLCommandBuffer>)cb screen:(int)i texelsPerDS:(float)ppd;
- (void)shadow2D:(id<MTLCommandBuffer>)cb screen:(int)i texelsPerDS:(float)ppd;
- (void)match2D:(id<MTLCommandBuffer>)cb;
- (void)compose2D:(id<MTLCommandBuffer>)cb width:(float)W height:(float)H;
- (void)haloPick:(id<MTLCommandBuffer>)cb screen:(int)i scale:(float)sc;
- (bool)band2d:(const Box &)b ow:(float *)ow tx:(float *)tx ty:(float *)ty;   // (compose.mm: a part's 2D band, above and below)
- (int)hintKind;
- (float)hintBand:(float)W height:(float)H above:(float *)above;
- (Placement)placement:(float)W height:(float)H0;
- (Layout)minigameLayout:(float)W height:(float)H;
- (bool)mainIsTop;
- (void)quad:(id<MTLRenderCommandEncoder>)enc box:(Box)b tex:(id<MTLTexture>)t color:(const float *)c width:(float)W height:(float)H;
- (void)quad:(id<MTLRenderCommandEncoder>)enc box:(Box)b tex:(id<MTLTexture>)t color:(const float *)c width:(float)W height:(float)H mode:(int)mode;
- (void)quad:(id<MTLRenderCommandEncoder>)enc box:(Box)b tex:(id<MTLTexture>)t color:(const float *)c width:(float)W height:(float)H mode:(int)mode screen:(int)screen;
- (void)encode:(id<MTLRenderCommandEncoder>)enc width:(float)W height:(float)H;
- (void)drawSettingsMenu:(id<MTLRenderCommandEncoder>)enc width:(float)W height:(float)H;
@end


@interface GameRenderer (Figure)   // renderer/metal/figure.mm
- (id<MTLTexture>)drawFigure:(id<MTLCommandBuffer>)cb figures:(const scene::FigureFrame &)f screen:(int)i scale:(float)scale;
@end

@interface GameRenderer (Mg3D)   // renderer/metal/mg3d.mm
- (id<MTLTexture>)figure3D:(id<MTLCommandBuffer>)cb figures:(const scene::FigureFrame &)f screen:(int)i width:(int)w height:(int)h;
@end

@interface GameRenderer (Ui)   // renderer/metal/ui.mm
- (void)drawSuperMapGlow:(id<MTLRenderCommandEncoder>)enc box:(Box)b width:(float)W height:(float)H;
- (void)drawSuperBanner:(id<MTLRenderCommandEncoder>)enc picture:(const Box &)view width:(float)W height:(float)H;
- (void)drawPauseButtons:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p screen:(int)i width:(float)W height:(float)H;
- (void)drawShoulderGlyphs:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H;
- (void)drawRulesPrompt:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H;
- (void)drawPressPrompt:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H;
- (bool)mgGlow;
- (bool)menuGlow;
- (void)drawPointer:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H;
- (void)drawMgControls:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H;
- (id<MTLTexture>)coursePainting:(int)k;
- (void)drawCourseSelect:(id<MTLRenderCommandEncoder>)enc width:(float)W height:(float)H;
- (void)drawCourseTouch:(id<MTLRenderCommandEncoder>)enc box:(const Box &)screen width:(float)W height:(float)H;
- (void)yoshiHeads:(float (*)[2])at ok:(bool *)ok width:(float)W height:(float)H;
- (void)drawFigureTags:(id<MTLRenderCommandEncoder>)enc width:(float)W height:(float)H;
- (void)drawYoshiTags:(id<MTLRenderCommandEncoder>)enc width:(float)W height:(float)H;
@end


@interface GameRenderer (Split)   // renderer/metal/split.mm
- (float)overlayFade;
- (void)drawCoopQuarter:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H;
// (MAP_HEAD: a head's height on the shared map, DS dots -- by the map's scale, not its picture's size: a small room's map
//  had them as specks)
#define MAP_HEAD 15.4f
- (void)drawMapPlayers:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt box:(const Box &)b size:(float)hh alpha:(float)a heads:(bool)heads;
- (bool)splitMapBox:(int)W height:(int)H box:(Box *)out picture:(float *)pic;
- (bool)splitMapBox:(int)W height:(int)H index:(int)k box:(Box *)out picture:(float *)pic;
- (int)splitMapCount:(int)W height:(int)H;
- (void)drawSplitLines:(id<MTLRenderCommandEncoder>)enc width:(int)W height:(int)H;
- (void)drawSplitMap:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H;
- (void)coopLabels:(id<MTLRenderCommandEncoder>)enc part:(int)lead x:(float)x y:(float)y w:(float)w h:(float)h small:(bool)small;
- (void)drawCoopPies:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt part:(const float *)part;
- (void)drawPie:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt health:(int)hp x:(float)cx y:(float)cy height:(float)ph ds:(float)ds fade:(float)k;
- (void)hudShadow:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt tex:(id<MTLTexture>)t x:(float)x y:(float)y w:(float)w h:(float)h ds:(float)ds fade:(float)k;
- (void)drawSplitHud:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H;
- (void)drawVsPause:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H;
- (id<MTLRenderPipelineState>)splitPipe:(MTLPixelFormat)fmt;
- (id<MTLRenderPipelineState>)splitPipe:(MTLPixelFormat)fmt blend:(bool)blend;
- (id<MTLRenderPipelineState>)splitPipe:(MTLPixelFormat)fmt blend:(bool)blend faded:(bool)faded;
- (void)uploadViews;
- (bool)viewsDue:(const HiresPresent *)h;
- (void)renderPart:(id<MTLCommandBuffer>)cb width:(int)w height:(int)h;
- (void)splitOwn:(id<MTLCommandBuffer>)cb width:(int)W height:(int)H;
- (void)lineStep:(int)W height:(int)H;
- (void)splitCompose:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H;
- (id<MTLRenderPipelineState>)linePipe:(MTLPixelFormat)fmt;
- (void)coopFade:(id<MTLCommandBuffer>)cb target:(id<MTLTexture>)t width:(float)W height:(float)H;
- (void)drawSplit:(MTKView *)view;
- (void)drawSplitParts:(id<MTLCommandBuffer>)cb pass:(MTLRenderPassDescriptor *)pd format:(MTLPixelFormat)fmt width:(int)W height:(int)H;
- (void)drawBattlePart:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt player:(int)p battle:(uint32_t)bt weapon:(uint32_t)wp
                  part:(const float *)part picture:(const float *)pic left:(bool)left top:(bool)at_top scale:(float)u ds:(float)ds fade:(float)k;
- (void)drawBattleAlone:(id<MTLRenderCommandEncoder>)enc picture:(const Box &)view width:(float)W height:(float)H;
- (bool)splitShown;
@end


@interface GameRenderer (CoopMsg)   // renderer/metal/coop_msg.mm
- (void)uploadCoopMsg;
- (void)uploadMgGap;
- (void)gapPrep:(id<MTLCommandBuffer>)cb placement:(const Placement &)p;
- (void)keepPair:(id<MTLCommandBuffer>)cb;
- (void)startTurns;                            // (the window's renderer: both screens each step from now on)
- (bool)turnFresh;
- (int)turnScreen;                             // (the one screen of the two this picture's 2D is wanted for, -1 both)
- (void)keepTurns:(id<MTLCommandBuffer>)cb;
- (bool)drawPair:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H;
- (void)gap3DAcross:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H;
- (void)drawMgGap:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H;
- (void)coopMsgPrep:(id<MTLCommandBuffer>)cb width:(int)W height:(int)H;
- (Box)coopMsgBox:(int)W height:(int)H half:(int *)half;
- (void)drawCoopMsg:(id<MTLRenderCommandEncoder>)enc width:(int)W height:(int)H;
- (GameRenderer *)own2DView;                    // a renderer for a picture of the game's 2D on its own
- (void)takeOwn2D:(const HiresPresent *)hp;     // ... (sent to it) such a picture taken in
@end

@interface GameRenderer (CoopHud)   // renderer/metal/coop_hud.mm
- (void)uploadCoopHud;
- (void)coopHudPrep:(id<MTLCommandBuffer>)cb width:(int)W height:(int)H;
- (bool)coopHudReady;
- (void)drawCoopHudCell:(id<MTLRenderCommandEncoder>)enc cell:(int)i value:(int)value x:(float)x y:(float)y fade:(float)k width:(int)W height:(int)H;
- (void)drawCoopTeam:(id<MTLRenderCommandEncoder>)enc team:(uint32_t)team x:(float)x y:(float)y centre:(bool)centre fade:(float)k width:(int)W height:(int)H;
- (void)drawRowsLives:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H
                rects:(const int (*)[4])r fade:(float)k on:(bool)on;
@end


@interface GameRenderer (Frame) <MTKViewDelegate>   // renderer/metal/frame.mm
- (void)mtkView:(MTKView *)view drawableSizeWillChange:(CGSize)size;
- (void)renderView:(id<MTLTexture>)target width:(int)W height:(int)H commandBuffer:(id<MTLCommandBuffer>)cb;
- (void)gpuNote:(const char *)kind;
- (void)pace:(MTKView *)view cb:(id<MTLCommandBuffer>)cb cpuFrom:(double)t0;
- (void)splitPaceHook:(id<MTLCommandBuffer>)cb;   // split screen's pacing: a split picture's GPU time, when it has run
- (void)splitPaceCpu;                            // ... its CPU time, before the window's drawable
- (void)renderWait;
- (bool)renderThreaded;
- (void)drawThreaded:(MTKView *)view from:(double)t0;
- (void)drawInMTKView:(MTKView *)view;
- (void)countFps:(MTKView *)view now:(double)now;
@end


@interface GameRenderer (Session)   // renderer/metal/session_host.mm
- (void)settingChanged:(const char *)key;
- (void)mgPointer:(double)dt rx:(float)rx ry:(float)ry lx:(float)lx ly:(float)ly;
- (bool)mgBand:(double)dt r2:(bool)r2 a:(bool)a dpad:(uint32_t)dpad sx:(float)sx sy:(float)sy;
- (bool)batchPointer:(int)rx ry:(int)ry touch:(bool)touch a:(bool)a dpad:(uint32_t)dpad x:(int *)x y:(int *)y;
- (void)pollController:(double)dt;
- (BOOL)mousePress;   // a click off the touch screen (session::Input::mouse_press)
- (BOOL)touchAt:(NSPoint)pt width:(float)W height:(float)H x:(int *)x y:(int *)y;
- (void)toggleFreeze;
- (void)noteSpot;
- (void)tick;
- (void)coopJoinPads;
- (void)vsHowtoCheck;
- (void)vsPausePads;
- (void)vsPausePick;
- (void)coopBoardWatch;
- (bool)haveFrame;
- (const HiresPresent *)shownFrame;
- (void)vsAsk:(bool)batch;
- (void)vsColoursTest:(bool)batch;
- (void)vsApply:(VsChoice)c batch:(bool)batch;
- (int)splitProbe:(bool)shown rate:(int)rate;   // split screen's pacing (rate: the window's now): the window's rate (0: as it is)
@end

@interface GameRenderer (App)   // platform/apple/mac_app.mm
- (void)runAddonAction:(const std::string &)k;
- (void)startClock;
@end

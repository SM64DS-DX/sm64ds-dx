// SM64DS Metal viewer: the recompiled game code (guest_vm) supplies world-space
// triangles and textures every frame; this host projects them at any
// resolution, filters textures properly and traces sun shadows with Metal ray
// queries against an acceleration structure rebuilt from the same triangles.
//
// Controls:  drag = orbit, scroll = zoom, WASD/arrows = move Mario,
//            1 = shadows off/hard/soft, 2 = nearest/trilinear+aniso,
//            space = jump, P = pause, [ ] = sun azimuth, - = = sun elevation
// Batch:     --shot out.png [--frames N] renders, saves a PNG and exits;
//            --move FX,FZ holds a direction (camera-relative, like WASD) and
//            --jump N1,N2,... jumps on those frames, for scripted contact tests.
#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#import <Metal/Metal.h>
#import <MetalKit/MetalKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <simd/simd.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "guest_vm.h"

namespace {

struct GpuVertex { float px, py, pz, u, v; uint32_t bgra; };
static_assert(sizeof(GpuVertex) == 24, "matches shaders.metal Vertex");

struct Uniforms {
    simd_float4x4 view_proj;
    simd_float4 cam_pos, sun_dir, sun_color;
    float ambient;
    uint32_t shadows, frame;
    float sun_radius;
    simd_float4x4 inv_proj;
    simd_float2 screen, pad;
};
struct DrawParams { float poly_alpha; uint32_t textured, alpha_test, unlit; };

struct Options {
    uint32_t stage = 1765, kcl = 1763, mario = 0, anim = 0;   // 0: the player's own assets (arc0)
    // Bob-omb Battlefield's entrance 0 -- Mario's spawn -- read out of the level
    // overlay (overlay 14, LVL_Overlay record at +0x2294, entrance category 1):
    // (-6225, 1700, 6353) gameplay units facing rotY 0x6000 (135 deg). Gameplay
    // units are 8x the drawn level's (the KCL scale), and the 1700 is the
    // drop-in height; ground snapping lands him on the grass.
    float mario_x = -6225.0f / 8, mario_z = 6353.0f / 8, mario_angle = 135;
    float yaw = -45, pitch = 16, dist = 70;   // behind him, looking where he faces
    float sun_az = 40, sun_el = 48;
    int shadows = 2, filter = 1;
    std::string shot;
    std::string scene = SM64DS_REPO_ROOT "/build/viewer/bob_scene.tsv";
    int star = 1;
    int eye_space = 1;            // debug: 0 = identity guest camera (world space)                 // mission: objects whose star filter is 0 or this
    int frames = 60;
    float move_x = 0, move_z = 0;    // --move: a held direction, -1..1
    std::vector<int> jumps;          // --jump: frames on which to press jump
};
Options g_opt;

simd_float4x4 look_at(simd_float3 eye, simd_float3 at, simd_float3 up) {
    const simd_float3 f = simd_normalize(at - eye);
    const simd_float3 s = simd_normalize(simd_cross(f, up));
    const simd_float3 u = simd_cross(s, f);
    simd_float4x4 m = matrix_identity_float4x4;
    m.columns[0] = simd_make_float4(s.x, u.x, -f.x, 0);
    m.columns[1] = simd_make_float4(s.y, u.y, -f.y, 0);
    m.columns[2] = simd_make_float4(s.z, u.z, -f.z, 0);
    m.columns[3] = simd_make_float4(-simd_dot(s, eye), -simd_dot(u, eye), simd_dot(f, eye), 1);
    return m;
}

simd_float4x4 perspective(float fovy, float aspect, float zn, float zf) {
    const float y = 1.0f / std::tan(fovy * 0.5f), x = y / aspect, z = zf / (zn - zf);
    simd_float4x4 m{};
    m.columns[0] = simd_make_float4(x, 0, 0, 0);
    m.columns[1] = simd_make_float4(0, y, 0, 0);
    m.columns[2] = simd_make_float4(0, 0, z, -1);
    m.columns[3] = simd_make_float4(0, 0, z * zn, 0);
    return m;
}

struct TexEntry {
    id<MTLTexture> tex;
    bool cutout = false;        // has fully clear texels -> alpha test
    bool translucent = false;   // has partial alpha -> blend pass
    bool casts = true;          // shadow caster: opaque, or only a few clear texels
};

struct Group {                  // one draw call
    uint32_t tex = 0, sampler = 0, pass = 0, alpha5 = 31;
    std::vector<GpuVertex> verts;
};

}  // namespace

@interface Renderer : NSObject <MTKViewDelegate>
- (instancetype)initWithView:(MTKView *)view vm:(GuestVM *)vm;
- (void)key:(unsigned short)code chars:(NSString *)chars down:(BOOL)down;
- (void)dragBy:(NSPoint)delta;
- (void)zoomBy:(CGFloat)delta;
@end

@implementation Renderer {
    MTKView *_view;
    GuestVM *_vm;
    id<MTLDevice> _device;
    id<MTLCommandQueue> _queue;
    id<MTLRenderPipelineState> _opaque, _blend;
    id<MTLDepthStencilState> _depthWrite, _depthRead, _depthEqual;
    id<MTLRenderPipelineState> _prepass, _prepassCutout;
    id<MTLComputePipelineState> _maskPipe;
    id<MTLTexture> _depthResolved, _mask;
    id<MTLSamplerState> _samplers[2][16];
    id<MTLAccelerationStructure> _accel;
    id<MTLBuffer> _scratch;
    std::vector<TexEntry> _texes;       // index id - 1
    dispatch_semaphore_t _inflight;
    bool _rt;

    float _yaw, _pitch, _dist, _sunAz, _sunEl;
    simd_float3 _mario;
    float _marioAngle;
    bool _keys[256];
    bool _paused;
    bool _moving;
    // Mario's own motion (drawn units per frame; gameplay units are 8x): the
    // player class is not hosted, so the host does his jump, fall and
    // knockback, and the actors' verdicts arrive in the guest frame
    float _vy;
    bool _air, _jumpQueued;
    simd_float3 _knock;
    simd_float3 _floorN;        // unit normal of the floor under him (guest's ground ray)
    simd_float3 _slide;         // slide velocity, drawn units per tick
    bool _sliding;
    // 30 Hz ticks, 60 Hz frames: Mario's position at the last two ticks (the
    // camera follows the blend of them), his run speed, the held direction,
    // and the last view (the next tick's actors cull and face against it)
    simd_float3 _prevTick, _curTick, _wish;
    float _speed;
    simd_float4x4 _lastV;
    bool _haveV;
    int _floorClass;            // CLPS floor class under him
    int _stun, _invuln, _coins, _health, _stomps, _hits;
    CFTimeInterval _waitStart;
    int _shadows, _filter;
    uint32_t _frame;
    CFTimeInterval _fpsT0;
    int _fpsFrames;
}

- (instancetype)initWithView:(MTKView *)view vm:(GuestVM *)vm {
    if (!(self = [super init])) return nil;
    _view = view;
    _vm = vm;
    _device = view.device;
    _queue = [_device newCommandQueue];
    _inflight = dispatch_semaphore_create(1);
    _rt = _device.supportsRaytracing && _device.supportsRaytracingFromRender;
    _yaw = g_opt.yaw; _pitch = g_opt.pitch; _dist = g_opt.dist;
    _sunAz = g_opt.sun_az; _sunEl = g_opt.sun_el;
    _mario = simd_make_float3(g_opt.mario_x, 0, g_opt.mario_z);
    _marioAngle = g_opt.mario_angle * (float)M_PI / 180;
    _shadows = _rt ? g_opt.shadows : 0;
    _filter = g_opt.filter;
    std::memset(_keys, 0, sizeof _keys);
    _health = 8;
    _floorN = simd_make_float3(0, 1, 0);
    _prevTick = _curTick = _mario;
    std::printf("viewer: %s, ray tracing from render: %s\n", _device.name.UTF8String, _rt ? "yes" : "no");

    NSString *dir = [[NSBundle mainBundle].executablePath stringByDeletingLastPathComponent];
    NSString *src = [NSString stringWithContentsOfFile:[dir stringByAppendingPathComponent:@"shaders.metal"]
                                              encoding:NSUTF8StringEncoding error:nil];
    NSError *err = nil;
    MTLCompileOptions *co = [MTLCompileOptions new];
    co.languageVersion = MTLLanguageVersion3_1;
    id<MTLLibrary> lib = [_device newLibraryWithSource:src options:co error:&err];
    if (!lib) { std::fprintf(stderr, "shader compile failed: %s\n", err.localizedDescription.UTF8String); exit(1); }

    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"vs_main"];
    pd.fragmentFunction = [lib newFunctionWithName:@"fs_main"];
    pd.colorAttachments[0].pixelFormat = view.colorPixelFormat;
    pd.depthAttachmentPixelFormat = view.depthStencilPixelFormat;
    pd.rasterSampleCount = view.sampleCount;
    _opaque = [_device newRenderPipelineStateWithDescriptor:pd error:&err];
    pd.colorAttachments[0].blendingEnabled = YES;
    pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
    pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
    pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    _blend = [_device newRenderPipelineStateWithDescriptor:pd error:&err];
    // depth-only prepass for opaque geometry: the shading pass then runs (and
    // traces shadow rays) once per visible pixel instead of once per layer
    pd.colorAttachments[0].blendingEnabled = NO;
    pd.colorAttachments[0].writeMask = MTLColorWriteMaskNone;
    pd.fragmentFunction = nil;
    _prepass = [_device newRenderPipelineStateWithDescriptor:pd error:&err];
    pd.fragmentFunction = [lib newFunctionWithName:@"fs_prepass_cutout"];
    _prepassCutout = [_device newRenderPipelineStateWithDescriptor:pd error:&err];
    _maskPipe = [_device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"shadow_mask"] error:&err];
    if (!_maskPipe) { std::fprintf(stderr, "shadow_mask: %s\n", err.localizedDescription.UTF8String); exit(1); }
    if (!_opaque || !_blend) { std::fprintf(stderr, "pipeline: %s\n", err.localizedDescription.UTF8String); exit(1); }

    MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
    dd.depthCompareFunction = MTLCompareFunctionLess;
    dd.depthWriteEnabled = YES;
    _depthWrite = [_device newDepthStencilStateWithDescriptor:dd];
    dd.depthWriteEnabled = NO;
    _depthRead = [_device newDepthStencilStateWithDescriptor:dd];
    dd.depthCompareFunction = MTLCompareFunctionLessEqual;
    _depthEqual = [_device newDepthStencilStateWithDescriptor:dd];

    // TEXIMAGE_PARAM bits 16..19: repeat S, repeat T, flip S, flip T.
    for (int f = 0; f < 2; ++f)
        for (int bits = 0; bits < 16; ++bits) {
            MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new];
            auto mode = [](bool repeat, bool flip) {
                return !repeat ? MTLSamplerAddressModeClampToEdge
                               : flip ? MTLSamplerAddressModeMirrorRepeat : MTLSamplerAddressModeRepeat;
            };
            sd.sAddressMode = mode(bits & 1, bits & 4);
            sd.tAddressMode = mode(bits & 2, bits & 8);
            if (f) {
                sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear;
                sd.mipFilter = MTLSamplerMipFilterLinear;
                sd.maxAnisotropy = 16;
            } else {
                sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterNearest;
                sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
            }
            _samplers[f][bits] = [_device newSamplerStateWithDescriptor:sd];
        }
    _fpsT0 = CACurrentMediaTime();
    return self;
}

- (void)uploadTextures:(uint32_t)count encoder:(id<MTLBlitCommandEncoder>)blit {
    while (_texes.size() < count) {
        const uint32_t id = (uint32_t)_texes.size() + 1;
        uint32_t w = 0, h = 0;
        const uint32_t *px = _vm->texture(id, w, h);
        TexEntry e;
        if (px && w && h) {
            MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                          width:w height:h mipmapped:YES];
            td.usage = MTLTextureUsageShaderRead;
            e.tex = [_device newTextureWithDescriptor:td];
            [e.tex replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:px bytesPerRow:w * 4];
            [blit generateMipmapsForTexture:e.tex];
            uint32_t clear = 0;
            for (uint32_t i = 0; i < w * h; ++i) {
                const uint32_t a = px[i] >> 24;
                if (a == 0) { e.cutout = true; ++clear; }
                else if (a < 255) e.translucent = true;
            }
            // Mario's skin, cap and clothes carry a few clear texels (eye and
            // emblem cut-outs); fences and flower decals are mostly holes. Until
            // shadow rays alpha-test, only the former cast.
            e.casts = !e.translucent && clear * 4 < w * h;
        }
        _texes.push_back(e);
    }
}

- (simd_float3)sunDir {
    const float az = _sunAz * (float)M_PI / 180, el = _sunEl * (float)M_PI / 180;
    return simd_normalize(simd_make_float3(std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az)));
}

// Mario's motion constants, in drawn units (gameplay / 8) per 60 Hz frame:
// the player's jump speed (42), gravity (4) and terminal fall (75).
// Per 30 Hz tick, in drawn units (gameplay / 8), the game's own numbers: run
// speed cap 40 (ScaleByCharFactor(0x28000) in the player's walk), jump 42,
// gravity 4, terminal fall 75.
static const float kRun = 40.0f / 8, kRunAccel = 3.0f / 8, kRunDecel = 8.0f / 8;
static const float kJump = 42.0f / 8, kGravity = 4.0f / 8, kFallMax = 75.0f / 8;
// The player's slope rules, per CLPS floor class (daPly_c::mFloorClass):
//   too steep to walk when normal Y <= this (d_a_ply_methods.cpp, the
//   function after func_ov002_020c0cbc); 0 = never: the non-slip classes
//   1 and 2; class 5 is always a slide (mSlideType)
static float steep_y(int cls) {
    switch (cls) {
    case 1: case 2: return 0.0f;
    case 3: return 0xf04 / 4096.0f;
    case 4: return 0xfc1 / 4096.0f;
    case 5: return 2.0f;                          // any floor at all
    default: return 0xc9b / 4096.0f;              // cos 38 deg
    }
}
//   slide acceleration downhill x the normal's horizontal length, per tick
//   (func_ov002_020f02c8), in drawn units
static float slide_accel(int cls) {
    switch (cls) {
    case 4: case 5: return 0xa000 / 4096.0f / 8;
    case 3: return 0x8000 / 4096.0f / 8;
    case 1: case 2: return 0x5000 / 4096.0f / 8;
    default: return 0x7000 / 4096.0f / 8;
    }
}
//   speed kept per tick while sliding (func_ov002_020f030c)
static float slide_keep(int cls) {
    switch (cls) {
    case 4: case 5: return 0xfae / 4096.0f;
    case 3: return 0xf5c / 4096.0f;
    default: return 0xeb8 / 4096.0f;
    }
}

// Every displayed frame: what the player is asking for.
- (void)readInput {
    float fx = g_opt.move_x, fz = g_opt.move_z;
    if (_keys[13] || _keys[126]) fz += 1;   // W / up
    if (_keys[1] || _keys[125]) fz -= 1;    // S / down
    if (_keys[0] || _keys[123]) fx -= 1;    // A / left
    if (_keys[2] || _keys[124]) fx += 1;    // D / right
    for (int j : g_opt.jumps) if (j == (int)_frame) _jumpQueued = true;
    _wish = simd_make_float3(0, 0, 0);
    if (fx != 0 || fz != 0) {
        const float yaw = _yaw * (float)M_PI / 180;
        const simd_float3 fwd = simd_make_float3(-std::sin(yaw), 0, -std::cos(yaw));
        const simd_float3 right = simd_make_float3(std::cos(yaw), 0, -std::sin(yaw));
        _wish = simd_normalize(fwd * fz + right * fx);
    }
}

// One 30 Hz tick of Mario's own motion (the player class is not hosted yet):
// where he tries to go before the guest's collision has its say.
- (void)physicsTick {
    if (_jumpQueued && !_air && _stun == 0) { _vy = kJump; _air = true; }
    _jumpQueued = false;
    simd_float3 wish = _wish;
    // knocked back: no control until it wears off
    if (_stun > 0) {
        --_stun;
        _mario += _knock;
        _knock *= 0.88f;
        wish = simd_make_float3(0, 0, 0);
    }
    if (_air) {
        _mario.y += _vy;
        _vy = std::fmax(_vy - kGravity, -kFallMax);
    }
    // too steep to stand on: slide down it, no walking until it levels out
    _sliding = !_air && _floorN.y > 0 && _floorN.y <= steep_y(_floorClass);
    if (_sliding) {
        const simd_float2 h = simd_make_float2(_floorN.x, _floorN.z);   // points downhill
        const float hl = simd_length(h);
        if (hl > 1e-4f) {
            const simd_float2 dir = h / hl;
            _slide += simd_make_float3(dir.x, 0, dir.y) * (slide_accel(_floorClass) * hl);
            _marioAngle = std::atan2(dir.x, dir.y);
        }
        _slide *= slide_keep(_floorClass);
        wish = simd_make_float3(0, 0, 0);
        _speed = 0;
    } else if (!_air) {
        _slide *= 0.6f;                // back on walkable ground: scrub it off
        if (simd_length(_slide) < 0.05f) _slide = simd_make_float3(0, 0, 0);
    }
    _mario += _slide;
    if (simd_length(wish) > 0) {
        _speed = std::fmin(kRun, _speed + kRunAccel);
        _marioAngle = std::atan2(wish.x, wish.z);
        _moving = true;
    } else {
        _speed = std::fmax(0.0f, _speed - kRunDecel);
        _moving = _speed > 0;
    }
    _mario += simd_make_float3(std::sin(_marioAngle), 0, std::cos(_marioAngle)) * _speed;
}

// The guest's verdicts: where the ground is, and what the actors did to Mario.
- (void)applyFrame:(const guest::ViewerFrame *)f {
    // the level's walls: where the player's mesh collider let him go
    _mario.x = f->mario_xz[0] / 4096.0f;
    _mario.z = f->mario_xz[1] / 4096.0f;
    const float ground = f->mario_ground_y / 4096.0f;
    if (_air) {
        if (_mario.y <= ground && _vy <= 0) { _mario.y = ground; _air = false; _vy = 0; }
    } else if (f->mario_on_ground && ground < _mario.y - 6.0f) {
        _air = true; _vy = 0;          // walked off a ledge: fall
    } else {
        _mario.y = ground;
    }
    // the cylinder pass pushes him out of solid actors (gameplay units)
    _mario.x += f->push[0] / (8.0f * 4096);
    _mario.z += f->push[1] / (8.0f * 4096);
    if (f->bounce > 0) {               // stomped something: the game's Bounce
        _vy = f->bounce / (8.0f * 4096);
        _air = true;
        ++_stomps;
    }
    if (f->hurt) {                     // knocked back from what hit him, with a hop
        const float sp = std::fmax(f->hurt_speed, 0x8000) / (8.0f * 4096);
        _knock = simd_make_float3(f->hurt_dir[0] / 4096.0f * sp, 0, f->hurt_dir[1] / 4096.0f * sp);
        _stun = 10;                    // ticks
        _vy = 2.5f; _air = true;
        ++_hits;
    }
    _floorN = simd_make_float3(f->floor_normal[0], f->floor_normal[1], f->floor_normal[2]) / 4096.0f;
    _floorClass = f->floor_class;
    _coins = f->coins;
    _health = f->health;
    _invuln = f->invuln;
}

- (void)drawInMTKView:(MTKView *)view {
    _waitStart = CACurrentMediaTime();
    dispatch_semaphore_wait(_inflight, DISPATCH_TIME_FOREVER);
    [self readInput];
    guest::ViewerInput &in = _vm->input();
    const simd_float3 sun = [self sunDir];
    auto set_camera = [&](const simd_float4x4 &V) {
        // NitroSDK MtxFx43 is row-vector (p' = p R + t): R is the transpose of
        // V's 3x3, t is V's translation column.
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                in.camera[r * 3 + c] = (int32_t)std::lround(V.columns[r][c] * 4096.0f);
        in.camera[9] = (int32_t)std::lround(V.columns[3].x * 4096.0f);
        in.camera[10] = (int32_t)std::lround(V.columns[3].y * 4096.0f);
        in.camera[11] = (int32_t)std::lround(V.columns[3].z * 4096.0f);
        const simd_float3 sun_eye = simd_normalize(simd_mul(V, simd_make_float4(sun, 0)).xyz);
        in.light_eye[0] = sun_eye.x; in.light_eye[1] = sun_eye.y; in.light_eye[2] = sun_eye.z;
    };
    // the view orbiting a point on Mario
    auto view_at = [&](simd_float3 mario) {
        const float yaw = _yaw * (float)M_PI / 180, pitch = _pitch * (float)M_PI / 180;
        const simd_float3 target = mario + simd_make_float3(0, 14, 0);
        const simd_float3 eye = target + _dist * simd_make_float3(std::sin(yaw) * std::cos(pitch), std::sin(pitch),
                                                                  std::cos(yaw) * std::cos(pitch));
        return g_opt.eye_space ? look_at(eye, target, simd_make_float3(0, 1, 0)) : matrix_identity_float4x4;
    };

    // --- the game: one 30 Hz tick every other 60 Hz frame -------------------
    // SM64DS's logic runs at 30 Hz. Ticking it every displayed frame would run
    // the whole game at double speed; instead it ticks every other frame and
    // every frame draws a blend of the last two ticks.
    const bool do_tick = !_paused && (_frame % 2) == 0;
    const guest::ViewerFrame *f = nullptr;
    const CFTimeInterval t_guest0 = CACurrentMediaTime();
    if (do_tick) {
        _prevTick = _curTick;
        [self physicsTick];
        // the tick's actors cull and orient billboards against the last view
        set_camera(_haveV ? _lastV : view_at(_mario));
        in.mario_pos[0] = (int32_t)std::lround(_mario.x * 4096);
        in.mario_pos[1] = (int32_t)std::lround(_mario.y * 4096);
        in.mario_pos[2] = (int32_t)std::lround(_mario.z * 4096);
        in.mario_rot_y = (int32_t)std::lround(_marioAngle * 65536.0 / (2 * M_PI));
        in.advance_anim = 1;
        in.anim = (_moving || _sliding) ? 2 : 0;
        in.mario_air = _air ? 1 : 0;
        in.mario_vy = (int32_t)std::lround(_vy * 8 * 4096);
        in.mario_hspeed = (int32_t)std::lround(_speed * 8 * 4096);
        in.clip_aspect = (int32_t)std::lround(view.drawableSize.width / view.drawableSize.height * 4096.0);
        in.clip_fov = (int32_t)std::lround(27.5 * 65536.0 / 360.0);   // half of the 55-degree FOV
        f = _vm->tick();
        if (!f) { std::fprintf(stderr, "guest tick failed\n"); exit(2); }
        [self applyFrame:f];
        _curTick = _mario;
    }
    // --- the frame: halfway between ticks on a tick frame, the last tick on
    // the next; the camera follows the same blend --------------------------
    const float alpha = do_tick ? 0.5f : 1.0f;
    const simd_float3 mario_drawn = _prevTick + (_curTick - _prevTick) * alpha;
    const simd_float4x4 V = view_at(mario_drawn);
    const float yaw = _yaw * (float)M_PI / 180, pitch = _pitch * (float)M_PI / 180;
    const simd_float3 target = mario_drawn + simd_make_float3(0, 14, 0);
    const simd_float3 eye = target + _dist * simd_make_float3(std::sin(yaw) * std::cos(pitch), std::sin(pitch),
                                                              std::cos(yaw) * std::cos(pitch));
    const simd_float3 sun_eye = simd_normalize(simd_mul(V, simd_make_float4(sun, 0)).xyz);
    _lastV = V; _haveV = true;
    set_camera(V);
    in.alpha = alpha;
    f = _vm->draw();
    const CFTimeInterval t_guest1 = CACurrentMediaTime();
    if (!f) { std::fprintf(stderr, "guest draw failed\n"); exit(2); }
    const guest::ViewerTri *tris = _vm->tris(*f);

    id<MTLCommandBuffer> cmd = [_queue commandBuffer];
    id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
    [self uploadTextures:f->tex_count encoder:blit];
    [blit endEncoding];

    // --- batch by texture / sampler / pass; collect shadow casters --------
    std::map<uint64_t, Group> groups;
    std::vector<float> casters;
    casters.reserve(f->tri_count * 9);
    for (uint32_t i = 0; i < f->tri_count; ++i) {
        const guest::ViewerTri &t = tris[i];
        if (t.object == 1 && _invuln > 0 && (_frame / 3) % 2) continue;   // hurt: Mario blinks
        const uint32_t alpha5 = (t.polyattr >> 16) & 31;
        if (alpha5 == 0) continue;                       // DS: alpha 0 = wireframe; skip
        const TexEntry *te = (t.tex && t.tex <= _texes.size()) ? &_texes[t.tex - 1] : nullptr;
        uint32_t pass = 0;
        if (alpha5 < 31 || (te && te->translucent)) pass = 2;
        else if (te && te->cutout) pass = 1;
        const uint32_t smp = (t.teximage >> 16) & 15;
        const uint64_t key = ((uint64_t)pass << 48) | ((uint64_t)alpha5 << 40) | ((uint64_t)smp << 32) | t.tex;
        Group &g = groups[key];
        g.tex = te && te->tex ? t.tex : 0; g.sampler = smp; g.pass = pass; g.alpha5 = alpha5;
        for (const auto &v : t.v) {
            g.verts.push_back({v.ex, v.ey, v.ez, v.u, v.v, v.color});
            if (pass == 0 || (pass == 1 && te->casts)) {
                casters.push_back(v.ex); casters.push_back(v.ey); casters.push_back(v.ez);
            }
        }
    }

    if (getenv("SM64DS_VIEWER_DEBUG") && _frame == 1) {
        unsigned by_pass[2][3] = {};
        for (uint32_t i = 0; i < f->tri_count; ++i) {
            const guest::ViewerTri &t = tris[i];
            const TexEntry *te = (t.tex && t.tex <= _texes.size()) ? &_texes[t.tex - 1] : nullptr;
            const uint32_t a5 = (t.polyattr >> 16) & 31;
            const int pass = (a5 < 31 || (te && te->translucent)) ? 2 : (te && te->cutout) ? 1 : 0;
            ++by_pass[t.object ? 1 : 0][pass];
        }
        std::printf("debug: stage opaque/cutout/blend %u/%u/%u, mario %u/%u/%u, casters %zu tris\n",
                    by_pass[0][0], by_pass[0][1], by_pass[0][2], by_pass[1][0], by_pass[1][1], by_pass[1][2],
                    casters.size() / 9);
    }
    std::vector<GpuVertex> all;
    struct Draw { uint32_t start, count; const Group *g; };
    std::vector<Draw> draws;
    for (auto &kv : groups) {
        draws.push_back({(uint32_t)all.size(), (uint32_t)kv.second.verts.size(), &kv.second});
        all.insert(all.end(), kv.second.verts.begin(), kv.second.verts.end());
    }
    if (all.empty()) { dispatch_semaphore_signal(_inflight); return; }
    id<MTLBuffer> vbuf = [_device newBufferWithBytes:all.data() length:all.size() * sizeof(GpuVertex)
                                             options:MTLResourceStorageModeShared];

    // --- acceleration structure from this frame's opaque triangles --------
    const bool trace = _rt && _shadows != 0 && !casters.empty();
    if (trace) {
        id<MTLBuffer> pbuf = [_device newBufferWithBytes:casters.data() length:casters.size() * sizeof(float)
                                                 options:MTLResourceStorageModeShared];
        MTLAccelerationStructureTriangleGeometryDescriptor *geo = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
        geo.vertexBuffer = pbuf;
        geo.vertexStride = 12;
        geo.vertexFormat = MTLAttributeFormatFloat3;
        geo.triangleCount = casters.size() / 9;
        geo.opaque = YES;
        MTLPrimitiveAccelerationStructureDescriptor *desc = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
        desc.geometryDescriptors = @[ geo ];
        // default usage: a slower build (~6k triangles, well under a millisecond)
        // for a structure that traces markedly faster than PreferFastBuild's
        const MTLAccelerationStructureSizes sizes = [_device accelerationStructureSizesWithDescriptor:desc];
        if (!_accel || _accel.size < sizes.accelerationStructureSize)
            _accel = [_device newAccelerationStructureWithSize:sizes.accelerationStructureSize * 2];
        if (!_scratch || _scratch.length < sizes.buildScratchBufferSize)
            _scratch = [_device newBufferWithLength:sizes.buildScratchBufferSize * 2 options:MTLResourceStorageModePrivate];
        id<MTLAccelerationStructureCommandEncoder> ae = [cmd accelerationStructureCommandEncoder];
        [ae buildAccelerationStructure:_accel descriptor:desc scratchBuffer:_scratch scratchBufferOffset:0];
        [ae endEncoding];
    }

    // --- projection: triangles arrive in eye space -------------------------
    const CGSize sz = view.drawableSize;
    Uniforms u{};
    u.view_proj = perspective(55.0f * (float)M_PI / 180, (float)(sz.width / sz.height), 1.0f, 8000.0f);
    u.inv_proj = simd_inverse(u.view_proj);
    u.screen = simd_make_float2((float)sz.width, (float)sz.height);
    u.cam_pos = simd_make_float4(0, 0, 0, 1);
    if (!g_opt.eye_space) {
        u.view_proj = simd_mul(u.view_proj, look_at(eye, target, simd_make_float3(0, 1, 0)));
        u.cam_pos = simd_make_float4(eye, 1);
    }
    u.sun_dir = simd_make_float4(sun_eye, 0);
    u.sun_color = simd_make_float4(1.0f, 0.98f, 0.92f, 1);
    u.ambient = 0.58f;
    u.shadows = trace ? (uint32_t)_shadows : 0;
    u.frame = _frame++;
    u.sun_radius = 0.035f;

    const CFTimeInterval t_batch1 = CACurrentMediaTime();
    MTLRenderPassDescriptor *rp = view.currentRenderPassDescriptor;
    const CFTimeInterval t_drawable1 = CACurrentMediaTime();
    if (!rp) { dispatch_semaphore_signal(_inflight); return; }
    id<MTLTexture> shot = nil;
    const bool last_shot_frame = !g_opt.shot.empty() && (int)_frame == g_opt.frames;
    if (last_shot_frame) {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:view.colorPixelFormat
                                                                                      width:(NSUInteger)sz.width
                                                                                     height:(NSUInteger)sz.height mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget;
        td.storageMode = MTLStorageModeShared;
        shot = [_device newTextureWithDescriptor:td];
    }

    // Render targets the soft-shadow pass reads: the prepass's depth resolved to
    // one sample, and the half-resolution visibility mask.
    const NSUInteger W = (NSUInteger)sz.width, H = (NSUInteger)sz.height;
    if (!_depthResolved || _depthResolved.width != W || _depthResolved.height != H) {
        MTLTextureDescriptor *dd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                                                                                      width:W height:H mipmapped:NO];
        dd.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        dd.storageMode = MTLStorageModePrivate;
        _depthResolved = [_device newTextureWithDescriptor:dd];
        MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRG16Float
                                                                                      width:(W + 1) / 2
                                                                                     height:(H + 1) / 2 mipmapped:NO];
        md.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        md.storageMode = MTLStorageModePrivate;
        _mask = [_device newTextureWithDescriptor:md];
    }
    const bool soft = trace && _shadows == 2;

    // pass A: opaque depth prepass (MSAA depth stored, sample 0 resolved)
    MTLRenderPassDescriptor *pa = [rp copy];
    pa.colorAttachments[0].storeAction = MTLStoreActionStore;
    pa.colorAttachments[0].resolveTexture = nil;
    pa.depthAttachment.loadAction = MTLLoadActionClear;
    pa.depthAttachment.clearDepth = 1.0;
    pa.depthAttachment.storeAction = soft ? MTLStoreActionStoreAndMultisampleResolve : MTLStoreActionStore;
    if (soft) {
        pa.depthAttachment.resolveTexture = _depthResolved;
        pa.depthAttachment.depthResolveFilter = MTLMultisampleDepthResolveFilterSample0;
    }
    id<MTLRenderCommandEncoder> re = [cmd renderCommandEncoderWithDescriptor:pa];
    [re setCullMode:MTLCullModeNone];
    [re setVertexBuffer:vbuf offset:0 atIndex:0];
    [re setVertexBytes:&u length:sizeof u atIndex:1];
    [re setRenderPipelineState:_prepass];
    [re setDepthStencilState:_depthWrite];
    for (const Draw &d : draws)
        if (d.g->pass == 0) [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:d.start vertexCount:d.count];
    // cut-out geometry too, alpha-tested, so the shadow mask knows it is there
    [re setRenderPipelineState:_prepassCutout];
    for (const Draw &d : draws) {
        if (d.g->pass != 1) continue;
        DrawParams p{d.g->alpha5 / 31.0f, d.g->tex ? 1u : 0u, 1u, 0u};
        if (d.g->tex) [re setFragmentTexture:_texes[d.g->tex - 1].tex atIndex:0];
        [re setFragmentSamplerState:_samplers[_filter][d.g->sampler] atIndex:0];
        [re setFragmentBytes:&p length:sizeof p atIndex:2];
        [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:d.start vertexCount:d.count];
    }
    [re endEncoding];

    // compute: soft-shadow visibility at half resolution
    if (soft) {
        id<MTLComputeCommandEncoder> ce = [cmd computeCommandEncoder];
        [ce setComputePipelineState:_maskPipe];
        [ce setTexture:_depthResolved atIndex:0];
        [ce setTexture:_mask atIndex:1];
        [ce setBytes:&u length:sizeof u atIndex:1];
        [ce setAccelerationStructure:_accel atBufferIndex:3];
        [ce useResource:_accel usage:MTLResourceUsageRead];
        const MTLSize tg = MTLSizeMake(8, 8, 1);
        [ce dispatchThreads:MTLSizeMake(_mask.width, _mask.height, 1) threadsPerThreadgroup:tg];
        [ce endEncoding];
    }

    // pass B: shading, onto the prepass's colour and depth
    MTLRenderPassDescriptor *pb = [rp copy];
    pb.colorAttachments[0].loadAction = MTLLoadActionLoad;
    pb.depthAttachment.loadAction = MTLLoadActionLoad;
    pb.depthAttachment.storeAction = MTLStoreActionDontCare;
    if (shot) pb.colorAttachments[0].resolveTexture = shot;
    re = [cmd renderCommandEncoderWithDescriptor:pb];
    [re setCullMode:MTLCullModeNone];
    [re setVertexBuffer:vbuf offset:0 atIndex:0];
    [re setVertexBytes:&u length:sizeof u atIndex:1];
    [re setFragmentBytes:&u length:sizeof u atIndex:1];
    [re setFragmentTexture:_mask atIndex:1];
    if (trace) {
        [re setFragmentAccelerationStructure:_accel atBufferIndex:3];
        [re useResource:_accel usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
    }
    for (int pass = 0; pass < 3; ++pass) {
        [re setRenderPipelineState:pass == 2 ? _blend : _opaque];
        // opaque and cut-out both match the prepass depth; translucent only reads it
        [re setDepthStencilState:pass == 2 ? _depthRead : _depthEqual];
        for (const Draw &d : draws) {
            if ((int)d.g->pass != pass) continue;
            DrawParams p{d.g->alpha5 / 31.0f, d.g->tex ? 1u : 0u, pass == 1 ? 1u : 0u, 0u};
            if (d.g->tex) [re setFragmentTexture:_texes[d.g->tex - 1].tex atIndex:0];
            [re setFragmentSamplerState:_samplers[_filter][d.g->sampler] atIndex:0];
            [re setFragmentBytes:&p length:sizeof p atIndex:2];
            [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:d.start vertexCount:d.count];
        }
    }
    [re endEncoding];
    [cmd presentDrawable:view.currentDrawable];
    __block dispatch_semaphore_t sem = _inflight;
    // SM64DS_VIEWER_PROFILE=1: per-stage timings, averaged over 60 frames
    static const bool profile = getenv("SM64DS_VIEWER_PROFILE") != nullptr;
    static double acc_guest, acc_batch, acc_drawable, acc_gpu, acc_wait;
    static int acc_n;
    if (profile) {
        acc_guest += t_guest1 - t_guest0;
        acc_batch += t_batch1 - t_guest1;
        acc_drawable += t_drawable1 - t_batch1;
        acc_wait += t_guest0 - _waitStart;
    }
    const uint32_t ntri = f->tri_count;
    [cmd addCompletedHandler:^(id<MTLCommandBuffer> done) {
        if (profile) {
            acc_gpu += done.GPUEndTime - done.GPUStartTime;
            if (++acc_n == 60) {
                std::printf("profile (ms/frame): wait %.2f  guest %.2f  batch+accel %.2f  drawable %.2f  gpu %.2f  (%u tris)\n",
                            acc_wait / 60 * 1e3, acc_guest / 60 * 1e3, acc_batch / 60 * 1e3,
                            acc_drawable / 60 * 1e3, acc_gpu / 60 * 1e3, ntri);
                acc_guest = acc_batch = acc_drawable = acc_gpu = acc_wait = 0;
                acc_n = 0;
            }
        }
        dispatch_semaphore_signal(sem);
    }];
    [cmd commit];

    if (last_shot_frame) {
        [cmd waitUntilCompleted];
        [self writePNG:shot to:g_opt.shot];
        std::printf("viewer: %u triangles, %zu textures, shadows %s -> %s\n", f->tri_count, _texes.size(),
                    trace ? (_shadows == 2 ? "soft" : "hard") : "off", g_opt.shot.c_str());
        std::printf("viewer: mario (%.1f, %.1f, %.1f)%s%s, floor ny %.3f class %d, coins %d, health %d/8, stomps %d, hits %d\n",
                    _mario.x, _mario.y, _mario.z, _air ? " airborne" : "", _sliding ? " sliding" : "", _floorN.y, _floorClass,
                    _coins, _health, _stomps, _hits);
        exit(0);
    }

    ++_fpsFrames;
    const CFTimeInterval now = CACurrentMediaTime();
    if (now - _fpsT0 > 0.5) {
        const double fps = _fpsFrames / (now - _fpsT0);
        _fpsT0 = now; _fpsFrames = 0;
        static const char *sh[] = {"off", "hard", "soft"};
        view.window.title = [NSString stringWithFormat:@"SM64DS Metal viewer — coins %d · power %d/8 — %.0f fps · %u tris · shadows %s · %s",
                             _coins, _health, fps, f->tri_count, sh[u.shadows ? _shadows : 0],
                             _filter ? "trilinear+aniso" : "nearest"];
    }
}

- (void)writePNG:(id<MTLTexture>)tex to:(const std::string &)path {
    const NSUInteger w = tex.width, h = tex.height;
    std::vector<uint8_t> px(w * h * 4);
    [tex getBytes:px.data() bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs,
                                             kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGImageRef img = CGBitmapContextCreateImage(ctx);
    NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
    CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url,
                                                                (__bridge CFStringRef)UTTypePNG.identifier, 1, nullptr);
    CGImageDestinationAddImage(dst, img, nullptr);
    CGImageDestinationFinalize(dst);
    CFRelease(dst); CGImageRelease(img); CGContextRelease(ctx); CGColorSpaceRelease(cs);
}

- (void)mtkView:(MTKView *)view drawableSizeWillChange:(CGSize)size {}

- (void)key:(unsigned short)code chars:(NSString *)chars down:(BOOL)down {
    if (code < 256) _keys[code] = down;
    if (!down) return;
    const unichar c = chars.length ? [chars characterAtIndex:0] : 0;
    switch (c) {
    case '1': _shadows = _rt ? (_shadows + 1) % 3 : 0; break;
    case '2': _filter ^= 1; break;
    case '[': _sunAz -= 10; break;
    case ']': _sunAz += 10; break;
    case '-': _sunEl = std::fmax(5.0f, _sunEl - 5); break;
    case '=': _sunEl = std::fmin(89.0f, _sunEl + 5); break;
    case ' ': _jumpQueued = true; break;
    case 'p': case 'P': _paused = !_paused; break;
    }
}

- (void)dragBy:(NSPoint)d {
    _yaw -= d.x * 0.3f;
    _pitch = std::fmax(-10.0f, std::fmin(85.0f, _pitch + (float)d.y * 0.3f));
}

- (void)zoomBy:(CGFloat)d { _dist = std::fmax(25.0f, std::fmin(2500.0f, _dist * (1.0f - (float)d * 0.02f))); }
@end

@interface ViewerView : MTKView
@property(nonatomic, weak) Renderer *renderer;
@end

@implementation ViewerView
- (BOOL)acceptsFirstResponder { return YES; }
- (void)keyDown:(NSEvent *)e { [self.renderer key:e.keyCode chars:e.charactersIgnoringModifiers down:YES]; }
- (void)keyUp:(NSEvent *)e { [self.renderer key:e.keyCode chars:e.charactersIgnoringModifiers down:NO]; }
- (void)mouseDragged:(NSEvent *)e { [self.renderer dragBy:NSMakePoint(e.deltaX, e.deltaY)]; }
- (void)scrollWheel:(NSEvent *)e { [self.renderer zoomBy:e.scrollingDeltaY]; }
@end

@interface AppDelegate : NSObject <NSApplicationDelegate>
@end
@implementation AppDelegate
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return YES; }
@end

// The level's placed objects (port/viewer/tools/level_objects.py --scene).
// Positions are gameplay units; the drawn level is 1/8 of that (KCL scale).
static void load_scene(GuestVM &vm) {
    FILE *f = std::fopen(g_opt.scene.c_str(), "r");
    if (!f) { std::printf("viewer: no scene file %s (level objects off)\n", g_opt.scene.c_str()); return; }
    std::map<std::string, int> types;
    char line[8192];                    // a #clps line runs ~20 chars per surface type
    int placed = 0, skipped = 0, live = 0;
    std::fgets(line, sizeof line, f);   // header
    while (std::fgets(line, sizeof line, f)) {
        if (std::strncmp(line, "#clps\t", 6) == 0) {   // the level's collision properties
            std::vector<uint32_t> words;
            for (char *q = line + 6; *q && *q != '\n';) {
                words.push_back((uint32_t)std::strtoul(q, &q, 16));
                if (*q == ',') ++q;
            }
            const bool ok = vm.set_clps(words.data(), (uint32_t)words.size());
            std::printf("viewer: collision properties: %zu surface types%s\n", words.size() / 2 - 1, ok ? "" : " (rejected)");
            continue;
        }
        char model[400], anim[400], flags[32], name[128];
        int star, x, y, z, rot, area = -1;
        unsigned actor = 0, param = 0;
        if (std::sscanf(line, "%d\t%399[^\t]\t%399[^\t]\t%31[^\t]\t%d\t%d\t%d\t%d\t%127[^\t]\t%u\t%u\t%d",
                        &star, model, anim, flags, &x, &y, &z, &rot, name, &actor, &param, &area) < 9) continue;
        if (star != 0 && star != g_opt.star) continue;
        // hosted classes run their own code; the rest are posed by placement
        if (actor && vm.spawn_actor(actor, param, x, y, z, rot, area)) { ++live; continue; }
        if (actor && getenv("SM64DS_VIEWER_DEBUG")) std::printf("  not live: actor %u (%s) param %#x\n", actor, name, param);
        if (std::strcmp(model, "-") == 0) continue;
        const std::string key = std::string(model) + "|" + anim;
        auto it = types.find(key);
        if (it == types.end()) it = types.emplace(key, vm.add_object_type(model, anim)).first;
        if (it->second < 0) { ++skipped; continue; }
        vm.add_object(it->second, x * 512, y * 512, z * 512, rot,   // gameplay units -> fx12 / 8
                      std::strcmp(flags, "spin") == 0 ? 1u : 0u);
        ++placed;
    }
    std::fclose(f);
    std::printf("viewer: %d live actors, %d posed objects of %zu types (star %d), %d skipped\n", live, placed,
                types.size(), g_opt.star, skipped);
}

static void parse_args(int argc, char **argv) {
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string k = argv[i];
        const char *v = argv[i + 1];
        if (k == "--shot") g_opt.shot = v;
        else if (k == "--frames") g_opt.frames = atoi(v);
        else if (k == "--stage") g_opt.stage = (uint32_t)atoi(v);
        else if (k == "--kcl") g_opt.kcl = (uint32_t)atoi(v);
        else if (k == "--mario") g_opt.mario = (uint32_t)atoi(v);
        else if (k == "--anim") g_opt.anim = (uint32_t)atoi(v);
        else if (k == "--yaw") g_opt.yaw = (float)atof(v);
        else if (k == "--pitch") g_opt.pitch = (float)atof(v);
        else if (k == "--dist") g_opt.dist = (float)atof(v);
        else if (k == "--x") g_opt.mario_x = (float)atof(v);
        else if (k == "--z") g_opt.mario_z = (float)atof(v);
        else if (k == "--face") g_opt.mario_angle = (float)atof(v);
        else if (k == "--scene") g_opt.scene = v;
        else if (k == "--star") g_opt.star = atoi(v);
        else if (k == "--eye-space") g_opt.eye_space = atoi(v);
        else if (k == "--sun-az") g_opt.sun_az = (float)atof(v);
        else if (k == "--sun-el") g_opt.sun_el = (float)atof(v);
        else if (k == "--shadows") g_opt.shadows = atoi(v);
        else if (k == "--filter") g_opt.filter = atoi(v);
        else if (k == "--move") sscanf(v, "%f,%f", &g_opt.move_x, &g_opt.move_z);
        else if (k == "--jump") {
            for (const char *q = v; *q;) {
                g_opt.jumps.push_back(atoi(q));
                while (*q && *q != ',') ++q;
                if (*q == ',') ++q;
            }
        }
        else { std::fprintf(stderr, "unknown option %s\n", k.c_str()); exit(64); }
    }
}

int main(int argc, char **argv) {
    @autoreleasepool {
        parse_args(argc, argv);
        static GuestVM vm;
        if (!vm.start(g_opt.stage, g_opt.kcl, g_opt.mario, g_opt.anim)) return 1;
        load_scene(vm);

        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        AppDelegate *delegate = [AppDelegate new];
        app.delegate = delegate;

        const NSRect frame = NSMakeRect(0, 0, 1280, 720);
        NSWindow *win = [[NSWindow alloc] initWithContentRect:frame
                                                    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                              NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable
                                                      backing:NSBackingStoreBuffered defer:NO];
        win.title = @"SM64DS Metal viewer";
        ViewerView *view = [[ViewerView alloc] initWithFrame:frame device:MTLCreateSystemDefaultDevice()];
        view.colorPixelFormat = MTLPixelFormatBGRA8Unorm;
        view.depthStencilPixelFormat = MTLPixelFormatDepth32Float;
        view.sampleCount = 4;
        view.depthStencilStorageMode = MTLStorageModePrivate;   // stored between the prepass and shading
        view.clearColor = MTLClearColorMake(0.47, 0.70, 0.98, 1.0);
        view.preferredFramesPerSecond = 60;
        Renderer *renderer = [[Renderer alloc] initWithView:view vm:&vm];
        view.delegate = renderer;
        view.renderer = renderer;
        win.contentView = view;
        [win center];
        [win makeKeyAndOrderFront:nil];
        [win makeFirstResponder:view];
        [app activateIgnoringOtherApps:YES];
        static Renderer *keep = renderer;   // the view holds its delegate weakly
        (void)keep;
        [app run];
    }
    return 0;
}

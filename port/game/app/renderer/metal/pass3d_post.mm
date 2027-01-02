// What post-processing is told of the 3D pass's picture (pass3d.h; PostInput, post/post.h): ray tracing, outlines,
// bloom, upscaling and the rest are drawn from it.
#include "renderer/metal/pass3d.h"
#include "core/scene/drops.h"
#include "core/scene/shafts.h"

@implementation GameRenderer (Pass3DPost)

// (the glow alone, kept for the frame after: drawPointer)
- (void)takeGlow:(PostInput &)in {
    if (!in.mg_glow) _mg_glow_ok[0] = _mg_glow_ok[1] = false;
    else if (_hp.three_d < 2) {
        const int s = (int)_hp.three_d;
        if (!_mg_glow_tex[s] || _mg_glow_tex[s].width != _t3.width || _mg_glow_tex[s].height != _t3.height) {
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:_t3.width height:_t3.height mipmapped:NO];
            d.usage = MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead;
            d.storageMode = MTLStorageModePrivate;
            _mg_glow_tex[s] = [_device newTextureWithDescriptor:d];
        }
        in.glow_out = _mg_glow_tex[s];
        _mg_glow_ok[s] = true;
    }
}

// How the picture is graded, and where it is sharp
- (void)takeLook:(PostInput &)in {
    if (const float *V = _fx_view, *pp = _hp.players[0]; _hp.play && pp[3] > 0.5f) {   // player one, eye space (his middle)
        // (worked out before depth of field, which focuses by him: after it, it read none and always took 110)
        for (int c = 0; c < 3; ++c) in.player[c] = V[9 + c] + V[0 * 3 + c] * pp[0] + V[1 * 3 + c] * (pp[1] + 10.0f) + V[2 * 3 + c] * pp[2];
        in.player[3] = in.player[2] < -20.0f ? 1.0f : 0.0f;
    }
    // depth of field: focused a little past player one (his distance x 2, at least 220 view units), full blur by four
    // times that again. Not in a cannon: its aim is at the far distance, and the shot flies there
    if (g_set.dof && _hp.play && !(_hp.cannon & 1)) {
        const float pd = in.player[3] > 0.5f ? std::sqrt(in.player[0] * in.player[0] + in.player[1] * in.player[1] + in.player[2] * in.player[2]) : 110.0f;
        in.dof[0] = std::max(220.0f, pd * 2.0f);
        in.dof[1] = in.dof[0] * 4.0f;
        in.dof[2] = g_set.dof == 1 ? 0.6f : 0.95f;
    }
    if (g_set.grading && _hp.play) {   // the level's colour look, scaled by the setting (Subtle 60%)
        const scene::LevelGrade G = scene::level_grade((int)_hp.sublevel);
        const float k = g_set.grading == 1 ? 0.6f : 1.0f;
        const float gd[12] = {1 + (G.sat - 1) * k, 1 + (G.con - 1) * k, G.lift * k, 0,
                              1 + (G.sh[0] - 1) * k, 1 + (G.sh[1] - 1) * k, 1 + (G.sh[2] - 1) * k, 0,
                              1 + (G.hi[0] - 1) * k, 1 + (G.hi[1] - 1) * k, 1 + (G.hi[2] - 1) * k, 0};
        std::memcpy(in.grade, gd, sizeof gd);
        in.grade_on = G.sat != 1 || G.con != 1 || G.lift != 0 || G.sh[0] != 1 || G.sh[1] != 1 || G.sh[2] != 1 || G.hi[0] != 1 || G.hi[1] != 1 || G.hi[2] != 1;
        if (g_set.match_2d && in.grade_on) { std::memcpy(_m2d_g, gd, sizeof gd); _m2d_grade = true; }   // (the 2D with it: quad_fs)
    }
}

// the ray tracer's scene in the world (its tree is tight there: walls, fences and bars run
// along the world's axes), from the eye space it was gathered in -- the drawn camera's pose
- (void)takeRayScene:(PostInput &)in {
    const float *V = _fx_view;
    _rt_world.resize(_fs.rt_verts.size());
    float far = 0;
    uint32_t bad = 0;
    {   // (shared across the cores: each point on its own, the farthest and the bad ones gathered after -- ~1 ms of
        //  every picture's CPU in Whomp's Fortress on one)
        constexpr size_t kChunks = 8;
        const size_t points = _fs.rt_verts.size() / 3, per = (points + kChunks - 1) / kChunks;
        const float *src = _fs.rt_verts.data();
        float *dst = _rt_world.data();
        float fars[kChunks] = {};
        uint32_t bads[kChunks] = {};
        float *fp = fars;
        uint32_t *bp = bads;
        plat::tasks().parallel_for(kChunks, [&](size_t c) {
            float f = 0;
            uint32_t b = 0;
            for (size_t pt = c * per; pt < std::min(points, (c + 1) * per); ++pt) {
                const size_t q = pt * 3;
                const float d[3] = {src[q] - V[9], src[q + 1] - V[10], src[q + 2] - V[11]};
                for (int r = 0; r < 3; ++r) {
                    const float w = d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2];
                    dst[q + r] = w;
                    if (!std::isfinite(w)) ++b; else f = std::max(f, std::fabs(w));
                }
            }
            fp[c] = f;
            bp[c] = b;
        }, plat::Priority::interactive);
        for (size_t c = 0; c < kChunks; ++c) { far = std::max(far, fars[c]); bad += bads[c]; }
    }
    _gpu_rt_tris += (uint32_t)(_fs.rt_verts.size() / 9); _gpu_rt_bad += bad; _gpu_rt_far = std::max(_gpu_rt_far, far); ++_gpu_views;   // (the GPU guard's note)
    std::memcpy(in.view, V, sizeof in.view);
    if (const char *dp = std::getenv("SM64DS_RT_DUMP")) {   // debugging: the ray tracer's world triangles, raw floats
        if (FILE *df = std::fopen(dp, "wb")) { std::fwrite(_rt_world.data(), 4, _rt_world.size(), df); std::fclose(df); }
        if (FILE *df = std::fopen((std::string(dp) + ".keys").c_str(), "wb")) { std::fwrite(_fs.rt_keys.data(), 8, _fs.rt_keys.size(), df); std::fclose(df); }
        if (FILE *df = std::fopen((std::string(dp) + ".view").c_str(), "wb")) { std::fwrite(V, 4, 12, df); std::fwrite(_hp.proj, 4, 16, df); std::fclose(df); }
    }
}

// Indoors: the nearest lamps (not lava's broad glow), each once -- a flame is several cells -- for their shadows
- (void)takeLamps:(PostInput &)in {
    in.lamp_n = 0;
    if (_fs.lamp_lit)
        for (const auto &L : _fs.lights) {   // (nearest the camera first)
            if (L[3] > 100.0f || in.lamp_n >= 4) continue;   // (lava: 110)
            bool same = false;
            for (int j = 0; j < in.lamp_n && !same; ++j)
                same = std::hypot(in.lamps[j][0] - L[0], std::hypot(in.lamps[j][1] - L[1], in.lamps[j][2] - L[2])) < 24.0f;
            if (same) continue;
            for (int k = 0; k < 3; ++k) in.lamps[in.lamp_n][k] = L[k];
            in.lamps[in.lamp_n][3] = L[3];   // (its shadows as far as its light: they take that light away)
            ++in.lamp_n;
        }
}

// Light shafts indoors (shafts_kernel): each stained-glass window's beam, and the lamps' glow from in.lamps
- (void)takeShafts:(PostInput &)in {
    if (!g_set.light_shafts) return;
    in.shafts = 1;
    const float up[3] = {_fx_view[3], _fx_view[4], _fx_view[5]};   // (world up, in eye space)
    in.win_n = scene::window_beams(_fs.win_tris, up, _hp.frame, in.win);
    if (static const bool tr = std::getenv("SM64DS_SHAFT_TRACE") != nullptr; tr)
        for (int j = 0; j < in.lamp_n; ++j)
            std::fprintf(stderr, "shaft %u: lamp at %.0f %.0f %.0f, reach %.0f\n", _hp.frame, in.lamps[j][0], in.lamps[j][1], in.lamps[j][2], in.lamps[j][3]);
}

// The sun where the sky draws it (its sprite, seen in this area: its direction from the
// camera, kept), else where it stands in the castle grounds' sky (35 degrees up, toward
// +z) -- turned into eye space by the camera's view matrix: shadows fall from the sun you
// see, the same way whichever way the camera looks. (The game's own light 0 turns with
// the camera; it is the fallback when there is no view matrix.)
- (void)takeSun:(PostInput &)in {
    // the sky drew its sun: toward it, in the world. Or a night sky's moon (Big Boo's Haunt): the light comes from it
    // (the default sun stood opposite it, behind the starting camera -- asked for the light to come from the moon)
    if (const float *s = _fs.sun_eye[3] > 0 ? _fs.sun_eye : _fs.moon_eye[3] > 0 ? _fs.moon_eye : nullptr) {
        const float *V = _fx_view;
        const float e[3] = {s[0] / s[3], s[1] / s[3], s[2] / s[3]};
        float w[3];
        for (int r = 0; r < 3; ++r) w[r] = e[0] * V[r * 3] + e[1] * V[r * 3 + 1] + e[2] * V[r * 3 + 2];   // a direction: the eye's rotation undone
        const float l = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
        if (l > 1e-3f && w[1] / l > 0.05f) _sun_world[_hp.sublevel] = {w[0] / l, w[1] / l, w[2] / l};
    }
    auto sw = _fs.indoor_area ? _sun_world.end() : _sun_world.find(_hp.sublevel);
    if (std::getenv("SM64DS_SUN_TRACE"))
        std::fprintf(stderr, "sun %u: sky sun seen %d, world %.3f %.3f %.3f\n", _hp.frame, _fs.sun_eye[3] > 0 ? 1 : 0,
                     sw != _sun_world.end() ? sw->second[0] : 0.f, sw != _sun_world.end() ? sw->second[1] : 0.f, sw != _sun_world.end() ? sw->second[2] : 0.f);
    float sun[3];   // toward the sun, world space (y up)
    [self sunInWorld:sun];
    float e[3] = {0, 0, 0};
    // (the pose the scene is drawn from: at 60 fps that is halfway between game frames, and the newest pose made the
    //  shadows swim as the camera turned)
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) e[j] += sun[i] * _fx_view[i * 3 + j];
    const float len = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
    if (len > 1e-4f) for (int k = 0; k < 3; ++k) in.light[k] = e[k] / len;
    else for (int k = 0; k < 3; ++k) in.light[k] = -_hp.lights[0][k];
    in.light_on = std::fabs(in.light[0]) + std::fabs(in.light[1]) + std::fabs(in.light[2]) > 0.01f && _fs.sky_areas.count(_hp.sublevel) && !_fs.indoor_area;
}

- (void)takeSky:(PostInput &)in {
    const uint32_t cc = _hp.clear_color;
    const bool clear_sky = ((cc >> 16) & 31) != 0;
    in.sky[0] = clear_sky ? (cc & 31) / 31.0f : 0.55f;
    in.sky[1] = clear_sky ? ((cc >> 5) & 31) / 31.0f : 0.72f;
    in.sky[2] = clear_sky ? ((cc >> 10) & 31) / 31.0f : 0.95f;
    in.sky[3] = 1;
    in.sky_out = (_fs.sky_areas.count(_hp.sublevel) && !_fs.indoor_area) || _fs.sky_sum[3] > 0;   // (outdoors, or a sky drawn)
    if (_fs.sky_sum[3] > 0)   // the sky the level draws (its triangles' colours), for reflections of it off the screen
        for (int k = 0; k < 3; ++k) in.sky[k] = _fs.sky_sum[k] / _fs.sky_sum[3];
}

- (void)takeShadows:(PostInput &)in {
    in.shadows = (g_set.shadows == 1 || g_set.shadows == 2) && !_mg_unshadowed;
    in.shadow_map = g_set.shadows == 3 && _fs.skip_blobs && !_mg_unshadowed;   // (outdoors, the sun on: as the blobs are left out)
    // the players' feet in the world: off the ground, each has a round patch straight under him
    // -- where he will land; where the DS's blobs show (Both, or no traced shadows
    // here) they do that already
    if (_fs.skip_blobs && _hp.play && !std::getenv("SM64DS_NO_AIR_PATCH"))
        for (int i = 0; i < 4; ++i)
            if (const float *pp = _hp.players[i]; pp[3] > 0.5f) { for (int k = 0; k < 3; ++k) in.air[i][k] = pp[k]; in.air[i][3] = 1; }
}

- (void)takeBloom:(PostInput &)in {
    in.bloom = g_set.bloom;
    if (g_set.match_2d && in.bloom > 0) {   // the 2D drawn with it bloomed alike (match2D): the bloom's strength and
                                            // radius (chain.mm's: sigma h / 140 at half size, at least 2), in DS pixels
        _m2d_k = in.bloom == 1 ? 0.45f : 0.95f;
        const float h = (float)std::max<NSUInteger>(1, _t3.height);
        _m2d_sigma = 2.0f * std::max(2.0f, h / 140.0f) * (float)DS_H / h;
    }
}

// The sun's centre onto the 3D image; full strength on screen, fading off it
- (void)takeSunRays:(PostInput &)in {
    in.sun_on = 0;
    in.sun_glare = g_set.sun_glare ? 1.0f : 0.0f;
    if (!g_set.sun_rays || _fs.sun_eye[3] <= 0) return;
    const float e[3] = {_fs.sun_eye[0] / _fs.sun_eye[3], _fs.sun_eye[1] / _fs.sun_eye[3], _fs.sun_eye[2] / _fs.sun_eye[3]};
    float cl[4];
    for (int c = 0; c < 4; ++c) cl[c] = _hp.proj[c] * e[0] + _hp.proj[4 + c] * e[1] + _hp.proj[8 + c] * e[2] + _hp.proj[12 + c];
    if (cl[3] > 1e-4f) {
        const float xs = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
        in.sun_uv[0] = cl[0] / cl[3] * xs * 0.5f + 0.5f;
        in.sun_uv[1] = 0.5f - scene::clip_y(cl[1] / cl[3], 1.0f, _yscale, _yshift) * 0.5f;
        const float out = std::max({-in.sun_uv[0], in.sun_uv[0] - 1, -in.sun_uv[1], in.sun_uv[1] - 1, 0.0f});
        in.sun_on = 0.9f * std::clamp(1.0f - out / 0.35f, 0.0f, 1.0f);
    }
}

// Heat haze over lava and the desert's distance
- (void)takeHaze:(PostInput &)in {
    if (!g_set.ambience) return;
    const int hz = stage_haze([self weatherStage]);
    in.haze = hz == 2 ? 2 : _fs.fx_have_lava ? 1 : 0;
    static const int lava_class = std::getenv("SM64DS_FX_LAVA_CLASS") ? std::atoi(std::getenv("SM64DS_FX_LAVA_CLASS")) : 5;
    in.lava_w = _fs.fx_have_lava ? 1.0f + lava_class : 0.0f;
    in.time = (float)std::fmod(_hp.frame / DS_HZ, 3600.0);
}

// Under water: the water's colour, haze and light by the stage (stage_water)
- (void)takeWater:(PostInput &)in {
    if (!g_set.ambience || _hp.water[0] <= 0.5f || std::getenv("SM64DS_NO_UNDERWATER")) return;
    const double now = _hp.frame / DS_HZ;
    const WaterLook L = stage_water([self weatherStage]);
    in.water[0] = 1;
    in.water[1] = (float)(_hp.water[3] / DS_HZ);   // (counted by the game: a batch run draws few frames)
    static const double shaft_k = std::getenv("SM64DS_SHAFTS") ? std::atof(std::getenv("SM64DS_SHAFTS")) : 1.0;   // debugging: the shafts' strength scaled
    in.water[2] = (float)(L.shafts * shaft_k);
    in.water[3] = _hp.water[1];
    // the water's colour partly the game's own under-water fog's (the DS's look for the stage)
    const uint32_t fc = _hp.fog_color;
    const float fog[3] = {(fc & 31) / 31.0f, ((fc >> 5) & 31) / 31.0f, ((fc >> 10) & 31) / 31.0f};
    const bool fog_on = (_hp.disp3dcnt & 0x80) != 0;
    for (int k = 0; k < 3; ++k) {
        in.water_tint[k] = fog_on ? L.tint[k] * 0.6f + fog[k] * 0.4f : L.tint[k];
        in.water_abs[k] = L.absorb[k];
    }
    in.water_tint[3] = L.half;
    in.water_abs[3] = L.shallow;
    in.time = (float)std::fmod(now, 3600.0);
    if (static const bool tr = std::getenv("SM64DS_UW_TRACE") != nullptr; tr) {
        const float *V = _fx_view;
        const float cy = -(V[9] * V[3] + V[10] * V[4] + V[11] * V[5]);
        std::fprintf(stderr, "uw %u: under %.1fs, surface %.1f, camera y %.1f, player under %.0f\n", _hp.frame, in.water[1], in.water[3], cy, _hp.water[2]);
    }
}

- (void)postProcess:(const Pass3 &)p {
    PostInput in{};
    in.color = _t3; in.pos = _t3_pos; in.nrm = _t3_nrm; in.cover = _t3_cov;
    if (p.sil) { in.player_z = _sil_z; in.silhouette = !p.mg_glow && g_set.silhouette; in.mg_glow = p.mg_glow; in.glow_gold = p.menu_glow; }
    if (const float *V = _fx_view; in.silhouette)   // (each player's middle, as takeLook's)
        for (int i = 0; i < 4; ++i)
            if (const float *pp = _hp.players[i]; pp[3] > 0.5f) {
                for (int c = 0; c < 3; ++c) in.stand[i][c] = V[9 + c] + V[c] * pp[0] + V[3 + c] * (pp[1] + 10.0f) + V[6 + c] * pp[2];
                in.stand[i][3] = 1;
            }
    [self takeGlow:in];
    [self takeLook:in];
    [self takeRayScene:in];
    in.overhead = _fs.lamp_lit;   // indoors: shadows from overhead (the blobs' place)
    [self takeLamps:in];
    [self takeShafts:in];
    in.rt_verts = _rt_world.data();
    in.rt_tris = (uint32_t)(_fs.rt_verts.size() / 9);
    _fs.rt_cols.resize(in.rt_tris, 0x808080u);   // (any pushed without one: grey)
    in.rt_cols = _fs.rt_cols.data();
    in.drop_n = scene::drop_boxes(_fs.rt_cols.data(), in.rt_verts, in.rt_tris, _hp.players[0], in.drop, in.drop_round);
    std::memcpy(in.proj, _hp.proj, sizeof in.proj);
    scene::clip_rows(in.proj, _yscale, _yshift);   // (a tall view: clip y narrowed, as the triangles')
    [self takeSun:in];
    [self takeSky:in];
    [self takeShadows:in];
    in.ao = g_set.ao;
    in.reflections = g_set.reflections;
    in.outlines = g_set.outlines;
    [self takeBloom:in];
    [self takeSunRays:in];
    in.out_w = p.out_w;
    in.out_h = p.out_h;
    in.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    in.temporal = p.temporal;
    in.spatial = g_set.upscaler != 0;
    in.void_fill = _void_paint;   // (the room's edge in view: painted over -- voidfill_kernel)
    in.jitter[0] = p.jitter[0];
    in.jitter[1] = p.jitter[1];
    [self takeCut:in];
    [self takeWaves:in];
    [self takeMotionBlur:in];
    [self takeFlight:in];
    [self takeAdaptation:in];
    [self takeHaze:in];
    [self takeWater:in];
    if (in.shadows || in.shadow_map || in.ao || in.reflections || in.outlines || in.bloom || in.haze || in.sun_on > 0.001f || in.water[0] > 0.5f || p.scale < 1.0f || p.temporal || in.void_fill || in.silhouette || in.mg_glow || in.grade_on || in.dof[2] > 0.001f || in.adapt[0] > 0 || in.mblur_track || in.wave_n > 0 || in.flight[2] > 0 || in.flight[4] > 0 || in.flight[6] > 0 || (in.shafts > 0 && (in.win_n > 0 || in.lamp_n > 0)))
        _t3_out = [_post process:p.cb input:in];
}

@end

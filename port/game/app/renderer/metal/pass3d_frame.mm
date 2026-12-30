// What every batch of the 3D pass is lit and marked by (pass3d.h): the lights and fog (Frame3), and the world's marks
// (Prints: footprints, wakes, the water and lamps about, feet settled in snow and sand, lava's glow).
#include "renderer/metal/pass3d.h"

@implementation GameRenderer (Pass3DFrame)

// Toward the sun, in the world (y up): where this area's sky draws it, else as in the castle grounds' sky (indoors
// always that one: not the sky's sun or moon). Its bearing, but at least 55 degrees up: the skies' suns are low (35),
// and the hills round a course then put the whole of it in shade
- (void)sunInWorld:(float *)sun {
    auto sw = _fs.indoor_area ? _sun_world.end() : _sun_world.find(_hp.sublevel);
    static const float kCastle[3] = {-0.006f, 0.578f, 0.816f};
    for (int k = 0; k < 3; ++k) sun[k] = sw != _sun_world.end() ? sw->second[k] : kCastle[k];
    const float hz = std::sqrt(sun[0] * sun[0] + sun[2] * sun[2]), el = std::atan2(sun[1], hz), e2 = std::max(el, 0.96f);
    if (hz > 1e-4f) { sun[0] = sun[0] / hz * std::cos(e2); sun[2] = sun[2] / hz * std::cos(e2); sun[1] = std::sin(e2); }
}

- (Frame3)frameLights {
    Frame3 f{};
    {   // player one in eye space, for the occluder fade (tri_shade); the world's up likewise
        const float *V = _fx_view, *pp = _fs.draw_pl[0];   // (where he is drawn: part-way on an in-between)
        // (not once he has gone into a painting: the painting hides him there, as the game means -- the
        // fade cut a hole in it and he showed through)
        static const bool cone = std::getenv("SM64DS_CONE_FADE") != nullptr;   // (the whole object fades now: the build's _fs.obj_fade)
        if (cone && _hp.play && pp[3] > 0.5f && !_hp.in_painting && !g_cam_override_on() && g_set.cam_style) {
            for (int c = 0; c < 3; ++c)
                f.player[c] = V[9 + c] + V[0 * 3 + c] * pp[0] + V[1 * 3 + c] * (pp[1] + 10.0f) + V[2 * 3 + c] * pp[2];   // (his middle)
            f.player[3] = f.player[2] < -20.0f ? 1.0f : 0.0f;   // (in front of the camera, not at it)
        }
        for (int c = 0; c < 3; ++c) f.up[c] = V[1 * 3 + c];
    }
    for (int i = 0; i < 4; ++i) {
        for (int k = 0; k < 3; ++k) { f.light_dir[i][k] = _hp.lights[i][k]; f.light_col[i][k] = _hp.lights[i][3 + k]; }
    }
    const uint32_t fc = _hp.fog_color;
    f.fog_color[0] = (fc & 31) / 31.0f; f.fog_color[1] = ((fc >> 5) & 31) / 31.0f;
    f.fog_color[2] = ((fc >> 10) & 31) / 31.0f; f.fog_color[3] = ((fc >> 16) & 31) / 31.0f;
    f.fog_offset = (float)(_hp.fog_offset & 0x7FFF);
    f.fog_step = (float)(0x400 >> ((_hp.disp3dcnt >> 8) & 15));
    f.fog_on = g_set.fog && (_hp.disp3dcnt & 0x80);
    f.fog_alpha_only = (_hp.disp3dcnt >> 6) & 1;
    f.wbuffer = (_hp.disp3dcnt >> 16) & 1;
    if ([] { static const bool on = std::getenv("SM64DS_WB_TRACE") != nullptr; return on; }() && _hp.frame % 100 == 0)   // debugging
        std::fprintf(stderr, "wbuffer %u: %d (sublevel %u)\n", _hp.frame, f.wbuffer, _hp.sublevel);
    static const int mat_debug = std::getenv("SM64DS_MAT_DEBUG") ? std::atoi(std::getenv("SM64DS_MAT_DEBUG")) : 0;
    f.mat_debug = mat_debug;   // debugging: 1 no relief shading, 2 no specular, 3 show the relief normal, 4 show the map
    for (int i = 0; i < 32; ++i) f.fog_table[i] = (float)((_hp.fog_table[i / 4] >> ((i % 4) * 8)) & 0x7F);
    f.per_pixel = g_set.lighting;
    if (g_set.rim_light) {   // rim lighting: the DS's first light's colour toward white; a little less indoors
        for (int k = 0; k < 3; ++k) f.rim[k] = 0.55f + 0.45f * std::clamp(f.light_col[0][k], 0.0f, 1.0f);
        f.rim[3] = _fs.lamp_lit ? 0.4f : 0.55f;
    }
    {   // the port's surface shading's light: the world's sun (the shadows' own), in the drawn camera's eye space
        float sun[3];
        [self sunInWorld:sun];
        // indoors: the room's own light from overhead, the lamps' leaning it their way (tri_shade's key_light)
        if (_fs.lamp_lit) { sun[0] = 0; sun[1] = 1; sun[2] = 0; }
        for (int j = 0; j < 3; ++j) { f.sun[j] = 0; for (int i = 0; i < 3; ++i) f.sun[j] += sun[i] * _fx_view[i * 3 + j]; }
        f.sun[3] = _fs.lamp_lit ? 1.0f : 0.0f;
    }
    f.cel = g_set.outlines;
    return f;
}

- (void)addFootprints:(Prints &)pr {
    const float now = (float)(_hp.frame / DS_HZ);
    for (const Print &q : _fs.footprints.prints) {
        if (pr.n >= 96) break;
        pr.p[pr.n][0] = q.x; pr.p[pr.n][1] = q.y; pr.p[pr.n][2] = q.z; pr.p[pr.n][3] = q.heading;
        pr.q[pr.n][0] = now - q.time; pr.q[pr.n][1] = q.side;
        pr.q[pr.n][2] = std::clamp((25.0f - (now - q.time)) / 8.0f, 0.0f, 1.0f);
        pr.q[pr.n][3] = q.wet;
        if (q.wet > 0 && now - q.time < 6.0f) pr.wet = 1;
        ++pr.n;
    }
}

// wakes: the players and moving actors now and along their recent paths (the
// grass's trail), newest first; the shader keeps those at the water's height
- (void)addWakes:(Prints &)pr {
    const float now = (float)(_hp.frame / DS_HZ);
    auto add_wake = [&](const float *xyz, float age) {
        if (pr.wake_n[0] >= 16 || age > 2.5f) return;
        for (int j = 0; j < 3; ++j) pr.wake[pr.wake_n[0]][j] = xyz[j];
        pr.wake[pr.wake_n[0]++][3] = age;
    };
    static const bool no_wakes = std::getenv("SM64DS_NO_WAKES") != nullptr;   // debugging
    for (int i = 0; i < 4 && !no_wakes; ++i)
        if (_hp.players[i][3] > 0.5f) add_wake(_hp.players[i], 0);
    for (size_t back = 1; back < 12 && pr.wake_n[0] < 16 && !no_wakes; back += 2)
        for (int i = 0; i < 4; ++i)
            if (_fs.trail[i].size() >= back) {
                const auto &e = _fs.trail[i][_fs.trail[i].size() - back];
                add_wake(e.data(), now - e[3]);
            }
    for (const auto &[id, tr] : _fs.mover_trail)
        if (!tr.empty()) add_wake(tr.back().data(), now - tr.back()[3]);
}

- (void)addWeather:(Prints &)pr {
    pr.clouds = _fs.outdoors && g_set.ambience ? 0.3f : 0.0f;
    if (g_set.ambience && [self weatherStage] == 12) {
        // lightning: every 8 to 20 s, a double flash (a bright one, then a weaker one); dimmer
        // inside the mansion, as through its windows
        const double tt = _hp.frame / DS_HZ, start = storm_last_strike(tt), d = tt - start;
        float f = storm_flash(d);
        if (std::getenv("SM64DS_FLASH")) f = 1.0f;   // debugging: a flash now
        pr.storm[0] = f * (_fs.storm_indoors ? 0.35f : 1.0f);
    }
    pr.wake_n[3] = !g_set.ambience ? 0 : stage_weather([self weatherStage]) == 1 ? 1   // snow glints
                 : [self weatherStage] == 28 ? 2 : 0;                                    // Rainbow Ride's coloured cloud shadows
    pr.time = (float)std::fmod(_hp.frame / DS_HZ, 3600.0);
}

// players in snow or deep sand: settled in while they stand (their feet's soles under
// its surface, a pressed print with the snow or sand pushed up about it), less on the move
- (void)addSettled:(Prints &)pr {
    static const bool no_sink = std::getenv("SM64DS_NO_SINK") != nullptr;   // debugging: without it
    const int w = g_set.ambience && !no_sink ? stage_weather([self weatherStage]) : 0;
    const int steps = std::clamp((int)(_hp.frame - _sink_frame), 1, 240);   // game frames since (a batch run draws few)
    _sink_frame = _hp.frame;
    for (int i = 0; i < NS; ++i) {
        _fs.sink_depth[i] = 0;
        _sink_amt[i] = 0;
        _fs.subj_id[i] = 0;
        const float *pp = _fs.subj_now[i];
        for (int k = 0; k < 4; ++k) _fs.subj_at[i][k] = pp[k];
        if (pp[3] <= 0) continue;
        const uint32_t sid = (uint32_t)pp[4];
        _fs.subj_id[i] = sid;
        auto [it, fresh] = _sink_state.try_emplace(sid, SinkState{{pp[0], pp[1], pp[2]}, 0.0f, _hp.frame});
        SinkState &ss = it->second;
        const bool on = _fs.soft_under[i] > -1e8f && pp[1] - _fs.soft_under[i] < 0.3f;
        const float mv = std::hypot(pp[0] - ss.last[0], pp[2] - ss.last[2]), dy = std::fabs(pp[1] - ss.last[1]);
        for (int k = 0; k < 3; ++k) ss.last[k] = pp[k];
        const int st2 = std::clamp((int)(_hp.frame - ss.seen), 1, 240);
        ss.seen = _hp.frame;
        const float target = on && dy < 0.05f * st2 ? (mv < 0.02f * st2 ? 1.0f : 0.5f) : 0.0f;
        const float rate = target > ss.amt ? 0.06f : 0.25f;   // settles slowly, lifts quickly
        ss.amt += (target - ss.amt) * (1.0f - std::pow(1.0f - rate, (float)st2));
        _sink_amt[i] = ss.amt;
        if (_sink_amt[i] < 0.01f || !w) continue;
        pr.sink[i][0] = pp[0]; pr.sink[i][1] = _fs.soft_under[i]; pr.sink[i][2] = pp[2];
        pr.sink[i][3] = _sink_amt[i] * (w == 1 ? 1.3f : 0.9f);   // snow takes the feet deeper than sand
        _fs.sink_depth[i] = pr.sink[i][3];
        int fs = -1;   // this subject's soles, measured where it stood last frame
        for (int q = 0; q < NS && fs < 0; ++q) if (_fs.feet_id[q] == sid) fs = q;
        for (int f = 0; f < 2 && fs >= 0; ++f) {
            const float *ft = _fs.feet[fs * 2 + f];
            if (ft[3] <= 0) continue;
            pr.foot[i * 2 + f][0] = ft[0]; pr.foot[i * 2 + f][1] = ft[1]; pr.foot[i * 2 + f][2] = ft[2]; pr.foot[i * 2 + f][3] = pr.sink[i][3];
            pr.foot_e[i * 2 + f][0] = ft[3]; pr.foot_e[i * 2 + f][1] = ft[4]; pr.foot_e[i * 2 + f][2] = _fs.soft_under[i];
        }
        pr.sink_col[3] = 1;
        for (int j = 0; j < 3; ++j) pr.sink_col[j] = _fs.soft_col[i][j];   // the floor's own colour there
        if ([] { static const bool on = std::getenv("SM64DS_SINK_TRACE") != nullptr; return on; }()) std::fprintf(stderr, "sink %u: subject %d amt %.2f col %.3f %.3f %.3f\n", _hp.frame, i, _sink_amt[i], _fs.soft_col[i][0], _fs.soft_col[i][1], _fs.soft_col[i][2]);
    }
    for (auto it = _sink_state.begin(); it != _sink_state.end();)   // forget subjects long gone
        it = _hp.frame - it->second.seen > 600 ? _sink_state.erase(it) : std::next(it);
}

// lava's height about the camera, from the pools' cells (for its glow on what stands in it)
- (void)addLavaGlow:(Prints &)pr {
    for (auto &q : pr.lava_g) for (float &v : q) v = -1e9f;
    static const bool no_glow = std::getenv("SM64DS_NO_LAVA_GLOW") != nullptr;   // debugging: without it
    if (!_fs.lava_glow.empty() && g_set.ambience && !no_glow) {
        const float *V = _fx_view;
        float cam[3];
        for (int r = 0; r < 3; ++r) cam[r] = -(V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]);
        const int ox = (int)std::floor(cam[0] / 22) - 24, oz = (int)std::floor(cam[2] / 22) - 24;
        pr.lava_o[0] = (float)ox; pr.lava_o[1] = (float)oz;
        for (size_t i = 0; i + 2 < _fs.lava_glow.size(); i += 3) {
            const int gx = (int)std::floor(_fs.lava_glow[i] / 22) - ox, gz = (int)std::floor(_fs.lava_glow[i + 1] / 22) - oz;
            if (gx < 0 || gx > 47 || gz < 0 || gz > 47) continue;
            float &v = pr.lava_g[(gz * 48 + gx) / 4][(gz * 48 + gx) % 4];
            v = std::max(v, _fs.lava_glow[i + 2]);
            pr.lava_o[3] = 1;
        }
    }
}

// The world's marks this frame, for sand, snow and water, as the shaders read them
- (id<MTLBuffer>)framePrints {
    Prints pr{};
    const float *v = _fx_view;
    for (int k = 0; k < 3; ++k) { pr.r0[k] = v[k]; pr.r1[k] = v[3 + k]; pr.r2[k] = v[6 + k]; pr.t[k] = v[9 + k]; }
    [self addFootprints:pr];
    [self addWakes:pr];
    [self addWeather:pr];
    for (const auto &bx : _fs.water_boxes) {
        const int i = pr.wake_n[1]++;
        for (int j = 0; j < 4; ++j) pr.wbox[i][j] = bx[j];
        pr.wlev[i][0] = bx[4];
    }
    for (const auto &L : _fs.lights) {
        const int i = pr.wake_n[2]++;
        for (int j = 0; j < 4; ++j) { pr.lpos[i][j] = L[j]; pr.lcol[i][j] = L[4 + j]; }
    }
    [self addSettled:pr];
    [self addLavaGlow:pr];
    return [_device newBufferWithBytes:&pr length:sizeof pr options:MTLResourceStorageModeShared];
}

@end

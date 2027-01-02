// The Mac renderer's world effects: grass and flowers drawn, butterflies and leaves, the weather, bursts, bubbles,
// water shadows, VS's star / slide portal / ammo cards: GameRenderer (WorldFx).
#include "renderer/metal/game_renderer.h"
#include "renderer/metal/samplers.h"

@implementation GameRenderer (WorldFx)

// The stage's weather (snow, sand) and embers over lava, after the scene so it hides them.
- (int)weatherStage {
    static const char *force = std::getenv("SM64DS_FORCE_STAGE");   // debugging: another stage's weather
    return force ? std::atoi(force) : (int)_hp.sublevel;
}

// ---- grass and meadow flowers -------------------------------------------------------------
// The blades of every grass triangle near the camera: made once per triangle and
// 32-unit world cell (by where they lie in the world, so they never move), a
// stable share kept by distance (thinning out from 180 to 420 units), only what
// is in front.
// Butterflies: one for each flower patch (a 24-unit cell holding 4+ flowers) in
// view, its colour from the cell; petals from flowers a player runs through.
- (void)gatherFlutters {
    _flutters.clear();
    const float now = (float)(_hp.frame / DS_HZ);
    std::unordered_map<uint64_t, std::array<float, 5>> patch;   // cell -> sum x, y, z, n, colour
    for (const Blade &b : _fs.grass.flower_inst) {
        const int cx = (int)std::floor(b.pos_seed[0] / 24.0f), cz = (int)std::floor(b.pos_seed[2] / 24.0f);
        auto &a = patch[((uint64_t)(uint32_t)cx << 32) | (uint32_t)cz];
        a[0] += b.pos_seed[0]; a[1] += b.pos_seed[1]; a[2] += b.pos_seed[2]; a[3] += 1; a[4] = (float)b.col;
    }
    static const float wings[5][3] = {{1.0f, 0.95f, 0.55f}, {1.0f, 0.62f, 0.2f}, {0.6f, 0.78f, 1.0f}, {1.0f, 1.0f, 0.97f}, {0.95f, 0.55f, 0.85f}};
    // a patch's room: from its centre, 16 ways round at three of the heights it flies at, how far
    // to the nearest solid triangle (the ray tracer's: walls, hedges, the fences' posts), up to 34;
    // measured once per patch (the walls do not move)
    const float *v = _fx_view;
    if (_bfly_room.size() > 4096) _bfly_room.clear();
    int measured = 0;
    auto room = [&](uint64_t cell, float hx, float hy, float hz) -> std::array<float, 2> {
        const uint64_t ck = cell ^ ((uint64_t)(uint32_t)_hp.sublevel << 56) ^ ((uint64_t)(int64_t)std::lround(hy / 8) * 0x9E3779B97F4A7C15ull);
        // measured from what is drawn now -- a wall behind the camera is not -- so again every two
        // seconds or so, keeping the tightest room and the highest ground found
        auto it = _bfly_room.find(ck);
        const bool have = it != _bfly_room.end();
        if (have && (_hp.frame - (uint32_t)it->second[2] < 120 || measured >= 12)) return {it->second[0], it->second[1]};
        if (!have && measured >= 12) return {10.0f, 0.0f};   // a dozen a frame; the rest wait (circling closer in meanwhile)
        ++measured;
        const float R = 34;
        float best = R, rise = 0;
        const size_t nt = _fs.rt_verts.size() / 9;
        const float *T = _fs.rt_verts.data();
        auto to_eye = [&](const float *w, float *e) { for (int k = 0; k < 3; ++k) e[k] = w[0] * v[k] + w[1] * v[3 + k] + w[2] * v[6 + k] + v[9 + k]; };
        auto dir_eye = [&](const float *w, float *e) { for (int k = 0; k < 3; ++k) e[k] = w[0] * v[k] + w[1] * v[3 + k] + w[2] * v[6 + k]; };
        float c[3];
        { const float wc[3] = {hx, hy + 9, hz}; to_eye(wc, c); }
        for (size_t i = 0; i < nt; ++i) {
            const float *a = T + i * 9;
            float lo[3], hi[3];
            for (int k = 0; k < 3; ++k) { lo[k] = std::min({a[k], a[3 + k], a[6 + k]}); hi[k] = std::max({a[k], a[3 + k], a[6 + k]}); }
            bool near = true;
            for (int k = 0; k < 3; ++k) near = near && c[k] > lo[k] - R && c[k] < hi[k] + R;
            if (!near) continue;
            const float e1[3] = {a[3] - a[0], a[4] - a[1], a[5] - a[2]}, e2[3] = {a[6] - a[0], a[7] - a[1], a[8] - a[2]};
            // a wall (steep: walls, hedges, posts) or ground (the rest: its rise under the circle)
            float ne[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            const float nl = std::sqrt(ne[0] * ne[0] + ne[1] * ne[1] + ne[2] * ne[2]);
            if (nl < 1e-9f) continue;
            const float up = std::fabs(v[3] * ne[0] + v[4] * ne[1] + v[5] * ne[2]) / nl;   // the world's up in the eye: v's second row
            auto hit = [&](const float *o, const float *d) -> float {   // Moller-Trumbore: the distance, or -1
                const float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
                const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
                if (std::fabs(det) < 1e-9f) return -1;
                const float inv = 1 / det, s0[3] = {o[0] - a[0], o[1] - a[1], o[2] - a[2]};
                const float uu = (s0[0] * p[0] + s0[1] * p[1] + s0[2] * p[2]) * inv;
                if (uu < 0 || uu > 1) return -1;
                const float qv[3] = {s0[1] * e1[2] - s0[2] * e1[1], s0[2] * e1[0] - s0[0] * e1[2], s0[0] * e1[1] - s0[1] * e1[0]};
                const float vv = (d[0] * qv[0] + d[1] * qv[1] + d[2] * qv[2]) * inv;
                if (vv < 0 || uu + vv > 1) return -1;
                return (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) * inv;
            };
            if (up > 0.5f) {   // ground: how high it comes under the circle (straight down onto it, 8 ways round)
                for (int q = 0; q < 8; ++q) {
                    const float ang = 6.2831853f * q / 8;
                    const float wo[3] = {hx + 16 * std::cos(ang), hy + 40, hz + 16 * std::sin(ang)}, wd[3] = {0, -1, 0};
                    float o[3], d[3];
                    to_eye(wo, o); dir_eye(wd, d);
                    const float tt = hit(o, d);
                    if (tt > 0 && tt < 70) rise = std::max(rise, 40 - tt);
                }
                continue;
            }
            for (int hgt = 0; hgt < 3; ++hgt)
                for (int q = 0; q < 16; ++q) {
                    const float ang = 6.2831853f * q / 16;
                    const float wo[3] = {hx, hy + 6.0f + 3.0f * hgt, hz}, wd[3] = {std::cos(ang), 0, std::sin(ang)};
                    float o[3], d[3];
                    to_eye(wo, o); dir_eye(wd, d);
                    const float tt = hit(o, d);
                    if (tt > 0 && tt < best) best = tt;
                }
        }
        // on steep ground a smaller circle, rather than flying high over the flowers: the
        // ground rises about in step with the circle's size, so a circle that rises at most 8
        if (rise > 8) { best = std::min(best, 4.0f + 16.0f * 8.0f / rise); rise = 8; }
        if (have) { best = std::min(best, it->second[0]); rise = std::max(rise, it->second[1]); }
        _bfly_room[ck] = {best, rise, (float)_hp.frame};
        return {best, rise};
    };
    for (const auto &[cell, a] : patch) {
        if (a[3] < 4 || _flutters.size() >= 48) continue;
        const uint32_t h = (uint32_t)(cell * 0x9E3779B97F4A7C15ull >> 33);
        const float *wc = wings[h % 5];
        // circling the patch's cell centre (not the average of the flowers in view,
        // which changes as they come and go), at their ground height
        const float hx = ((int32_t)(cell >> 32) + 0.5f) * 24.0f, hz = ((int32_t)(uint32_t)cell + 0.5f) * 24.0f;
        const std::array<float, 2> rm = room(cell, hx, a[1] / a[3], hz);   // the room to the walls, the ground's rise (it flies that much higher)
        if ([] { static const bool on = std::getenv("SM64DS_GRASS_TRACE") != nullptr; return on; }()) std::fprintf(stderr, "butterfly %u: patch %.0f %.0f %.0f, room %.1f, rise %.1f\n", _hp.frame, hx, a[1] / a[3], hz, rm[0], rm[1]);
        Flutter f{{hx, a[1] / a[3] + rm[1], hz, (float)(h & 0xFFFF) / 65536.0f}, {wc[0], wc[1], wc[2], -1.0f - rm[0]}};
        _flutters.push_back(f);
    }
    // fish: a small school circling each stand of seaweed in view (drawn with the butterflies:
    // col.w -1000 - each one's place in its school)
    {
        std::unordered_map<uint64_t, std::array<float, 4>> stands;   // 40-unit cell -> sum x, y, z, n
        for (const Blade &b : _fs.grass.grass_inst) {
            if (!(b.flags & 16u)) continue;
            const int cx = (int)std::floor(b.pos_seed[0] / 40.0f), cz = (int)std::floor(b.pos_seed[2] / 40.0f);
            auto &a = stands[((uint64_t)(uint32_t)cx << 32) | (uint32_t)cz];
            a[0] += b.pos_seed[0]; a[1] += b.pos_seed[1]; a[2] += b.pos_seed[2]; a[3] += 1;
        }
        static const float scales[3][3] = {{0.62f, 0.72f, 0.86f}, {1.0f, 0.56f, 0.22f}, {0.95f, 0.85f, 0.35f}};   // silver-blue, orange, yellow
        int schools = 0;
        for (const auto &[cell, a] : stands) {
            if (a[3] < 6 || schools >= 10) continue;
            ++schools;
            const uint32_t h = (uint32_t)(cell * 0xC2B2AE3D27D4EB4Full >> 33);
            const float *col = scales[h % 3];
            const float hx = ((int32_t)(cell >> 32) + 0.5f) * 40.0f, hz = ((int32_t)(uint32_t)cell + 0.5f) * 40.0f;
            const int n = 4 + (int)(h % 4);
            for (int i = 0; i < n; ++i)
                _flutters.push_back(Flutter{{hx, a[1] / a[3], hz, (float)(h & 0xFFFF) / 65536.0f}, {col[0], col[1], col[2], -1000.0f - (float)i}});
        }
    }
    // petals: a player running through the flowers lifts a few
    for (int i = 0; i < 4; ++i) {
        const float *pp = _hp.players[i];
        if (pp[3] < 0.5f || _fs.trail[i].size() < 2 || now < _petal_next[i]) continue;
        const auto &a = _fs.trail[i][_fs.trail[i].size() - 2];
        if (std::hypot(pp[0] - a[0], pp[2] - a[2]) < 0.6f) continue;   // standing
        for (const Blade &b : _fs.grass.flower_inst)
            if (std::hypot(b.pos_seed[0] - pp[0], b.pos_seed[2] - pp[2]) < 3.0f && std::fabs(b.pos_seed[1] - pp[1]) < 4.0f) {
                for (int k = 0; k < 3; ++k)
                    _fs.petals.push_back(Petal{b.pos_seed[0], b.pos_seed[1], b.pos_seed[2], now, b.pos_seed[3] + k * 0.31f, b.col});
                _petal_next[i] = now + 0.15f;
                break;
            }
    }
    while (!_fs.petals.empty() && (now - _fs.petals.front().born > 1.4f || _fs.petals.size() > 120)) _fs.petals.erase(_fs.petals.begin());
    for (const Petal &q : _fs.petals) {
        Flutter f{{q.x, q.y, q.z, q.seed}, {((q.col >> 16) & 0xFF) / 255.0f, ((q.col >> 8) & 0xFF) / 255.0f, (q.col & 0xFF) / 255.0f, q.born}};
        _flutters.push_back(f);
    }
    [self dropLeaves:now];
}

// Falling leaves: now and then a leaf comes off a round tree's crown and drifts down,
// turning over and carried a little downwind (the sway's +x), lies on the ground a
// moment and shrinks away. The crowns are this frame's trees (_fs.tree_pts: each tree's
// corners, gathered as they are drawn); everything else comes from the tree's place
// and the time, so a leaf is where it was whichever frames are drawn.
- (void)dropLeaves:(float)now {
    // a tree is a fan of triangles from one top corner to its feet: each top one tree,
    // as wide as its feet spread
    struct Crown { float x, z, ylo, yhi, R, leaf[3]; };
    std::vector<Crown> crowns;
    for (const TreePt &q : _fs.tree_pts) {
        if (q.up < 0.99f) continue;
        bool seen = false;
        for (const Crown &k : crowns) seen = seen || (std::fabs(k.x - q.x) < 4 && std::fabs(k.z - q.z) < 4 && std::fabs(k.yhi - q.y) < 4);
        if (!seen) crowns.push_back({q.x, q.z, q.y, q.y, 0, {q.leaf[0], q.leaf[1], q.leaf[2]}});
    }
    for (Crown &k : crowns) {
        float lo = k.yhi;
        for (const TreePt &q : _fs.tree_pts)
            if (q.up < 0.01f && q.y < k.yhi && std::hypot(q.x - k.x, q.z - k.z) < 0.9f * (k.yhi - q.y)) lo = std::min(lo, q.y);
        k.ylo = lo;
        for (const TreePt &q : _fs.tree_pts)
            if (q.up < 0.01f && std::fabs(q.y - lo) < 2 && std::hypot(q.x - k.x, q.z - k.z) < 0.9f * (k.yhi - lo)) k.R = std::max(k.R, std::hypot(q.x - k.x, q.z - k.z));
    }
    auto hash = [](uint64_t h, uint32_t i) {
        uint64_t z = h + 0x9E3779B97F4A7C15ull * (i + 1);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return (float)((z ^ (z >> 31)) >> 40) / 16777216.0f;
    };
    const float *v = _fx_view;
    float cam[3];
    for (int i = 0; i < 3; ++i) cam[i] = -(v[9] * v[i * 3] + v[10] * v[i * 3 + 1] + v[11] * v[i * 3 + 2]);
    static const bool trace = std::getenv("SM64DS_GRASS_TRACE") != nullptr;
    int n = 0;
    for (const Crown &c : crowns) {
        const float cx = c.x, cz = c.z, R = c.R * 0.6f;   // the crown's own breadth, inside the picture's
        const float H = c.yhi - c.ylo;
        if (R < 2 || H < 4 || std::hypot(cx - cam[0], cz - cam[2]) > 600) continue;
        if (trace) std::fprintf(stderr, "tree %u: at %.0f %.0f %.0f, half-width %.1f, height %.1f\n", _hp.frame, cx, c.ylo, cz, R, H);
        const uint64_t id = ((uint64_t)(uint32_t)(int)std::lround(cx / 16) << 32) ^ (uint32_t)(int)std::lround(cz / 16);
        const float P = 2.2f, rest = 1.6f, shrink = 0.6f;   // a chance of a leaf every P seconds; it lies rest s, then shrinks
        const float fall = 5.5f;                            // seconds from the crown to the ground, about
        const int64_t s1 = (int64_t)std::floor(now / P);
        for (int64_t sl = s1 - (int64_t)std::ceil((fall * 1.4f + rest + shrink) / P) - 1; sl <= s1; ++sl) {
            const uint64_t hs = id * 0xC2B2AE3D27D4EB4Full ^ (uint64_t)sl * 0x165667B19E3779F9ull;
            if (hash(hs, 0) > 0.5f) continue;                  // about one leaf in two slots
            const float born = ((float)sl + hash(hs, 1)) * P, age = now - born;
            const float y0 = c.ylo + H * (0.3f + 0.35f * hash(hs, 4));   // from the crown's lower half
            const float T = fall * (0.7f + 0.6f * hash(hs, 5)) * (y0 - c.ylo) / std::max(H * 0.6f, 1.0f);
            if (age < 0 || age > T + rest + shrink) continue;
            const float tf = std::min(age, T), drop = tf / T;
            const float sw = std::sin(tf * 1.9f + hash(hs, 6) * 6.28f) * R * 0.18f;   // swinging side to side as it falls
            // A tree is a flat picture the DS turns square to the view -- leaning back as the
            // camera looks down, not just turned toward it -- and a leaf behind it is hidden by
            // it. So a leaf is placed on the picture's own plane (through its top corner, square
            // to the view: across it by the camera's right, down it by the world's up, pushed
            // back onto the plane along the view), then a hair toward the camera so the picture
            // does not cut it, and drifts further out as it falls. It turns with the tree as the
            // camera moves, as the picture does; the wind carries it downwind in the world.
            const float yf = y0 + (c.ylo + 0.4f - y0) * (drop * (0.85f + 0.15f * drop));
            const float rx = v[0], ry = v[3], rz = v[6];       // the camera's right, in the world
            const float fx = -v[2], fy = -v[5], fz = -v[8];    // and where it looks
            const float across = (hash(hs, 2) * 2 - 1) * R * 0.9f + sw;
            float px = c.x + rx * across, py = yf + ry * across, pz = c.z + rz * across;
            const float onto = (px - c.x) * fx + (py - c.yhi) * fy + (pz - c.z) * fz;   // off the plane, along the view
            const float out = 1.0f + 0.8f * hash(hs, 3) + R * 0.3f * std::sqrt(drop);   // toward the camera: a hair, then away as it falls
            px -= fx * (onto + out); py -= fy * (onto + out); pz -= fz * (onto + out);
            const float y = std::max(py, c.ylo + 0.4f);   // on the ground at the last
            float x = px + tf * R * 0.07f, z = pz + tf * R * 0.025f;
            const float size = age > T + rest ? 1.0f - (age - T - rest) / shrink : 1.0f;
            const float shade = 1.08f + 0.25f * hash(hs, 7), yellow = hash(hs, 8) < 0.3f ? 0.45f : 0.0f;   // lighter than the crown, so it reads against it; some yellowing
            Flutter f{{x, y, z, -1.0f - hash(hs, 9)},
                      {std::min(1.0f, (c.leaf[0] + yellow) * shade), std::min(1.0f, c.leaf[1] * shade), c.leaf[2] * shade * (1 - yellow), size}};
            _flutters.push_back(f);
            if (trace) std::fprintf(stderr, "leaf %u: %.1f %.1f %.1f size %.2f\n", _hp.frame, x, y, z, size);
            if (++n >= 64) return;
        }
    }
}

- (void)drawGrass:(id<MTLRenderCommandEncoder>)enc {
    if (_fs.grass.grass_inst.empty() || !g_set.grass || !_grass_pipe) return;
    GrassP p{};
    std::memcpy(p.proj, _hp.proj, sizeof p.proj);
    scene::clip_rows(p.proj, _yscale, _yshift);   // (a tall view: clip y narrowed, as the triangles')
    const float *v = _fx_view;
    for (int k = 0; k < 3; ++k) { p.r0[k] = v[k]; p.r1[k] = v[3 + k]; p.r2[k] = v[6 + k]; p.t[k] = v[9 + k]; }
    const float now = (float)(_hp.frame / DS_HZ);
    for (int i = 0; i < 3; ++i) p.cam[i] = -(v[9] * v[i * 3] + v[10] * v[i * 3 + 1] + v[11] * v[i * 3 + 2]);
    p.cam[3] = (float)std::fmod(_hp.frame / DS_HZ, 3600.0);
    p.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    p.wind = 1.0f;
    p.clouds = _fs.outdoors && g_set.ambience ? 0.3f : 0.0f;
    p.range = std::getenv("SM64DS_GRASS_RANGE") ? (float)std::atof(std::getenv("SM64DS_GRASS_RANGE")) : 800.0f;
    // in a cutscene (no HUD: the intro's camera sweeps down into the meadow) the
    // blades near the camera keep low, so they never hide what is being shown
    p.near = _hp.play && !_hp.cutscene ? 6.0f : 70.0f;
    p.frost = g_set.ambience && stage_weather([self weatherStage]) == 1 ? 1.0f : 0.0f;
    // under MetalFX temporal, what sways marks itself (pos.w + 0.25: the upscaler's reactive mask);
    // otherwise nothing changes (at the edges the resolved class would)
    p.moving = g_set.upscaler == 2 && !std::getenv("SM64DS_NO_TEMPORAL") ? 0.25f : 0.0f;
    p.edge_fade = std::getenv("SM64DS_GRASS_EDGE_FADE") && std::atoi(std::getenv("SM64DS_GRASS_EDGE_FADE")) == 0 ? 0.0f : 1.0f;   // (0: comparisons, as before)
    int n = 0;
    const int cap = 64;
    for (int i = 0; i < 4 && n < cap; ++i)   // the players where they are now
        if (_hp.players[i][3] > 0.5f) { for (int j = 0; j < 3; ++j) p.trail[n][j] = _hp.players[i][j]; p.trail[n++][3] = 0; }
    for (const auto &[id, tr] : _fs.mover_trail)   // the moving actors, their last few places
        for (size_t k = tr.size(); k-- > 0 && k + 4 >= tr.size() && n < cap - 16;) {
            for (int j = 0; j < 3; ++j) p.trail[n][j] = tr[k][j];
            p.trail[n++][3] = now - tr[k][3];
        }
    for (size_t back = 1; n < cap; ++back) {   // and where the players were, the latest first
        bool any = false;
        for (int i = 0; i < 4 && n < cap; ++i) {
            if (_fs.trail[i].size() < back) continue;
            const auto &e = _fs.trail[i][_fs.trail[i].size() - back];
            for (int j = 0; j < 3; ++j) p.trail[n][j] = e[j];
            p.trail[n++][3] = now - e[3];
            any = true;
        }
        if (!any) break;
    }
    {   // the ambient sound's rustle: player one running through grass (blades about their feet)
        float rus = 0;
        const auto &tr = _fs.trail[0];
        if (g_set.ambience && _hp.players[0][3] > 0.5f && tr.size() >= 2) {
            const auto &a = tr[tr.size() - 2], &b = tr.back();
            const float dt = std::max(b[3] - a[3], 1e-3f), speed = std::hypot(b[0] - a[0], b[2] - a[2]) / dt;
            if (now - b[3] < 0.4f && speed > 6.0f) {
                int near = 0;
                for (const Blade &bl : _fs.grass.grass_inst)
                    if (std::fabs(bl.pos_seed[0] - _hp.players[0][0]) < 4 && std::fabs(bl.pos_seed[2] - _hp.players[0][2]) < 4 &&
                        std::fabs(bl.pos_seed[1] - _hp.players[0][1]) < 3 && !(bl.flags & 16u) && ++near > 40) break;
                rus = std::min(near / 40.0f, 1.0f) * std::min(speed / 20.0f, 1.0f);
            }
        }
        if (_split_index == 0) g_amb.rustle = rus;   // (player 1's)
    }
    static const bool no_push = std::getenv("SM64DS_GRASS_NOPUSH") != nullptr;   // debugging: grass the players do not part
    p.trail_n = no_push ? 0 : n;
    [enc setDepthStencilState:_depth_write];
    [enc setVertexBytes:&p length:sizeof p atIndex:4];
    [enc setFragmentBytes:&p length:sizeof p atIndex:4];
    id<MTLBuffer> blades = [_device newBufferWithBytes:_fs.grass.grass_inst.data() length:_fs.grass.grass_inst.size() * sizeof(Blade)
                                               options:MTLResourceStorageModeShared];
    [enc setRenderPipelineState:_grass_pipe];
    [enc setVertexBuffer:blades offset:0 atIndex:5];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:9 instanceCount:_fs.grass.grass_inst.size()];
    [self gatherFlutters];
    if (std::getenv("SM64DS_GRASS_TRACE")) std::fprintf(stderr, "flutters %u: %zu (%zu petals) from %zu flowers\n", _hp.frame, _flutters.size(), _fs.petals.size(), _fs.grass.flower_inst.size());
    if (!_flutters.empty() && _flutter_pipe) {
        // the butterflies come first in _flutters (col.w < 0), then the petals
        size_t nb = 0;
        while (nb < _flutters.size() && _flutters[nb].col[3] < 0) ++nb;
        id<MTLBuffer> fb = [_device newBufferWithBytes:_flutters.data() length:_flutters.size() * sizeof(Flutter)
                                               options:MTLResourceStorageModeShared];
        if (nb) {
            [enc setRenderPipelineState:_butterfly_pipe];
            [enc setVertexBuffer:fb offset:0 atIndex:5];
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:18 instanceCount:nb];
        }
        if (nb < _flutters.size()) {
            [enc setRenderPipelineState:_flutter_pipe];
            [enc setVertexBuffer:fb offset:nb * sizeof(Flutter) atIndex:5];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:_flutters.size() - nb];
        }
    }
    if (!_fs.grass.flower_inst.empty()) {
        id<MTLBuffer> flowers = [_device newBufferWithBytes:_fs.grass.flower_inst.data() length:_fs.grass.flower_inst.size() * sizeof(Blade)
                                                    options:MTLResourceStorageModeShared];
        [enc setRenderPipelineState:_flower_pipe];
        [enc setVertexBuffer:flowers offset:0 atIndex:5];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:_fs.grass.flower_inst.size()];
    }
}

// Co-op: a knocked-out player floating back in beside a teammate, in a bubble (the design) -- the game says who
// (HiresPresent::coop_bubble); round them, at their middle, a soap bubble (fx_vs kind 21)
// VS's Super Star (game_vs_super): its glow, round where it is, drawn as added light
- (void)drawSuperStar:(id<MTLRenderCommandEncoder>)enc {
    if (!_have_hp || !_hp.play || _hp.three_d > 1) return;
    if (!_hg.super_) return;   // (captureHandoff)
    const float *sp = _hg.super_d;
    const float cells[4] = {sp[0], sp[1] + 3.0f, sp[2], 22.0f};   // (view units: game / 8 -- the star's middle, 176 across)
    FxP p{};
    std::memcpy(p.proj, _hp.proj, sizeof p.proj);
    scene::clip_rows(p.proj, _yscale, _yshift);
    const float *v = _fx_view;
    for (int k = 0; k < 3; ++k) { p.r0[k] = v[k]; p.r1[k] = v[3 + k]; p.r2[k] = v[6 + k]; p.t[k] = v[9 + k]; }
    p.cam[3] = (float)std::fmod(_hp.frame / DS_HZ, 3600.0);
    p.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    p.speed = 1;
    p.kind = 23;
    p.size = 22;
    static const float col[4] = {1, 1, 1, 1};
    std::memcpy(p.color, col, 16);
    [enc setDepthStencilState:_depth_test];
    [enc setRenderPipelineState:_fx_add];
    [enc setVertexBytes:&p length:sizeof p atIndex:0];
    [enc setVertexBytes:cells length:sizeof cells atIndex:1];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:1];
}

// VS Battle on the slide: its portal back to the top (game_battle_portal), standing on the step at the back of the room
// at the bottom -- a swirling disc, its foot on the step
- (void)drawSlidePortal:(id<MTLRenderCommandEncoder>)enc {
    if (!_have_hp || !_hp.play || _hp.three_d > 1) return;
    if (!_hg.portal) return;   // (captureHandoff)
    const int32_t *wp = _hg.portal_d;
    const float r = 230.0f / 8;   // (view units: game / 8 -- 460 across, Yoshi a little over half its height)
    const float cells[4] = {wp[0] / 8.0f, wp[1] / 8.0f + r + 2.0f, wp[2] / 8.0f, r};
    FxP p{};
    std::memcpy(p.proj, _hp.proj, sizeof p.proj);
    scene::clip_rows(p.proj, _yscale, _yshift);
    const float *v = _fx_view;
    for (int k = 0; k < 3; ++k) { p.r0[k] = v[k]; p.r1[k] = v[3 + k]; p.r2[k] = v[6 + k]; p.t[k] = v[9 + k]; }
    p.cam[3] = (float)std::fmod(_hp.frame / DS_HZ, 3600.0);
    p.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    p.speed = 1;
    p.kind = 25;
    p.size = r;
    static const float col[4] = {1, 1, 1, 1};
    std::memcpy(p.color, col, 16);
    [enc setDepthStencilState:_depth_test];
    [enc setRenderPipelineState:_fx_alpha];
    [enc setVertexBytes:&p length:sizeof p atIndex:0];
    [enc setVertexBytes:cells length:sizeof cells atIndex:1];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:1];
}

// VS Battle's ammo pickups (game_battle_ammo): each a card facing the camera -- the weapon's icon and +5 -- bobbing over its block
- (void)drawAmmoCards:(id<MTLRenderCommandEncoder>)enc {
    if (!_have_hp || !_hp.play || _hp.three_d > 1 || !_fx_card) return;
    if (!_hg.ammo) return;   // (the build's end took it: captureHandoff)
    const int32_t *a = _hg.ammo_d;
    const int n = std::clamp(a[0], 0, 6);
    FxP p{};
    std::memcpy(p.proj, _hp.proj, sizeof p.proj);
    scene::clip_rows(p.proj, _yscale, _yshift);
    const float *v = _fx_view;
    for (int k = 0; k < 3; ++k) { p.r0[k] = v[k]; p.r1[k] = v[3 + k]; p.r2[k] = v[6 + k]; p.t[k] = v[9 + k]; }
    p.cam[3] = (float)std::fmod(_hp.frame / DS_HZ, 3600.0);
    p.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    p.speed = 1;
    p.kind = 26;
    [enc setDepthStencilState:_depth_write];   // (solid: its depth written, so grass drawn after it behind it stays behind -- blades and their
                                                //  shadows had come through it)
    [enc setRenderPipelineState:_fx_card];
    sm64ds_bind_samplers(_device, enc);   // (card_fs.slang: its picture through s_linear)
    for (int i = 0; i < n; ++i) {
        const int32_t *r = a + 1 + i * 4;
        id<MTLTexture> t = vs_ammo_texture(r[3], _device);
        if (!t) continue;
        const float hh = 52.0f / 8;   // (half its height, view units: a card a little shorter than a Yoshi)
        const float cells[4] = {r[0] / 8.0f, r[1] / 8.0f, r[2] / 8.0f, hh};
        p.size = hh;
        const float col[4] = {1, (float)t.width / (float)t.height, 1, 1};
        std::memcpy(p.color, col, 16);
        [enc setVertexBytes:&p length:sizeof p atIndex:0];
        [enc setVertexBytes:cells length:sizeof cells atIndex:1];
        [enc setFragmentTexture:t atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:1];
    }
}

// Shadows on the sea (game_water_shadows): a soft dark patch on the water under each ? block and player over it
- (void)drawWaterShadows:(id<MTLRenderCommandEncoder>)enc {
    if (!_have_hp || _hp.three_d > 1) return;
    if (!_hg.water) return;   // (captureHandoff)
    const int32_t *a = _hg.water_d;
    const int n = std::clamp(a[0], 0, 16);
    if (!n) return;
    std::vector<float> cells;
    for (int i = 0; i < n; ++i) {
        const int32_t *e = a + 1 + i * 5;
        const float half = e[3] / 16.0f;   // (the size a whole width, game units: half of it in view units, game / 8)
        cells.insert(cells.end(), {e[0] / 8.0f, e[1] / 8.0f + 0.25f, e[2] / 8.0f, e[4] ? -half : half});
    }
    FxP p{};
    std::memcpy(p.proj, _hp.proj, sizeof p.proj);
    scene::clip_rows(p.proj, _yscale, _yshift);
    const float *v = _fx_view;
    for (int k = 0; k < 3; ++k) { p.r0[k] = v[k]; p.r1[k] = v[3 + k]; p.r2[k] = v[6 + k]; p.t[k] = v[9 + k]; }
    p.cam[3] = (float)std::fmod(_hp.frame / DS_HZ, 3600.0);
    p.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    p.speed = 1;
    p.kind = 27;
    p.size = 1;
    static const float col[4] = {1, 1, 1, 1};
    std::memcpy(p.color, col, 16);
    [enc setDepthStencilState:_depth_test];
    [enc setRenderPipelineState:_fx_alpha];
    [enc setVertexBytes:&p length:sizeof p atIndex:0];
    [enc setVertexBytes:cells.data() length:cells.size() * sizeof(float) atIndex:1];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(cells.size() / 4)];
}

// Collection and impact effects (Graphics -> Sparkles and dust; captureHandoff's bursts): a coin's or star's sparkles
// in added light, then the landings' dust rings over the scene -- fx kind 28, sixteen pieces a burst
- (void)drawBursts:(id<MTLRenderCommandEncoder>)enc {
    if (static const bool tr = std::getenv("SM64DS_FX_TRACE") != nullptr; tr)   // (test runs)
        std::fprintf(stderr, "bursts %u: %zu drawn at %.3f s (first from %.3f)\n", _hp.frame, _hg.bursts.size() / 8,
                     std::fmod(_hp.frame / DS_HZ - _fx_sub, 3600.0), _hg.bursts.empty() ? 0.0f : _hg.bursts[3]);
    if (!_have_hp || _hp.three_d > 1 || _hg.bursts.empty() || (!g_set.impact_fx && !g_set.cannon_fx)) return;
    FxP p{};
    std::memcpy(p.proj, _hp.proj, sizeof p.proj);
    scene::clip_rows(p.proj, _yscale, _yshift);
    const float *v = _fx_view;
    for (int k = 0; k < 3; ++k) { p.r0[k] = v[k]; p.r1[k] = v[3 + k]; p.r2[k] = v[6 + k]; p.t[k] = v[9 + k]; }
    p.cam[3] = (float)std::fmod(_hp.frame / DS_HZ - _fx_sub, 3600.0);
    p.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    p.speed = 1;
    p.kind = 28;
    p.size = 1;
    static const float col[4] = {1, 1, 1, 1};
    std::memcpy(p.color, col, 16);
    [enc setDepthStencilState:_depth_test];
    for (int pass = 0; pass < 2; ++pass) {   // (0 the sparkles, added; 1 the dust)
        p.pad0 = pass;
        [enc setRenderPipelineState:pass ? _fx_alpha : _fx_add];
        [enc setVertexBytes:&p length:sizeof p atIndex:0];
        [enc setVertexBytes:_hg.bursts.data() length:_hg.bursts.size() * sizeof(float) atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(_hg.bursts.size() / 8 * 16)];
    }
}

- (void)drawBubbles:(id<MTLRenderCommandEncoder>)enc {
    if (!_have_hp || !_hp.coop_bubble || _hp.three_d > 1) return;
    if (_hp.coop_bubble & 0xF00) {   // VS Battle: a player floating back in, in a soap bubble (co-op's, without the arrows)
        std::vector<float> bub;
        for (int i = 0; i < 4; ++i)
            if ((_hp.coop_bubble >> (8 + i) & 1) && _hp.players[i][3] > 0.5f)
                bub.insert(bub.end(), {_hp.players[i][0], _hp.players[i][1] + 9.5f, _hp.players[i][2], 16.0f});
        if (!bub.empty()) {
            FxP p{};
            std::memcpy(p.proj, _hp.proj, sizeof p.proj);
            scene::clip_rows(p.proj, _yscale, _yshift);
            const float *v = _fx_view;
            for (int k = 0; k < 3; ++k) { p.r0[k] = v[k]; p.r1[k] = v[3 + k]; p.r2[k] = v[6 + k]; p.t[k] = v[9 + k]; }
            p.cam[3] = (float)std::fmod(_hp.frame / DS_HZ, 3600.0);
            p.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
            p.speed = 1;
            p.kind = 21;
            p.size = 14;
            static const float col[4] = {1, 1, 1, 1};
            std::memcpy(p.color, col, 16);
            [enc setDepthStencilState:_depth_test];
            [enc setRenderPipelineState:_fx_alpha];
            [enc setVertexBytes:&p length:sizeof p atIndex:0];
            [enc setVertexBytes:bub.data() length:bub.size() * sizeof(float) atIndex:1];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(bub.size() / 4)];
        }
        if (!(_hp.coop_bubble & 0xF)) return;
    }
    std::vector<float> cells;
    for (int i = 0; i < 4; ++i)
        if ((_hp.coop_bubble >> i & 1) && _hp.players[i][3] > 0.5f)
            cells.insert(cells.end(), {_hp.players[i][0], _hp.players[i][1] + 9.5f, _hp.players[i][2], 16.0f});   // (view units: game / 8)
    if (cells.empty()) return;
    std::vector<float> arrows;   // (over each: left / right arrows -- L / R pick a character)
    for (size_t i = 0; i + 3 < cells.size(); i += 4) arrows.insert(arrows.end(), {cells[i], cells[i + 1], cells[i + 2], 1.0f});   // (at its middle: either side of it)
    FxP p{};
    std::memcpy(p.proj, _hp.proj, sizeof p.proj);
    scene::clip_rows(p.proj, _yscale, _yshift);
    const float *v = _fx_view;
    for (int k = 0; k < 3; ++k) { p.r0[k] = v[k]; p.r1[k] = v[3 + k]; p.r2[k] = v[6 + k]; p.t[k] = v[9 + k]; }
    p.cam[3] = (float)std::fmod(_hp.frame / DS_HZ, 3600.0);
    p.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    p.speed = 1;
    p.kind = 21;
    p.size = 14;
    static const float col[4] = {1, 1, 1, 1};
    std::memcpy(p.color, col, 16);
    [enc setDepthStencilState:_depth_test];
    [enc setRenderPipelineState:_fx_alpha];
    [enc setVertexBytes:&p length:sizeof p atIndex:0];
    [enc setVertexBytes:cells.data() length:cells.size() * sizeof(float) atIndex:1];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(cells.size() / 4)];
    p.kind = 22;
    p.size = 3.4f;   // (6 x 3.4 either side: small arrows over the bubble's rim, 12 to 16 out)
    [enc setVertexBytes:&p length:sizeof p atIndex:0];
    [enc setVertexBytes:arrows.data() length:arrows.size() * sizeof(float) atIndex:1];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(arrows.size() / 4)];
}

- (void)drawWeather:(id<MTLRenderCommandEncoder>)enc {
    if (!g_set.ambience || _hp.three_d > 1) return;
    const int weather = stage_weather([self weatherStage]);
    if (!weather && _fs.lava_cells.empty() && _fs.drift_cells.empty() && _fs.mist_cells.empty() && _fs.drip_cells.empty() && _fs.mote_cells.empty() &&
        _fs.water_boxes.empty() && [self weatherStage] != 11 && [self weatherStage] != 12)
        return;
    FxP p{};
    std::memcpy(p.proj, _hp.proj, sizeof p.proj);
    scene::clip_rows(p.proj, _yscale, _yshift);   // (a tall view: clip y narrowed, as the triangles')
    const float *v = _fx_view;
    for (int k = 0; k < 3; ++k) { p.r0[k] = v[k]; p.r1[k] = v[3 + k]; p.r2[k] = v[6 + k]; p.t[k] = v[9 + k]; }
    for (int i = 0; i < 3; ++i)   // the camera: eye 0 back through the (orthonormal) view
        p.cam[i] = -(v[9] * v[i * 3] + v[10] * v[i * 3 + 1] + v[11] * v[i * 3 + 2]);
    p.cam[3] = (float)std::fmod(_hp.frame / DS_HZ, 3600.0);
    p.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    p.speed = 1;
    [enc setDepthStencilState:_depth_test];
    [enc setVertexBytes:&p length:sizeof p atIndex:0];
    // (the desert's sand once filled the air round the camera as well -- it read as snowing sand;
    // it now keeps to the ground: the gusts' skeins, the dust devils, the pyramid's streams)
    if (weather && weather != 2) {
        // per kind: box, size, colour, how many, glowing (additive)
        struct Look { float box, size, c[4]; int count; bool add; };
        static const Look looks[7] = {
            {}, {260, 0.55f, {0.97f, 0.98f, 1.0f, 0.9f}, 9000, false},      // snow
            {240, 0.38f, {0.74f, 0.58f, 0.36f, 0.7f}, 12000, false},         // sand
            {}, {160, 0.3f, {1.0f, 0.93f, 0.78f, 0.45f}, 3000, true},        // dust motes
            {220, 0.42f, {1.0f, 0.98f, 0.8f, 0.75f}, 3200, false},           // pollen
            {240, 0.6f, {2.2f, 2.0f, 1.5f, 1.0f}, 3200, true},               // sparkles
        };
        const Look &l = looks[weather];
        p.kind = weather;
        p.box = l.box;
        p.size = l.size;
        std::memcpy(p.color, l.c, 16);
        [enc setRenderPipelineState:l.add ? _fx_add : _fx_alpha];
        [enc setVertexBytes:&p length:sizeof p atIndex:0];
        static const float dummy[4] = {0, 0, 0, 0};
        [enc setVertexBytes:dummy length:sizeof dummy atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:l.count];
    }
    if (g_set.ambience && _hp.water[0] > 0.5f && !std::getenv("SM64DS_NO_UNDERWATER")) {
        // under water: specks drifting in the water about the camera, glinting now and then as they
        // turn in the light (Hazy Maze Cave's pools: murky silt, more of it, not glinting)
        const bool murky = [self weatherStage] == 13;
        static const float glint_c[4] = {0.55f, 0.75f, 0.8f, 0.55f}, silt_c[4] = {0.5f, 0.47f, 0.36f, 0.5f};
        p.kind = 20;
        p.box = 200;
        p.size = murky ? 0.42f : 0.32f;
        p.pad0 = murky ? 1 : 0;   // (fx_vs: no glint)
        std::memcpy(p.color, murky ? silt_c : glint_c, 16);
        [enc setRenderPipelineState:murky ? _fx_alpha : _fx_add];
        [enc setVertexBytes:&p length:sizeof p atIndex:0];
        static const float dummy[4] = {0, 0, 0, 0};
        [enc setVertexBytes:dummy length:sizeof dummy atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:murky ? 4000 : 2600];
        p.pad0 = 0;
    }
    auto cells_draw = [&](const std::vector<float> &v, int kind, float size, const float *col, bool add, int per) {
        if (v.empty()) return;
        p.kind = kind;
        p.size = size;
        std::memcpy(p.color, col, 16);
        [enc setRenderPipelineState:add ? _fx_add : _fx_alpha];
        [enc setVertexBytes:&p length:sizeof p atIndex:0];
        id<MTLBuffer> cb = [_device newBufferWithBytes:v.data() length:v.size() * sizeof(float) options:MTLResourceStorageModeShared];
        [enc setVertexBuffer:cb offset:0 atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)per];
    };
    static const bool dust_any = std::getenv("SM64DS_DUST_ANY") != nullptr;   // debugging: on any stage
    if (g_set.ambience && ([self weatherStage] == 11 || weather == 1 || dust_any)) {
        // Ice dust: on the penguin slide (and the snowy stages), a spray kicked up behind a player
        // going fast, more and higher the faster -- by the path's points of the last second
        std::vector<float> dust;
        const float now = (float)(_hp.frame / DS_HZ);
        for (int i = 0; i < 4; ++i) {
            const auto &tr = _fs.trail[i];
            for (size_t k = 1; k < tr.size() && dust.size() < 4 * 64; ++k) {
                const float age = now - tr[k][3], dt = tr[k][3] - tr[k - 1][3];
                if (age > 1.0f || dt <= 1e-3f) continue;
                const float speed = std::hypot(tr[k][0] - tr[k - 1][0], tr[k][2] - tr[k - 1][2]) / dt;   // units a second
                static const bool show = std::getenv("SM64DS_DUST_TRACE") != nullptr;
                if (show && k + 1 == tr.size()) std::fprintf(stderr, "dust %u: player %d speed %.1f\n", _hp.frame, i, speed);
                static const float min_speed = std::getenv("SM64DS_DUST_SPEED") ? (float)std::atof(std::getenv("SM64DS_DUST_SPEED")) : 25.0f;   // debugging
                if (speed < min_speed) continue;   // a run is about 20: sliding or skidding fast
                dust.insert(dust.end(), {tr[k][0], tr[k][1], tr[k][2], age + std::min(speed, 120.0f) * 1000.0f});
            }
        }
        if (!dust.empty()) {
            static const float ice_c[4] = {0.94f, 0.97f, 1.0f, 0.75f};
            p.kind = 16;
            p.size = 1.3f;
            std::memcpy(p.color, ice_c, 16);
            [enc setRenderPipelineState:_fx_alpha];
            [enc setVertexBytes:&p length:sizeof p atIndex:0];
            id<MTLBuffer> cb = [_device newBufferWithBytes:dust.data() length:dust.size() * sizeof(float) options:MTLResourceStorageModeShared];
            [enc setVertexBuffer:cb offset:0 atIndex:1];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(dust.size() / 4 * 16)];
        }
    }
    if (g_set.ambience && !_fs.water_boxes.empty()) {
        // Silt: where a player or a moving creature (the eel, a fish) goes through the water, a
        // little cloud stirs up behind it and settles -- by its path's points of the last two seconds
        std::vector<float> silt;
        const float now = (float)(_hp.frame / DS_HZ);
        auto under = [&](const float *q) {
            for (const auto &bx : _fs.water_boxes)
                if (q[0] > bx[0] && q[0] < bx[2] && q[2] > bx[1] && q[2] < bx[3] && q[1] < bx[4] - 4) return true;
            return false;
        };
        auto add = [&](const std::vector<std::array<float, 5>> &tr) {
            for (size_t k = 0; k < tr.size() && silt.size() < 4 * 96; ++k) {
                const float age = now - tr[k][3];
                if (age > 2.2f || !under(tr[k].data())) continue;
                silt.insert(silt.end(), {tr[k][0], tr[k][1], tr[k][2], 0.0f});
                silt_age.push_back(age);
            }
        };
        silt_age.clear();
        for (const auto &[id, tr] : _fs.mover_trail) add(tr);
        for (int i = 0; i < 4; ++i) add(_fs.trail[i]);
        if (!silt.empty()) {   // each point: (x, y, z, seed); its age in the seed's place for the shader
            // The cloud no deeper than about one point's motes along any line of sight, each point thinned by how many
            // others lie over it as seen: the path holds a point a step, one on another where the swimmer stays or goes
            // away from the camera, and all of them together were a solid pale sheet over the player and the view
            const size_t n = silt_age.size();
            struct Seen { float x, y, r, on; };   // where on the picture, how wide (over the depth), how strong
            std::vector<Seen> seen(n);
            auto ease = [](float a, float b, float x) { const float u = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return u * u * (3 - 2 * u); };
            for (size_t i = 0; i < n; ++i) {
                const float *w = &silt[i * 4], age = silt_age[i];
                float e[3];
                for (int k = 0; k < 3; ++k) e[k] = w[0] * p.r0[k] + w[1] * p.r1[k] + w[2] * p.r2[k] + p.t[k];
                const float z = std::max(-e[2], 2.0f);
                // (fx_vs, kind 14: the motes' spread and size, and how they come and go)
                const float r = 0.75f + 2.5f * std::sqrt(age) + 2.2f * (1.1f + 0.6f * age);
                seen[i] = {e[0] / z, e[1] / z, r / z, e[2] < -2.0f ? ease(0.0f, 0.25f, age) * (1 - ease(1.0f, 2.2f, age)) : 0.0f};
            }
            for (size_t i = 0; i < n; ++i) {
                float over = 0;
                for (size_t j = 0; j < n; ++j)
                    over += seen[j].on * std::clamp(1.5f - std::hypot(seen[i].x - seen[j].x, seen[i].y - seen[j].y) / seen[j].r, 0.0f, 1.0f);
                silt[i * 4 + 3] = silt_age[i] + 4.0f * std::floor(1000.0f / std::max(over, 1.0f));
            }
            static const float silt_c[4] = {0.62f, 0.62f, 0.55f, 0.22f};
            p.kind = 14;
            p.size = 2.2f;
            std::memcpy(p.color, silt_c, 16);
            [enc setRenderPipelineState:_fx_alpha];
            [enc setVertexBytes:&p length:sizeof p atIndex:0];
            id<MTLBuffer> cb = [_device newBufferWithBytes:silt.data() length:silt.size() * sizeof(float) options:MTLResourceStorageModeShared];
            [enc setVertexBuffer:cb offset:0 atIndex:1];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(silt.size() / 4 * 6)];
        }
    }
    auto roof_at = [&](float x, float z) {   // the highest solid surface over (x, z), or -1e9 (none known)
        if (_fs.roof.size() < 4) return -1e9f;
        const int n = (int)_fs.roof[3], i = (int)std::floor((x - _fs.roof[0]) / _fs.roof[2]), j = (int)std::floor((z - _fs.roof[1]) / _fs.roof[2]);
        return i >= 0 && i < n && j >= 0 && j < n ? _fs.roof[4 + j * n + i] : -1e9f;
    };
    if (g_set.ambience && [self weatherStage] == 12 && !_fs.storm_indoors) {   // Big Boo's Haunt: the storm, outdoors
        static const float rain_c[4] = {0.68f, 0.74f, 0.86f, 0.45f}, splash_c[4] = {0.75f, 0.8f, 0.9f, 0.55f};
        p.kind = 17;
        p.box = 200;
        p.size = 0.16f;
        std::memcpy(p.color, rain_c, 16);
        [enc setRenderPipelineState:_fx_alpha];
        [enc setVertexBytes:&p length:sizeof p atIndex:0];
        static const float none[8] = {0, 0, 1, 0, 0, 0, 0, 0};   // no roofs (n 0)
        id<MTLBuffer> rb = _fs.roof.empty() ? nil : [_device newBufferWithBytes:_fs.roof.data() length:_fs.roof.size() * sizeof(float) options:MTLResourceStorageModeShared];
        if (rb) [enc setVertexBuffer:rb offset:0 atIndex:1];
        else [enc setVertexBytes:none length:sizeof none atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:7000];
        std::vector<float> open_cells;   // the splashes: on floors open to the sky
        open_cells.reserve(_fs.mist_cells.size());
        for (size_t i = 0; i + 3 < _fs.mist_cells.size(); i += 4)
            if (roof_at(_fs.mist_cells[i], _fs.mist_cells[i + 2]) < _fs.mist_cells[i + 1] + 2.0f) open_cells.insert(open_cells.end(), &_fs.mist_cells[i], &_fs.mist_cells[i] + 4);
        cells_draw(open_cells, 18, 0.45f, splash_c, false, (int)(open_cells.size() / 4 * 6));   // (the mist's: the floor's cells)
        // the bolt: during a strike's flash, a jagged channel with two branches, out in the sky
        // in front of the camera (somewhere within 50 degrees of where it looks)
        const double tt = _hp.frame / DS_HZ, start = storm_last_strike(tt);
        const float flash = storm_flash(tt - start);
        if (flash > 0.02f && start > 0) {
            uint32_t rs = (uint32_t)(start * 1000.0) * 2654435761u + 12345u;
            auto rnd = [&]() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return (rs & 0xFFFFFF) / 16777216.0f; };
            float fwd[3] = {-v[2], 0, -v[8]};
            const float fl = std::max(std::hypot(fwd[0], fwd[2]), 1e-4f);
            const float yaw = std::atan2(fwd[2] / fl, fwd[0] / fl) + (rnd() - 0.5f) * 1.75f;
            const float dist = 700 + 300 * rnd(), top = p.cam[1] + 420 + 120 * rnd(), bottom = p.cam[1] - 40;
            const float bx = p.cam[0] + std::cos(yaw) * dist, bz = p.cam[2] + std::sin(yaw) * dist;
            const float sx = -std::sin(yaw), sz2 = std::cos(yaw);   // across the view
            std::vector<float> segs;
            auto channel = [&](float x, float y, float z, float y_end, int steps, float w, float drift) {
                const float dy = (y - y_end) / steps;
                for (int k = 0; k < steps; ++k) {
                    const float off = (rnd() - 0.5f) * 2 * dy * 0.6f + drift * dy;
                    const float nx = x + sx * off, nz = z + sz2 * off, ny = y - dy * (0.7f + 0.6f * rnd());
                    const float w1 = w * (1 - 0.5f * (k + 1) / steps);
                    segs.insert(segs.end(), {x, y, z, w * (1 - 0.5f * k / steps), nx, ny, nz, w1});
                    x = nx; y = ny; z = nz;
                    if (y <= y_end) break;
                }
                return std::array<float, 3>{x, y, z};
            };
            std::vector<std::array<float, 3>> knots;
            {   // the main channel, remembering points along it for branches
                float x = bx, y = top, z = bz;
                const int steps = 16;
                const float dy = (top - bottom) / steps;
                for (int k = 0; k < steps; ++k) {
                    const float off = (rnd() - 0.5f) * 2 * dy * 0.55f;
                    const float nx = x + sx * off, nz = z + sz2 * off, ny = y - dy * (0.7f + 0.6f * rnd());
                    segs.insert(segs.end(), {x, y, z, 3.0f, nx, ny, nz, 3.0f});
                    x = nx; y = ny; z = nz;
                    knots.push_back({x, y, z});
                }
            }
            for (int br = 0; br < 2 && knots.size() > 8; ++br) {
                const auto &k0 = knots[3 + (int)(rnd() * 6)];
                channel(k0[0], k0[1], k0[2], k0[1] - (top - bottom) * (0.25f + 0.2f * rnd()), 7, 1.8f, br ? 0.7f : -0.7f);
            }
            if (!segs.empty()) {
                p.kind = 19;
                [enc setRenderPipelineState:_fx_add];
                id<MTLBuffer> sb = [_device newBufferWithBytes:segs.data() length:segs.size() * sizeof(float) options:MTLResourceStorageModeShared];
                [enc setVertexBuffer:sb offset:0 atIndex:1];
                const float glow_c[4] = {0.45f * flash, 0.55f * flash, 1.0f * flash, flash}, core_c[4] = {2.2f * flash, 2.3f * flash, 2.6f * flash, flash};
                p.size = 5.0f;   // the glow about it
                std::memcpy(p.color, glow_c, 16);
                [enc setVertexBytes:&p length:sizeof p atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(segs.size() / 8)];
                p.size = 1.0f;   // the white-hot core
                std::memcpy(p.color, core_c, 16);
                [enc setVertexBytes:&p length:sizeof p atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(segs.size() / 8)];
            }
        }
    }
    {
        static const float mote_c[4] = {1.25f, 1.1f, 0.85f, 0.55f}, mist_c[4] = {0.8f, 0.84f, 0.86f, 0.11f}, drip_c[4] = {0.75f, 0.85f, 0.95f, 0.8f};
        cells_draw(_fs.mote_cells, 10, 0.18f, mote_c, true, (int)(_fs.mote_cells.size() / 4 * 10));
        cells_draw(_fs.mist_cells, 11, 26.0f, mist_c, false, (int)(_fs.mist_cells.size() / 4 * 2));
        cells_draw(_fs.drip_cells, 12, 0.6f, drip_c, false, (int)(_fs.drip_cells.size() / 8 * 5));
    }
    if (weather == 2 && [self weatherStage] == 16) {   // the pyramid (Shifting Sand Land): thin streams of sand down its faces
        // its square (game units: base -3875..-125 x, -2875..875 z at y 0; top 1000 across at y 1250), in world units
        const float cx = -2000.0f / 8, cz = -1000.0f / 8, h = 1250.0f / 8;
        std::vector<float> streams;
        for (int face = 0; face < 4; ++face)
            for (int k = 0; k < 2; ++k) {
                const float along = (k ? 0.35f : -0.4f) + 0.1f * face;   // where along the face's width
                const float nx = face == 0 ? 1.0f : face == 1 ? -1.0f : 0.0f, nz = face == 2 ? 1.0f : face == 3 ? -1.0f : 0.0f;
                streams.insert(streams.end(), {cx, cz, nx, nz, -nz, nx, along, h});
            }
        static const float sand_c[4] = {0.74f, 0.56f, 0.32f, 0.95f}, dbg_c[4] = {1, 0, 0, 1};
        static const bool dbg = std::getenv("SM64DS_DEBUG_STREAMS") != nullptr;   // debugging: big and red
        p.kind = 15;
        p.size = dbg ? 4.0f : 0.9f;
        std::memcpy(p.color, dbg ? dbg_c : sand_c, 16);
        [enc setRenderPipelineState:_fx_alpha];
        [enc setVertexBytes:&p length:sizeof p atIndex:0];
        [enc setVertexBytes:streams.data() length:streams.size() * sizeof(float) atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(streams.size() / 8 * 96)];
    }
    if (!_fs.drift_cells.empty() && (weather == 1 || weather == 2)) {   // blown powder: snow (white) or sand
        p.kind = 9;
        p.size = weather == 1 ? 0.7f : 0.55f;
        const float sc[4] = {0.95f, 0.97f, 1.0f, 0.55f}, dc[4] = {0.78f, 0.62f, 0.4f, 0.5f};
        std::memcpy(p.color, weather == 1 ? sc : dc, 16);
        [enc setRenderPipelineState:_fx_alpha];
        [enc setVertexBytes:&p length:sizeof p atIndex:0];
        id<MTLBuffer> cells = [_device newBufferWithBytes:_fs.drift_cells.data() length:_fs.drift_cells.size() * sizeof(float)
                                                  options:MTLResourceStorageModeShared];
        [enc setVertexBuffer:cells offset:0 atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(_fs.drift_cells.size() / 4 * 14)];
        if (weather == 2) {   // dust devils: two, on the sand ahead of the camera (kept while near, so they stay put)
            float fwd[3] = {-v[2], -v[5], -v[8]};   // the camera's forward, in the world
            const float fl = std::max(std::hypot(fwd[0], fwd[2]), 1e-4f);
            for (int d = 0; d < 2; ++d) {
                auto &a = _devils[d];
                const bool near = a[3] != 0 && std::hypot(a[0] - p.cam[0], a[2] - p.cam[2]) < 330;
                if (near) continue;
                // the sand cell nearest a point 120..220 ahead, a little to the side
                const float ahead = d ? 210.0f : 130.0f, side = d ? -70.0f : 60.0f;
                const float tx = p.cam[0] + fwd[0] / fl * ahead - fwd[2] / fl * side, tz = p.cam[2] + fwd[2] / fl * ahead + fwd[0] / fl * side;
                float best = 1e9f;
                for (size_t i = 0; i + 3 < _fs.drift_cells.size(); i += 4) {
                    const float dd = std::hypot(_fs.drift_cells[i] - tx, _fs.drift_cells[i + 2] - tz);
                    if (dd < best) { best = dd; a = {_fs.drift_cells[i], _fs.drift_cells[i + 1], _fs.drift_cells[i + 2], _fs.drift_cells[i + 3]}; }
                }
            }
            p.kind = 13;
            static const bool always = std::getenv("SM64DS_DEVILS") != nullptr;   // debugging: always whirling
            p.pad1 = always;
            p.size = 1.7f;
            const float dc2[4] = {0.84f, 0.68f, 0.46f, 0.5f};
            std::memcpy(p.color, dc2, 16);
            [enc setVertexBytes:&p length:sizeof p atIndex:0];
            [enc setVertexBytes:_devils length:sizeof _devils atIndex:1];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:2 * 160];
            p.pad1 = 0;
        }
    }
    if (!_fs.lava_cells.empty()) {
        p.kind = 3;
        p.size = 1.5f;
        const float c[4] = {2.4f, 0.62f, 0.12f, 1.0f};   // past 1: they bloom; deep orange in SDR
        std::memcpy(p.color, c, 16);
        [enc setRenderPipelineState:_fx_add];
        [enc setVertexBytes:&p length:sizeof p atIndex:0];
        id<MTLBuffer> cells = [_device newBufferWithBytes:_fs.lava_cells.data() length:_fs.lava_cells.size() * sizeof(float)
                                                  options:MTLResourceStorageModeShared];
        [enc setVertexBuffer:cells offset:0 atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4
              instanceCount:(NSUInteger)(_fs.lava_cells.size() / 4 * 8)];
        if (_fs.lava_pools) {
            p.kind = 8;   // spurts: glowing blobs thrown up, falling back
            static const bool every_cell = std::getenv("SM64DS_LAVA_SPURTS") != nullptr;   // debugging: every cell spurts
            p.pad0 = every_cell;
            p.size = 2.6f;
            const float sc[4] = {2.6f, 0.9f, 0.2f, 1.0f};
            std::memcpy(p.color, sc, 16);
            [enc setVertexBytes:&p length:sizeof p atIndex:0];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(_fs.lava_pools * 16)];
            p.kind = 7;   // bubbles: crusted domes (over the scene, not glowing through it)
            p.pad0 = 0;
            p.size = 3.2f;
            const float bc[4] = {1, 1, 1, 1};
            std::memcpy(p.color, bc, 16);
            [enc setRenderPipelineState:_fx_alpha];
            [enc setVertexBytes:&p length:sizeof p atIndex:0];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:(NSUInteger)(_fs.lava_pools * 2)];
        }
    }
}

@end

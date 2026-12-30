// The game's own particle effects for the minigame figures: see mg_particles.h. Portable C++.
#include "core/scene/mg_particles.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>

namespace scene {

namespace {

constexpr uint32_t kSpaAddr = 0x02075f14u;   // data_02075f14: the SPA resource in the game program (arm9)

int16_t s16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }
uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
int32_t s32(const uint8_t *p) { return (int32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24); }
float fx(int32_t v) { return v / 4096.0f; }

// The resource as func_0204a17c walks it: a 0x20 header, the definitions (a 0x38 base record, then the optional records
// of flag bits 8-11 and 16, then a behaviour record a bit 24-29), the textures
struct Def {
    const uint8_t *base = nullptr;
    const uint8_t *scale = nullptr, *color = nullptr, *alpha = nullptr, *texanim = nullptr, *child = nullptr;
    const uint8_t *accel = nullptr, *jitter = nullptr;
};
struct Spa {
    bool tried = false, ok = false;
    std::vector<uint8_t> bytes;
    std::vector<Def> defs;
    std::vector<std::unique_ptr<models::Material>> tex;   // decoded (null: none)
};
Spa g_spa;
std::mutex g_spa_m;

void decode_tex(const uint8_t *r, models::Material &m) {
    const uint32_t params = (uint32_t)s32(r + 4), fmt = params & 15;
    const int w = 8 << ((params >> 4) & 15), h = 8 << ((params >> 8) & 15);
    const uint8_t *tx = r + 0x20, *pl = r + s32(r + 0x0C);
    m.w = w; m.h = h;
    m.rgba.assign((size_t)w * h * 4, 0);
    // (its repeat and mirror, s and t: bits 12-15 -- a starburst stored as a quarter, mirrored into the whole)
    m.rs = (params >> 12) & 1; m.rt = (params >> 13) & 1; m.fs = (params >> 14) & 1; m.ft = (params >> 15) & 1;
    // (5-bit colours to 8 as the 3D game's textures are decoded, (c << 3) | (c >> 2): so the texture pack's key
    //  -- texture_key over these texels -- is the same, and the pack's art for the 3D game's particles is theirs too)
    auto c8 = [](int c) { return (uint8_t)((c << 3) | (c >> 2)); };
    auto pal = [&](int i, uint8_t *o) {
        const uint16_t c = u16(pl + 2 * i);
        o[0] = c8(c & 31); o[1] = c8((c >> 5) & 31); o[2] = c8((c >> 10) & 31);
    };
    const bool clear0 = (params >> 29) & 1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int i = y * w + x;
            uint8_t *o = &m.rgba[(size_t)i * 4];
            int idx = 0, a = 255;
            switch (fmt) {
                case 1: { const uint8_t b = tx[i]; idx = b & 31; a = (b >> 5) * 255 / 7; break; }   // A3I5
                case 2: idx = (tx[i >> 2] >> ((i & 3) * 2)) & 3; a = clear0 && !idx ? 0 : 255; break;
                case 3: idx = (tx[i >> 1] >> ((i & 1) * 4)) & 15; a = clear0 && !idx ? 0 : 255; break;
                case 4: idx = tx[i]; a = clear0 && !idx ? 0 : 255; break;
                case 6: { const uint8_t b = tx[i]; idx = b & 7; a = (b >> 3) * 255 / 31; break; }   // A5I3
                case 7: {
                    const uint16_t c = u16(tx + 2 * i);
                    o[0] = c8(c & 31); o[1] = c8((c >> 5) & 31); o[2] = c8((c >> 10) & 31);
                    o[3] = c & 0x8000 ? 255 : 0;
                    continue;
                }
                default: a = 0; break;
            }
            pal(idx, o);
            o[3] = (uint8_t)a;
        }
}

const Spa *spa(const uint8_t *mem) {   // (under g_spa_m)
    if (g_spa.tried) return g_spa.ok ? &g_spa : nullptr;
    g_spa.tried = true;
    const uint8_t *h = mem + kSpaAddr;
    auto is_spa = [](const uint8_t *q) { return std::memcmp(q, " APS10_1", 8) == 0 && u16(q + 8) > 300 && u16(q + 8) < 400; };
    static std::vector<uint8_t> a9;   // (the port's game keeps its program's data in its own memory: the ROM's copy)
    if (!is_spa(h)) {
        h = nullptr;
        uint32_t base = 0;
        if (models::rom_arm9(a9, base) && kSpaAddr >= base && kSpaAddr - base + 0x20 < a9.size() && is_spa(a9.data() + (kSpaAddr - base)))
            h = a9.data() + (kSpaAddr - base);
        for (size_t a = 0; !h && a + 0x20 < a9.size(); a += 4)   // (another dump's layout: looked for)
            if (is_spa(a9.data() + a)) h = a9.data() + a;
        if (!h) {
            std::fprintf(stderr, "sm64ds: minigame effects: no particle resource in the ROM's program\n");
            return nullptr;
        }
    }
    const int nd = u16(h + 8), nt = u16(h + 10);
    const uint32_t resident = (uint32_t)s32(h + 0x18);
    // (the textures' records follow the definitions: their sizes give the end)
    size_t end = resident;
    for (int i = 0; i < nt && end + 0x20 < 0x100000 && (a9.empty() || h + end + 0x20 <= a9.data() + a9.size()); ++i) end += (uint32_t)s32(h + end + 0x1C);
    g_spa.bytes.assign(h, h + end);
    const uint8_t *b = g_spa.bytes.data();
    static const int opt_size[5][2] = {{8, 0xC}, {9, 0xC}, {10, 0x8}, {11, 0xC}, {16, 0x14}};
    static const int beh_size[6] = {0x8, 0x8, 0x10, 0x4, 0x8, 0x10};
    size_t off = 0x20;
    for (int i = 0; i < nd; ++i) {
        Def d;
        d.base = b + off;
        const uint32_t flags = (uint32_t)s32(d.base);
        off += 0x38;
        const uint8_t **opt[5] = {&d.scale, &d.color, &d.alpha, &d.texanim, &d.child};
        for (int k = 0; k < 5; ++k)
            if ((flags >> opt_size[k][0]) & 1) { *opt[k] = b + off; off += opt_size[k][1]; }
        for (int k = 0; k < 6; ++k)
            if ((flags >> (24 + k)) & 1) {
                if (k == 0) d.accel = b + off;
                if (k == 1) d.jitter = b + off;
                off += beh_size[k];
            }
        g_spa.defs.push_back(d);
    }
    if (off != resident) {
        std::fprintf(stderr, "sm64ds: minigame effects: the particle resource's walk ended at %zx, not %x\n", off, resident);
        g_spa.defs.clear();
        return nullptr;
    }
    for (int i = 0; i < nt; ++i) {
        auto m = std::make_unique<models::Material>();
        char name[32];
        std::snprintf(name, sizeof name, "spa_tex_%d", i);
        m->name = name;
        decode_tex(b + off, *m);
        off += (uint32_t)s32(b + off + 0x1C);
        g_spa.tex.push_back(std::move(m));
    }
    g_spa.ok = true;
    std::fprintf(stderr, "sm64ds: minigame effects: %d particle effects, %d textures (from the ROM's program)\n", nd, nt);
    return &g_spa;
}

// a curve of three keys over a life of 256: from a to b by t1, b until t2, then to c by the end
float curve(float a, float b, float c, int t1, int t2, float t) {
    if (t < t1) return a + (b - a) * (t / std::max(1, t1));
    if (t <= t2 || t2 >= 255) return b;
    return b + (c - b) * ((t - t2) / std::max(1.0f, 255.0f - t2));
}

void rgb555(uint16_t c, float *o) { o[0] = (c & 31) / 31.0f; o[1] = ((c >> 5) & 31) / 31.0f; o[2] = ((c >> 10) & 31) / 31.0f; }

}  // namespace

float MgParticles::rnd() {
    rng = rng * 1664525u + 1013904223u;
    return (rng >> 8) / 16777216.0f;
}

void MgParticles::hold(uint64_t owner, int fx, float x, float y, float z, float unit) {
    for (Emitter &e : emitters)
        if (e.owner == owner && e.fx == fx) { e.p[0] = x; e.p[1] = y; e.p[2] = z; e.unit = unit; e.held = true; return; }
    emitters.push_back(Emitter{owner, fx, {x, y, z}, unit, 0, 0.0f, true, 0});
}

void MgParticles::burst(uint64_t owner, int fx, float x, float y, float z, float unit) {
    emitters.push_back(Emitter{owner, fx, {x, y, z}, unit, 0, 0.0f, true, 1});   // (step_n 1: a one-off, its own life)
}

void MgParticles::spawn(Emitter &e, const uint8_t *b) {
    const uint32_t flags = (uint32_t)s32(b);
    const int shape = flags & 15;
    const float radius = fx(s32(b + 0x08));
    float axis[3] = {fx(s16(b + 0x0C)), fx(s16(b + 0x0E)), fx(s16(b + 0x10))};
    const float al = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (al > 1e-6f) for (float &a : axis) a /= al; else { axis[0] = axis[2] = 0; axis[1] = 1; }
    const float vpos = fx(s32(b + 0x14)), vaxis = fx(s32(b + 0x18)), scale = fx(s32(b + 0x1C));
    const int life = u16(b + 0x2A);
    const float r_scale = b[0x2C] / 255.0f, r_life = b[0x2D] / 255.0f, r_vel = b[0x2E] / 255.0f;
    const int16_t rot_lo = s16(b + 0x24), rot_hi = s16(b + 0x26);
    e.accum += fx(s32(b + 0x04));
    int n = (int)e.accum;
    e.accum -= (float)n;
    // the plane round the axis (circle and disc shapes)
    float t1[3] = {1, 0, 0};
    if (std::fabs(axis[0]) > 0.9f) { t1[0] = 0; t1[1] = 1; }
    float u[3] = {axis[1] * t1[2] - axis[2] * t1[1], axis[2] * t1[0] - axis[0] * t1[2], axis[0] * t1[1] - axis[1] * t1[0]};
    float ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (float &q : u) q /= ul;
    const float w[3] = {axis[1] * u[2] - axis[2] * u[1], axis[2] * u[0] - axis[0] * u[2], axis[0] * u[1] - axis[1] * u[0]};
    for (int i = 0; i < n && parts.size() < 4000; ++i) {
        float o[3] = {0, 0, 0};
        auto unit3 = [&](float *d) {
            float l;
            do { for (int k = 0; k < 3; ++k) d[k] = rnd() * 2 - 1; l = d[0] * d[0] + d[1] * d[1] + d[2] * d[2]; } while (l > 1 || l < 1e-4f);
            l = std::sqrt(l);
            for (int k = 0; k < 3; ++k) d[k] /= l;
        };
        auto ring = [&](float a, float *d) {
            for (int k = 0; k < 3; ++k) d[k] = std::cos(a) * u[k] + std::sin(a) * w[k];
        };
        float d[3];
        switch (shape) {
            case 1: unit3(d); for (int k = 0; k < 3; ++k) o[k] = d[k] * radius; break;
            case 2: ring(rnd() * 6.2831853f, d); for (int k = 0; k < 3; ++k) o[k] = d[k] * radius; break;
            case 3: ring(6.2831853f * i / std::max(1, n), d); for (int k = 0; k < 3; ++k) o[k] = d[k] * radius; break;
            case 4: unit3(d); for (int k = 0; k < 3; ++k) o[k] = d[k] * radius * (rnd() * 2 - 1); break;
            case 5: ring(rnd() * 6.2831853f, d); for (int k = 0; k < 3; ++k) o[k] = d[k] * radius * (rnd() * 2 - 1); break;
            default: break;
        }
        const float ol = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
        float dir[3];
        for (int k = 0; k < 3; ++k) dir[k] = ol > 1e-6f ? o[k] / ol : 0.0f;
        const float vk = 1.0f - r_vel * rnd();
        Part p;
        p.owner = e.owner;
        p.fx = e.fx;
        for (int k = 0; k < 3; ++k) { p.p[k] = o[k]; p.v[k] = (dir[k] * vpos + axis[k] * vaxis) * vk; }
        // (the emitter's place: in the screen's frame, x right, y up, z toward the viewer, its units)
        p.p[0] += e.p[0] / e.unit; p.p[1] += -e.p[1] / e.unit; p.p[2] += e.p[2] / e.unit;
        p.scale = scale * (1.0f - r_scale * rnd());
        p.unit = e.unit;
        p.life = std::max(1.0f, life * (1.0f - r_life * rnd()));
        p.age = 0;
        p.angle = rnd() * 6.2831853f;
        p.spin = (rot_lo + (rot_hi - rot_lo) * rnd()) * 6.2831853f / 65536.0f;
        p.seed = rng;
        parts.push_back(p);
    }
}

void MgParticles::step(const uint8_t *mem, uint32_t frame) {
    const uint32_t tick = frame / 2;   // (the 3D game's 30 a second)
    std::lock_guard<std::mutex> lock(g_spa_m);
    const Spa *s = spa(mem);
    if (!s) { clear(); return; }
    int n = started && tick >= last_tick ? (int)std::min<uint32_t>(tick - last_tick, 8) : 1;
    if (!started || tick < last_tick) n = 1;
    started = true;
    last_tick = tick;
    for (int it = 0; it < n; ++it) {
        // the emitters: each its interval, while its life lasts (0: as long as it is held)
        for (Emitter &e : emitters) {
            if (e.fx < 0 || e.fx >= (int)s->defs.size()) continue;
            const uint8_t *b = s->defs[e.fx].base;
            const int interval = std::max<int>(1, b[0x30]);
            const uint16_t elife = u16(b + 0x28);
            if ((elife == 0 || e.age < elife) && e.age % interval == 0) spawn(e, b);
            ++e.age;
        }
        // the particles: their behaviours, the air's drag, moved; gone at the end of their life
        for (Part &p : parts) {
            const Def &d = s->defs[p.fx];
            const float drag = (0x180 + d.base[0x32]) / 512.0f;
            if (d.accel) for (int k = 0; k < 3; ++k) p.v[k] += fx(s16(d.accel + 2 * k));
            if (d.jitter && u16(d.jitter + 6) && (uint32_t)p.age % std::max<uint16_t>(1, u16(d.jitter + 6)) == 0)
                for (int k = 0; k < 3; ++k) p.v[k] += fx(s16(d.jitter + 2 * k)) * (rnd() * 2 - 1);
            for (int k = 0; k < 3; ++k) { p.v[k] *= drag; p.p[k] += p.v[k]; }
            p.angle += p.spin;
            p.age += 1;
        }
        parts.erase(std::remove_if(parts.begin(), parts.end(), [](const Part &p) { return p.age >= p.life; }), parts.end());
        // a one-off emitter past its life, or a held one not held this frame: gone
        emitters.erase(std::remove_if(emitters.begin(), emitters.end(), [&](const Emitter &e) {
                           if (e.fx < 0 || e.fx >= (int)s->defs.size()) return true;
                           const uint16_t elife = u16(s->defs[e.fx].base + 0x28);
                           return e.step_n ? (elife == 0 || e.age >= elife) : !e.held;
                       }), emitters.end());
    }
    for (Emitter &e : emitters) if (!e.step_n) e.held = false;
}

void MgParticles::cards(std::vector<HiresTri> &out, std::vector<const models::Material *> &mats, std::map<uint64_t, std::array<float, 4>> &boxes) const {
    if (parts.empty()) return;
    std::lock_guard<std::mutex> lock(g_spa_m);
    if (!g_spa.ok) return;
    const float n = 1.0f, fr = 1200.0f, eu = 0.8f;   // (mg_figures' figure_proj, kEyeUnit)
    auto c8 = [](float v) { return (uint32_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
    for (const Part &p : parts) {
        const Def &d = g_spa.defs[p.fx];
        const uint8_t *b = d.base;
        const float t = std::min(255.0f, p.age * 256.0f / p.life);
        float sc = p.scale;
        if (d.scale) sc *= curve(fx(s16(d.scale)), fx(s16(d.scale + 2)), fx(s16(d.scale + 4)), d.scale[6], d.scale[7], t);
        float base[3], col[3];
        rgb555(u16(b + 0x12), base);
        std::copy(base, base + 3, col);
        if (d.color) {   // (SPL's colour ramp) its start colour until in, to the base by the peak, to its end colour by out
            float c0[3], c1[3];
            rgb555(u16(d.color), c0);
            rgb555(u16(d.color + 2), c1);
            const int tin = d.color[4], peak = d.color[5], tout = d.color[6];
            for (int k = 0; k < 3; ++k) {
                if (t < peak) { const float f = t < tin ? 0.0f : (t - tin) / std::max(1, peak - tin); col[k] = c0[k] + (base[k] - c0[k]) * f; }
                else if (t > tout) col[k] = c1[k];   // (past its out: the end colour)
                else if (t >= peak) col[k] = base[k] + (c1[k] - base[k]) * ((t - peak) / std::max(1.0f, (float)std::max(1, tout - peak)));
            }
        }
        float alpha = b[0x31] / 31.0f;
        if (d.alpha) {
            const uint16_t a = u16(d.alpha);
            alpha *= curve((a & 31) / 31.0f, ((a >> 5) & 31) / 31.0f, ((a >> 10) & 31) / 31.0f, d.alpha[4], d.alpha[5], t);
        }
        const int a5 = (int)std::lround(alpha * 31.0f);
        if (a5 <= 0 || sc <= 0) continue;
        const int ti = b[0x33];
        const models::Material *m = ti < (int)g_spa.tex.size() ? g_spa.tex[ti].get() : nullptr;
        if (!m) continue;
        int mi = -1;
        for (size_t i = 0; i < mats.size(); ++i) if (mats[i] == m) mi = (int)i;
        if (mi < 0) { mi = (int)mats.size(); mats.push_back(m); }
        // a camera-facing card: half its size the scale (its aspect: 0x20), turned by its angle
        const float aspect = fx(u16(b + 0x20)) > 0 ? fx(u16(b + 0x20)) : 1.0f;
        const float hw = sc * p.unit, hh = sc * p.unit * aspect;
        const float cx = p.p[0] * p.unit, cy = -p.p[1] * p.unit, z = p.p[2] * p.unit;
        // (the texture across the card 2^n times, byte 0x37: the game's texture matrix -- with its mirror, the whole picture)
        const float us = (float)(1 << (b[0x37] & 3)), vs = (float)(1 << ((b[0x37] >> 2) & 3));
        const float ca = std::cos(p.angle), sa = std::sin(p.angle);
        const float cs[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}, uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        float X[4], Y[4];
        for (int k = 0; k < 4; ++k) {
            const float lx = cs[k][0] * hw, ly = cs[k][1] * hh;
            X[k] = cx + lx * ca - ly * sa;
            Y[k] = cy + lx * sa + ly * ca;
        }
        const uint32_t c = 0xFF000000u | c8(col[0]) << 16 | c8(col[1]) << 8 | c8(col[2]);
        const float ez = (z - 60.0f + 4.0f) * eu;   // (a little in front of where it was made)
        for (int tri = 0; tri < 2; ++tri) {
            const int idx[3] = {0, tri ? 2 : 1, tri ? 3 : 2};
            HiresTri h{};
            h.tex = (uint32_t)mi;
            h.teximage = 6u << 26 | (m->rs ? 0x10000u : 0) | (m->rt ? 0x20000u : 0) | (m->fs ? 0x40000u : 0) | (m->ft ? 0x80000u : 0);   // (A5I3: see-through; its repeat)
            h.polyattr = 0xC0u | (uint32_t)std::min(a5, 30) << 16 | 60u << 24 | 0x800u;   // unlit, both sides, its alpha, its own ID; (0x800: depth kept)
            h.vp = 0xBFFF0000u;
            for (int k = 0; k < 3; ++k) {
                const int q = idx[k];
                h.x[k] = X[q]; h.y[k] = Y[q];
                h.z[k] = std::clamp((-ez - n) / (fr - n), 0.0f, 1.0f);
                h.w[k] = 1.0f;
                h.ex[k] = (X[q] - DS_W / 2.0f) * eu; h.ey[k] = (DS_H / 2.0f - Y[q]) * eu; h.ez[k] = ez;
                h.nx[k] = 0; h.ny[k] = 0; h.nz[k] = 1;
                h.u[k] = uv[q][0] * m->w * us; h.v[k] = uv[q][1] * m->h * vs;
                h.color[k] = c;
            }
            h.dif = h.amb = 0;
            h.emi = 0;
            out.push_back(h);
        }
        auto bi = boxes.emplace(p.owner, std::array<float, 4>{1e9f, 1e9f, -1e9f, -1e9f}).first;
        std::array<float, 4> &box = bi->second;
        box[0] = std::min(box[0], cx - hw - hh); box[1] = std::min(box[1], cy - hw - hh);
        box[2] = std::max(box[2], cx + hw + hh); box[3] = std::max(box[3], cy + hw + hh);
    }
}

}  // namespace scene

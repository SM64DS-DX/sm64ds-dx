// Smooth joints: a model's vertices near a joint follow both bones a little, so the joint bends over a few rows of
// triangles instead of folding inside out at one.
//
// The DS gives every vertex of a model one bone (its display lists' MTX_RESTORE slot), and the triangles that join
// two bones -- an arm to the chest -- stretch between them. Bent far, one of those triangles turns over: its back
// shows, lit from behind, a dark wedge and a spike under Mario's arms. On the DS's screen it was a pixel or two;
// drawn large it is the roughest thing on him.
//
// What this does is what a skinned model does today (linear blend skinning), worked out from the model file:
//   - Each bone's rest pose, from the file's own bone records, as the game's func_02044f74 builds it -- the pose the
//     model was made in (Mario's T-pose: no triangle turned over).
//   - Its vertices put there (rest positions), the same point drawn twice in one bone welded into one -- across all
//     of the model's display lists, so lists that share a corner move it alike.
//   - The triangles joining two bones show which bones meet where. A vertex of one bone within a short walk over its
//     own surface (r_mult joining edges' lengths) of the other bone's vertices takes up to half of the other bone's
//     movement, eased away from the seam -- on both sides, so the seam's own triangles move with the average.
//     A limb's own end of the joint takes more of the bend than the body it hangs from (parent_k, child_k).
//   - Hinges stay as the DS draws them: a joint where either bone is a jaw, mouth, tongue, lid, cover, flap, flower,
//     camera, ear or eye (kHinges, by bone name) -- a mouth that opens is a hinge, and blending it drags the lips (Bowser).
//   - Each new pose, a correction for each such vertex in its own bone's space, K = (1 - sum w) I + sum w Rest_s
//     Rest_o^-1 T_o T_s^-1. Then the fold guard: a triangle (across a joint, or with a blended corner) that the DS
//     keeps facing the right way but K would turn over (or a fold of the DS's own K would make bigger) has its
//     corners' blending halved, up to three times, then dropped -- Smooth joints never folds where the DS does not,
//     nor more than it does (MIPS's ears twisting, Bowser lying down).
//   - For the display list about to be sent (ModelComponents::func_0204488c: the hostfix) its vertices' K go to the
//     GX (ntr/gx.cpp sm64ds_gx_skin), which puts the vertex and its NORMAL through K before its own matrix.
// Nothing changes for a vertex away from a joint, at rest, or with the setting off (Graphics -> Smooth joints; the
// DS original preset keeps it off). A bone shrunk away (an animation hiding a part) is never blended toward.
// Checked across the whole ROM (every multi-bone model against every animation in its folder, the same rules in
// Python): no frame folds more than the DS's.
//
// Debugging: SM64DS_SKIN_TRACE prints each model built; SM64DS_SKIN_R / _P / _C the band and the two sides;
// SM64DS_SKIN_FOLDS a line for each pose with folds ("skinfold BONE|TEXTURE|BONES joints J rigid R (area) smooth S
// (area)"); SM64DS_SKIN_NO_GUARD / SM64DS_SKIN_NO_HINGES turn those off.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <queue>
#include <unordered_map>
#include <vector>

#define EXPORT(name) extern "C" __attribute__((export_name(name)))

extern "C" void sm64ds_gx_skin(unsigned base, unsigned words, const unsigned short *map, const float *k, unsigned n);

namespace {

// Everything here is allocated with malloc, never new: the guest's operator new is the DS game's own heap
// (src/engine/heap/Heap.cpp), and taking from it changed how the game played (a replay went another way).
template <class T> struct MAlloc {
    using value_type = T;
    MAlloc() = default;
    template <class U> MAlloc(const MAlloc<U> &) {}
    T *allocate(size_t n) { void *p = std::malloc(n * sizeof(T)); if (!p) std::abort(); return static_cast<T *>(p); }
    void deallocate(T *p, size_t) { std::free(p); }
    template <class U> bool operator==(const MAlloc<U> &) const { return true; }
    template <class U> bool operator!=(const MAlloc<U> &) const { return false; }
};
template <class T> using Vec = std::vector<T, MAlloc<T>>;
template <class K, class V, class H = std::hash<K>> using Map = std::unordered_map<K, V, H, std::equal_to<K>, MAlloc<std::pair<const K, V>>>;

bool g_on = false;   // Graphics -> Smooth joints (game_smooth_joints, each step)

// a row-vector affine 4x3: v' = v L + t (L rows 0..2, t row 3)
struct A {
    float m[12];
    static A id() { A a{}; a.m[0] = a.m[4] = a.m[8] = 1; return a; }
};
A mul(const A &a, const A &b) {   // (v a) b
    A r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 3; ++j)
            r.m[i * 3 + j] = a.m[i * 3] * b.m[j] + a.m[i * 3 + 1] * b.m[3 + j] + a.m[i * 3 + 2] * b.m[6 + j];
    for (int j = 0; j < 3; ++j) r.m[9 + j] += b.m[9 + j];
    return r;
}
float det(const A &a) {
    const float *m = a.m;
    return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
}
bool inv(const A &a, A &r) {
    const float *m = a.m, d = det(a);
    if (!(std::fabs(d) > 1e-12f)) return false;
    const float k = 1.0f / d;
    r.m[0] = (m[4] * m[8] - m[5] * m[7]) * k; r.m[1] = (m[2] * m[7] - m[1] * m[8]) * k; r.m[2] = (m[1] * m[5] - m[2] * m[4]) * k;
    r.m[3] = (m[5] * m[6] - m[3] * m[8]) * k; r.m[4] = (m[0] * m[8] - m[2] * m[6]) * k; r.m[5] = (m[2] * m[3] - m[0] * m[5]) * k;
    r.m[6] = (m[3] * m[7] - m[4] * m[6]) * k; r.m[7] = (m[1] * m[6] - m[0] * m[7]) * k; r.m[8] = (m[0] * m[4] - m[1] * m[3]) * k;
    for (int j = 0; j < 3; ++j) r.m[9 + j] = -(m[9] * r.m[j] + m[10] * r.m[3 + j] + m[11] * r.m[6 + j]);
    return true;
}
A from_fx(const int32_t *w) { A a; for (int i = 0; i < 12; ++i) a.m[i] = w[i] / 4096.0f; return a; }
void put(const float *u, const A &a, float *o) { for (int j = 0; j < 3; ++j) o[j] = u[0] * a.m[j] + u[1] * a.m[3 + j] + u[2] * a.m[6 + j] + a.m[9 + j]; }

// the file's records (wasm32: the game's own layouts, include/BMD_File.h and ModelComponents.cpp's Entry/Part)
struct Part { uint32_t count; const uint8_t *ids; uint32_t dl_size; const uint32_t *dl; };
struct Group { uint32_t count; const Part *parts; };
template <class T> T rd(const uint8_t *p) { T v; std::memcpy(&v, p, sizeof v); return v; }

// func_02048234: a bone's local scale, rotation (4096 a turn) and translation, as the game builds it
A bone_local(const uint8_t *b) {
    const float sx = rd<int32_t>(b + 0x10) / 4096.0f, sy = rd<int32_t>(b + 0x14) / 4096.0f, sz = rd<int32_t>(b + 0x18) / 4096.0f;
    auto ang = [&](int o) { return (rd<uint16_t>(b + o) & 0xFFF) * (6.28318530718f / 4096.0f); };
    const float a0 = std::sin(ang(0x1c)), a1 = std::cos(ang(0x1c)), b0 = std::sin(ang(0x1e)), b1 = std::cos(ang(0x1e));
    const float c0 = std::sin(ang(0x20)), c1 = std::cos(ang(0x20));
    const float p00 = a0 * c0, p11 = a1 * c1, p01 = a0 * c1, p10 = a1 * c0;
    A m;
    m.m[0] = sx * b1 * c1; m.m[1] = sx * b1 * c0; m.m[2] = -b0 * sx;
    m.m[3] = sy * (b0 * p01 - p10); m.m[4] = sy * (p11 + b0 * p00); m.m[5] = sy * b1 * a0;
    m.m[6] = sz * (p00 + b0 * p11); m.m[7] = sz * (b0 * p10 - p01); m.m[8] = sz * b1 * a1;
    m.m[9] = rd<int32_t>(b + 0x24) / 4096.0f; m.m[10] = rd<int32_t>(b + 0x28) / 4096.0f; m.m[11] = rd<int32_t>(b + 0x2c) / 4096.0f;
    return m;
}

// (NAME holds one of WORDS, any case)
template <size_t N> bool holds_any(const char *name, const char *const (&words)[N]) {
    if (!name) return false;
    for (const char *h : words)
        for (const char *p = name; *p; ++p) {
            size_t i = 0;
            while (h[i] && p[i] && std::tolower((unsigned char)p[i]) == h[i]) ++i;
            if (!h[i]) return true;
        }
    return false;
}
// joints kept as hinges (a bone whose name holds one of these, any case): the DS's own mouths, lids and flaps
const char *const kHinges[] = {"mouth", "jaw", "tongue", "t_box_top", "book_", "piano_", "wing_switch", "flower", "camera", "ear_", "eye"};
bool is_hinge(const char *name) { return holds_any(name, kHinges); }
// Solid ends: shoes that are a bone's whole part never bend; the limb above takes the joint's bend instead. As a
// limb's own end (child_k) a shoe took most of the joint's bend over most of its height: Mario's pointed foot
// (swimming) dragged its upper after the shin, into a long wedge with hard corners (Mario
// diving in Jolly Roger Bay: "super rough"). Each entry: a bone the model has (its marker) and its solid ends.
// Measured over every animation of every character with feet: the plumbers' shoes (ankles; also the metal Wario, the
// minigames' Mario and Luigi, and the minigames' Yoshi, built on Mario's bones) and the black Bob-omb's feet (rigid
// shoes on stalks, joined to the body: carried, a foot was dragged into a wedge -- 0.37 of its size off the DS's;
// the red Bob-omb's are not joined). Bowser's feet stay blended: skin running on from the leg, smoothed at the ankle
// as meant (kept solid, his ankle folded harder). Yoshi, the Toads, Goombas, King Bob-omb, the Koopas: nothing (or <
// 0.05 of the foot) to fix.
struct SolidEnd { const char *marker, *end; };
const SolidEnd kSolidEnds[] = {{"mario_all_root", "ankle"}, {"luigi_all_root", "ankle"}, {"wario_all_root", "ankle"}, {"body_bill", "foot_"}};

constexpr int kMaxInfl = 3;
// a welded vertex: its bone, its place in the bone's own units (u) and in the rest pose, the others it follows
struct WV { uint16_t bone; uint8_t n; uint8_t o[kMaxInfl]; float w[kMaxInfl]; float u[3], rest[3]; };
struct PartSkin {
    uint32_t words = 0;
    Vec<uint16_t> map;   // a word of the list -> its entry (0xFFFF none)
    Vec<uint16_t> wid;   // each entry's welded vertex
    Vec<float> k;        // this pose's corrections, 12 an entry
};
struct ModelSkin {
    uint32_t stamp = 0;
    int nb = 0;
    float sigma = 1;             // the file's scale, 2^scaleShift
    Vec<A> rest, rest_inv;
    Map<const void *, PartSkin> parts;   // by display list
    bool any = false;            // some joint to blend
    Vec<WV> wv;                  // welded vertices
    Vec<uint16_t> blended;       // the ones with influences
    Vec<uint16_t> gt;            // the guarded triangles (welded ids, 3 each): across a joint or with a blended corner
    Vec<float> gn;               // their rest normals (3 each; 0 0 0 degenerate)
    Vec<float> kw;               // each welded vertex's K this pose (12; blended ones)
    Vec<float> scale;            // each welded vertex's share kept by the fold guard this pose
    uint32_t pose = 0;           // the pose kw is for (a hash of the bone matrices)
    bool posed = false;
    const char *name = "?", *tex = "-";   // (debugging: its first bone's and first texture's names)
};
Map<const void *, ModelSkin> g_models;

uint32_t stamp_of(const uint8_t *f) {   // (the same file at that address: a model freed and another loaded there is rebuilt)
    uint32_t h = 2166136261u;
    auto mix = [&](uint32_t v) { h = (h ^ v) * 16777619u; };
    mix(rd<uint32_t>(f + 0x04)); mix(rd<uint32_t>(f + 0x0c)); mix(rd<uint32_t>(f + 0x2c));
    const Group *g = reinterpret_cast<const Group *>(rd<uintptr_t>(f + 0x10));
    if (rd<uint32_t>(f + 0x0c) && g && g->count && g->parts) {
        const Part &p = g->parts[0];
        mix(p.dl_size); mix(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p.dl)));
        for (uint32_t i = 0; i < 16 && i < p.dl_size / 4; ++i) mix(p.dl[i]);
    }
    return h;
}

int param_count(uint8_t c) {   // (ntr/gx.cpp's)
    switch (c) {
        case 0x00: case 0x11: case 0x15: case 0x41: return 0;
        case 0x16: case 0x18: return 16;
        case 0x17: case 0x19: return 12;
        case 0x1A: return 9;
        case 0x1B: case 0x1C: case 0x70: return 3;
        case 0x23: case 0x71: return 2;
        case 0x34: return 32;
        default: return 1;
    }
}

struct DlVtx { uint32_t word, normal_word; int bone; float rest[3], u[3]; };   // (word: its last parameter's index in the list)

// Walk one display list as the GX would: its vertices (bone, rest position) and triangles.
void walk(const Part &p, const uint8_t *f, const ModelSkin &m, Vec<DlVtx> &vs, Vec<int> &tris) {
    const uint16_t *bone_map = reinterpret_cast<const uint16_t *>(rd<uintptr_t>(f + 0x2c));
    const uint32_t n = p.dl_size / 4;
    int slot = 0, prim = -1;
    int16_t x = 0, y = 0, z = 0;
    uint32_t normal_word = ~0u;
    Vec<int> strip;
    for (uint32_t i = 0; i < n;) {
        const uint32_t hdr = p.dl[i++];
        for (int q = 0; q < 4; ++q) {
            const uint8_t c = static_cast<uint8_t>(hdr >> (8 * q));
            if (c == 0) continue;
            const int np = param_count(c);
            if (i + np > n) return;
            const uint32_t *P = p.dl + i;
            const uint32_t last = i + np - 1;
            i += np;
            auto s10 = [](uint32_t v) { return static_cast<int32_t>(v << 22) >> 22; };
            bool vtx = true;
            switch (c) {
                case 0x14: slot = P[0] & 31; vtx = false; break;
                case 0x21: normal_word = last; vtx = false; break;
                case 0x40: prim = P[0] & 3; strip.clear(); vtx = false; break;
                case 0x41: prim = -1; vtx = false; break;
                case 0x23: x = (int16_t)(P[0] & 0xFFFF); y = (int16_t)(P[0] >> 16); z = (int16_t)(P[1] & 0xFFFF); break;
                case 0x24: x = (int16_t)(s10(P[0]) << 6); y = (int16_t)(s10(P[0] >> 10) << 6); z = (int16_t)(s10(P[0] >> 20) << 6); break;
                case 0x25: x = (int16_t)(P[0] & 0xFFFF); y = (int16_t)(P[0] >> 16); break;
                case 0x26: x = (int16_t)(P[0] & 0xFFFF); z = (int16_t)(P[0] >> 16); break;
                case 0x27: y = (int16_t)(P[0] & 0xFFFF); z = (int16_t)(P[0] >> 16); break;
                case 0x28: x = (int16_t)(x + s10(P[0])); y = (int16_t)(y + s10(P[0] >> 10)); z = (int16_t)(z + s10(P[0] >> 20)); break;
                default: vtx = false; break;
            }
            if (!vtx) continue;
            const int bone = slot < (int)p.count && p.ids[slot] != 0xFF ? bone_map[p.ids[slot]] : -1;
            DlVtx v{last, normal_word, bone, {0, 0, 0}, {x / 4096.0f * m.sigma, y / 4096.0f * m.sigma, z / 4096.0f * m.sigma}};
            normal_word = ~0u;
            if (bone >= 0 && bone < m.nb) {
                const float *u = v.u;
                const A &r = m.rest[bone];
                for (int j = 0; j < 3; ++j) v.rest[j] = u[0] * r.m[j] + u[1] * r.m[3 + j] + u[2] * r.m[6 + j] + r.m[9 + j];
            }
            vs.push_back(v);
            const int vi = (int)vs.size() - 1;
            strip.push_back(vi);
            const size_t sn = strip.size();
            auto tri = [&](int a, int b, int c) { tris.push_back(a); tris.push_back(b); tris.push_back(c); };
            if (prim == 0 && sn == 3) { tri(strip[0], strip[1], strip[2]); strip.clear(); }
            else if (prim == 1 && sn == 4) { tri(strip[0], strip[1], strip[2]); tri(strip[0], strip[2], strip[3]); strip.clear(); }
            else if (prim == 2 && sn >= 3) tri(strip[sn - 3], strip[sn - 2], strip[sn - 1]);
            else if (prim == 3 && sn >= 4 && sn % 2 == 0) { tri(strip[sn - 4], strip[sn - 3], strip[sn - 1]); tri(strip[sn - 4], strip[sn - 1], strip[sn - 2]); }
        }
    }
}

float env_float(const char *name, float dflt) {   // (by hand: the guest's atof traps)
    const char *e = std::getenv(name);
    if (!e || !*e) return dflt;
    float v = 0, scale = 0;
    for (; *e; ++e) {
        if (*e == '.') { scale = 1; continue; }
        if (*e < '0' || *e > '9') break;
        v = v * 10 + (*e - '0');
        if (scale) scale *= 10;
    }
    return scale ? v / scale : v;
}

void build(const uint8_t *f, ModelSkin &m) {
    static const bool trace = std::getenv("SM64DS_SKIN_TRACE") != nullptr;
    static const float r_mult = env_float("SM64DS_SKIN_R", 1.0f);
    static const float parent_k = env_float("SM64DS_SKIN_P", 0.35f);
    static const float child_k = env_float("SM64DS_SKIN_C", 1.4f);
    static const bool census = std::getenv("SM64DS_SKIN_FOLDS") != nullptr;
    static const bool hinges = std::getenv("SM64DS_SKIN_NO_HINGES") == nullptr;
    m = ModelSkin{};
    if (trace) std::fprintf(stderr, "skin: build %p bones %u\n", (const void *)f, (unsigned)rd<uint32_t>(f + 0x04));
    m.stamp = stamp_of(f);
    m.nb = (int)rd<uint32_t>(f + 0x04);
    m.sigma = (float)(1u << (f[0] & 15));
    if (m.nb <= 1 || m.nb > 250 || rd<uint32_t>(f + 0x30) != 0) {   // (one bone, or the file's own weights: nothing to do)
        if (trace && m.nb > 1 && rd<uintptr_t>(f + 0x08) && rd<uintptr_t>(reinterpret_cast<const uint8_t *>(rd<uintptr_t>(f + 0x08)) + 4))
            std::fprintf(stderr, "skin: skip %s: %d bones, %u weighted\n", reinterpret_cast<const char *>(rd<uintptr_t>(reinterpret_cast<const uint8_t *>(rd<uintptr_t>(f + 0x08)) + 4)),
                         m.nb, (unsigned)rd<uint32_t>(f + 0x30));
        return;
    }
    const uint8_t *bones = reinterpret_cast<const uint8_t *>(rd<uintptr_t>(f + 0x08));
    m.rest.assign(m.nb, A::id());
    Vec<bool> done(m.nb, false);
    Vec<int> parent(m.nb, -1);
    Vec<const char *> bname(m.nb, nullptr);
    for (int i = 0; i < m.nb; ++i) {   // (func_02044f74: world = local x parent; parents come first)
        const uint8_t *b = bones + 0x40 * i;
        const int id = rd<int16_t>(b), par = id + rd<int16_t>(b + 8);
        if (id < 0 || id >= m.nb) return;
        const A loc = bone_local(b);
        const bool child = rd<int16_t>(b + 8) != 0 && par >= 0 && par < m.nb && done[par];
        m.rest[id] = child ? mul(loc, m.rest[par]) : loc;
        if (rd<uintptr_t>(b + 4)) bname[id] = reinterpret_cast<const char *>(rd<uintptr_t>(b + 4));   // (rebased on load)
        if (id == 0 && bname[0]) m.name = bname[0];
        if (i == 0 && rd<uint32_t>(f + 0x14) && rd<uintptr_t>(f + 0x18)) {
            const uint8_t *t0 = reinterpret_cast<const uint8_t *>(rd<uintptr_t>(f + 0x18));
            if (rd<uintptr_t>(t0)) m.tex = reinterpret_cast<const char *>(rd<uintptr_t>(t0));
        }
        parent[id] = child ? par : -1;
        done[id] = true;
    }
    m.rest_inv.assign(m.nb, A::id());
    for (int b = 0; b < m.nb; ++b) inv(m.rest[b], m.rest_inv[b]);
    // every list's vertices and triangles, welded by (bone, rest position) across the whole model
    const uint32_t ng = rd<uint32_t>(f + 0x0c);
    const Group *groups = reinterpret_cast<const Group *>(rd<uintptr_t>(f + 0x10));
    struct PartV { const Part *p; Vec<DlVtx> vs; Vec<int> tris; };
    Vec<PartV> pv;
    for (uint32_t g = 0; g < ng; ++g)
        for (uint32_t k = 0; k < groups[g].count; ++k) {
            pv.push_back({&groups[g].parts[k], {}, {}});
            walk(groups[g].parts[k], f, m, pv.back().vs, pv.back().tris);
        }
    struct Key { int bone; int32_t q[3]; bool operator==(const Key &o) const { return bone == o.bone && !std::memcmp(q, o.q, sizeof q); } };
    struct KeyHash { size_t operator()(const Key &k) const { return ((size_t)k.bone * 73856093u) ^ ((size_t)k.q[0] * 19349663u) ^ ((size_t)k.q[1] * 83492791u) ^ ((size_t)k.q[2] * 2654435761u); } };
    Map<Key, int, KeyHash> weld;
    Vec<WV> &wv = m.wv;
    Vec<Vec<int>> wid(pv.size());
    for (size_t pi = 0; pi < pv.size(); ++pi)
        for (const DlVtx &v : pv[pi].vs) {
            if (v.bone < 0 || v.bone >= m.nb) { wid[pi].push_back(-1); continue; }
            Key key{v.bone, {(int32_t)std::lround(v.rest[0] * 1024), (int32_t)std::lround(v.rest[1] * 1024), (int32_t)std::lround(v.rest[2] * 1024)}};
            auto it = weld.find(key);
            if (it == weld.end()) {
                if (wv.size() >= 0xFFFE) { wid[pi].push_back(-1); continue; }
                it = weld.emplace(key, (int)wv.size()).first;
                WV w{(uint16_t)v.bone, 0, {}, {}, {v.u[0], v.u[1], v.u[2]}, {v.rest[0], v.rest[1], v.rest[2]}};
                wv.push_back(w);
            }
            wid[pi].push_back(it->second);
        }
    const int nw = (int)wv.size();
    Vec<Vec<int>> adj(nw);
    auto link = [&](int a, int b) {
        if (a < 0 || b < 0 || a == b) return;
        for (int x : adj[a]) if (x == b) return;
        adj[a].push_back(b); adj[b].push_back(a);
    };
    for (size_t pi = 0; pi < pv.size(); ++pi)
        for (size_t t = 0; t + 2 < pv[pi].tris.size(); t += 3)
            for (int e = 0; e < 3; ++e) link(wid[pi][pv[pi].tris[t + e]], wid[pi][pv[pi].tris[t + (e + 1) % 3]]);
    auto dist = [&](int a, int b) { const float dx = wv[a].rest[0] - wv[b].rest[0], dy = wv[a].rest[1] - wv[b].rest[1], dz = wv[a].rest[2] - wv[b].rest[2]; return std::sqrt(dx * dx + dy * dy + dz * dz); };
    // the bones that meet (s, o), and their joining edges' typical length -- not across a hinge
    Map<int, Vec<float>> joins;   // s * 256 + o
    for (int a = 0; a < nw; ++a)
        for (int b : adj[a]) {
            const int s = wv[a].bone, o = wv[b].bone;
            if (s == o || (hinges && (is_hinge(bname[s]) || is_hinge(bname[o])))) continue;
            joins[s * 256 + o].push_back(dist(a, b));
        }
    Vec<Vec<std::pair<int, float>>> infl(nw);
    Vec<float> d(nw);
    auto above = [&](int a, int b) {   // a is b's parent, grandparent ...
        for (int k = parent[b], n = 0; k >= 0 && n < 64; k = parent[k], ++n) if (k == a) return true;
        return false;
    };
    const char *ends[std::size(kSolidEnds)] = {};   // (this model's solid ends: the entries whose marker it has)
    size_t n_ends = 0;
    for (const SolidEnd &e : kSolidEnds) {
        const char *const words[] = {e.marker};
        for (int b = 0; b < m.nb; ++b)
            if (holds_any(bname[b], words)) { ends[n_ends++] = e.end; break; }
    }
    auto solid = [&](int b) {
        for (size_t k = 0; k < n_ends; ++k) {
            const char *const words[] = {ends[k]};
            if (holds_any(bname[b], words)) return true;
        }
        return false;
    };
    for (auto &[key, lens] : joins) {
        const int s = key / 256, o = key % 256;
        if (solid(s)) continue;   // (a solid end follows nothing: above)
        // how much s's vertices follow o: a limb's own end of the joint takes the bend, the body it hangs from much
        // less (both sides alike, the chest was dragged after the arms -- Mario's buttons rode up); above a solid end,
        // the body's side takes it all
        const float side = above(s, o) ? (solid(o) ? child_k : parent_k) : above(o, s) ? child_k : 1.0f;
        Vec<float> l = lens;
        std::nth_element(l.begin(), l.begin() + l.size() / 2, l.end());
        const float med = l[l.size() / 2], r = r_mult * med;   // (the seam taken mid-way along its joining edges)
        if (!(r > 0)) continue;
        // a walk over s's own surface from the vertices joined to o (multi-source Dijkstra, out to r)
        std::fill(d.begin(), d.end(), 1e30f);
        using Q = std::pair<float, int>;
        std::priority_queue<Q, Vec<Q>, std::greater<Q>> q;
        for (int a = 0; a < nw; ++a) {
            if (wv[a].bone != s) continue;
            for (int b : adj[a])
                if (wv[b].bone == o && dist(a, b) < d[a]) { d[a] = dist(a, b); q.push({d[a], a}); }
        }
        while (!q.empty()) {
            auto [da, a] = q.top(); q.pop();
            if (da > d[a] || da > r + 0.5f * med) continue;
            for (int b : adj[a]) {
                if (wv[b].bone != s) continue;
                const float nd = da + dist(a, b);
                if (nd < d[b]) { d[b] = nd; q.push({nd, b}); }
            }
        }
        for (int a = 0; a < nw; ++a) {
            if (wv[a].bone != s) continue;
            const float x = 1 - std::max(0.0f, d[a] - 0.5f * med) / r;
            if (x <= 0) continue;
            const float w = side * 0.5f * x * x * (3 - 2 * x);
            if (w > 0.01f) infl[a].push_back({o, w});
        }
    }
    for (int a = 0; a < nw; ++a) {
        auto &v = infl[a];
        if (v.empty()) continue;
        std::sort(v.begin(), v.end(), [](auto &x, auto &y) { return x.second > y.second; });
        if (v.size() > kMaxInfl) v.resize(kMaxInfl);
        float t = 0;
        for (auto &e : v) t += e.second;
        if (t > 0.75f) for (auto &e : v) e.second *= 0.75f / t;   // (a vertex near two joints keeps a quarter its own)
        wv[a].n = (uint8_t)v.size();
        for (size_t k = 0; k < v.size(); ++k) { wv[a].o[k] = (uint8_t)v[k].first; wv[a].w[k] = v[k].second; }
        m.blended.push_back((uint16_t)a);
    }
    // the triangles the fold guard watches: across a joint, or with a blended corner (each once, as drawn)
    {
        Map<uint64_t, char> seen;
        for (size_t pi = 0; pi < pv.size(); ++pi)
            for (size_t t = 0; t + 2 < pv[pi].tris.size(); t += 3) {
                const int a = wid[pi][pv[pi].tris[t]], b = wid[pi][pv[pi].tris[t + 1]], c = wid[pi][pv[pi].tris[t + 2]];
                if (a < 0 || b < 0 || c < 0 || a == b || b == c || a == c) continue;
                if (!wv[a].n && !wv[b].n && !wv[c].n && wv[a].bone == wv[b].bone && wv[b].bone == wv[c].bone) continue;
                const uint64_t key = (uint64_t)a << 32 | (uint64_t)b << 16 | (uint64_t)c;
                if (!seen.emplace(key, 1).second) continue;
                const float *p0 = wv[a].rest, *p1 = wv[b].rest, *p2 = wv[c].rest;
                const float e[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]}, g[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
                const float n[3] = {e[1] * g[2] - e[2] * g[1], e[2] * g[0] - e[0] * g[2], e[0] * g[1] - e[1] * g[0]};
                if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-12f) continue;   // (no way it faces: never a fold)
                m.gt.push_back((uint16_t)a); m.gt.push_back((uint16_t)b); m.gt.push_back((uint16_t)c);
                m.gn.insert(m.gn.end(), n, n + 3);
            }
    }
    m.kw.assign((size_t)nw * 12, 0.0f);
    m.scale.assign(nw, 1.0f);
    // each list: its words -> its blended vertices
    for (size_t pi = 0; pi < pv.size(); ++pi) {
        PartSkin ps;
        ps.words = pv[pi].p->dl_size / 4;
        ps.map.assign(ps.words, 0xFFFF);
        Map<int, uint16_t> local;
        for (size_t i = 0; i < pv[pi].vs.size(); ++i) {
            const int w = wid[pi][i];
            if (w < 0 || !wv[w].n) continue;
            auto it = local.find(w);
            if (it == local.end()) {
                if (ps.wid.size() >= 0xFFFE) break;
                it = local.emplace(w, (uint16_t)ps.wid.size()).first;
                ps.wid.push_back((uint16_t)w);
            }
            const DlVtx &dv = pv[pi].vs[i];
            if (dv.word < ps.words) ps.map[dv.word] = it->second;
            if (dv.normal_word < ps.words) ps.map[dv.normal_word] = it->second;
        }
        ps.k.assign(ps.wid.size() * 12, 0.0f);
        m.parts.emplace(pv[pi].p->dl, std::move(ps));
    }
    m.any = !m.blended.empty() || (census && !m.gt.empty());
    if (trace)
        std::fprintf(stderr, "skin: model %p %s|%s: %d bones, %zu lists, %d vertices welded, %zu blended, %zu joins, %zu guarded (r %.2f)\n", (const void *)f,
                     m.name, m.tex, m.nb, pv.size(), nw, m.blended.size(), joins.size(), m.gt.size() / 3, r_mult);
}

// A new pose (the bones' matrices this frame, fx32 4x3s): each blended vertex's K, then the fold guard.
void pose(ModelSkin &m, const int32_t *tw) {
    static const bool guard = std::getenv("SM64DS_SKIN_NO_GUARD") == nullptr;
    static const bool census = std::getenv("SM64DS_SKIN_FOLDS") != nullptr;
    static Vec<A> T, Ti, R;   // (kept between calls: no allocation a pose)
    static Vec<char> ok, rigf, bad;
    static Vec<float> P, S, ref, riga;
    const int nb = m.nb, nw = (int)m.wv.size(), nt = (int)m.gt.size() / 3;
    T.resize(nb); Ti.resize(nb); R.resize(nb); ok.assign(nb, 0);
    for (int b = 0; b < nb; ++b) {   // (a bone shrunk away -- an animation hiding a part -- is never followed)
        T[b] = from_fx(tw + 12 * b);
        const float dr = det(m.rest[b]), dt = det(T[b]);
        ok[b] = std::fabs(dr) > 1e-9f && std::fabs(dt) > 0.05f * std::fabs(dr) && inv(T[b], Ti[b]);
        R[b] = mul(m.rest_inv[b], T[b]);   // (the bone's turn from the rest pose)
    }
    auto K_of = [&](int w) {
        const WV &v = m.wv[w];
        A K{};
        float own = 1;
        if (ok[v.bone])
            for (int j = 0; j < v.n; ++j) {
                const int o = v.o[j];
                if (o >= nb || !ok[o]) continue;
                const float wt = v.w[j] * m.scale[w];
                if (wt <= 0) continue;
                const A D = mul(mul(mul(m.rest[v.bone], m.rest_inv[o]), T[o]), Ti[v.bone]);   // (into o's rest, moved as o, back into s's)
                for (int e = 0; e < 12; ++e) K.m[e] += wt * D.m[e];
                own -= wt;
            }
        K.m[0] += own; K.m[4] += own; K.m[8] += own;
        std::memcpy(&m.kw[12 * (size_t)w], K.m, sizeof K.m);
    };
    P.resize((size_t)nw * 3); S.resize((size_t)nw * 3);
    for (int w = 0; w < nw; ++w) put(m.wv[w].u, T[m.wv[w].bone], &P[3 * (size_t)w]);
    auto smooth_at = [&](int w) {
        float uk[3];
        A K;
        std::memcpy(K.m, &m.kw[12 * (size_t)w], sizeof K.m);
        put(m.wv[w].u, K, uk);
        put(uk, T[m.wv[w].bone], &S[3 * (size_t)w]);
    };
    for (uint16_t w : m.blended) { m.scale[w] = 1; K_of(w); smooth_at(w); }
    auto pos = [&](int w, bool smooth) { return smooth && m.wv[w].n ? &S[3 * (size_t)w] : &P[3 * (size_t)w]; };
    // each watched triangle: the way it should face (its rest normal turned by its corners' bones), and whether the
    // DS's own stiff joints already turn it over (then it is the DS's fold: ours may not make it any bigger)
    ref.resize((size_t)nt * 3); rigf.assign(nt, 0); riga.assign(nt, 0.0f);
    auto facing = [&](int t, bool smooth, float *area) {
        const float *a = pos(m.gt[3 * t], smooth), *b = pos(m.gt[3 * t + 1], smooth), *c = pos(m.gt[3 * t + 2], smooth);
        const float e[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, g[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float n[3] = {e[1] * g[2] - e[2] * g[1], e[2] * g[0] - e[0] * g[2], e[0] * g[1] - e[1] * g[0]};
        if (area) *area = 0.5f * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        const float *r = &ref[3 * (size_t)t];
        return n[0] * r[0] + n[1] * r[1] + n[2] * r[2] >= 0;
    };
    for (int t = 0; t < nt; ++t) {
        float *r = &ref[3 * (size_t)t];
        r[0] = r[1] = r[2] = 0;
        const float *n0 = &m.gn[3 * (size_t)t];
        for (int e = 0; e < 3; ++e) {
            const A &Rb = R[m.wv[m.gt[3 * t + e]].bone];
            for (int j = 0; j < 3; ++j) r[j] += n0[0] * Rb.m[j] + n0[1] * Rb.m[3 + j] + n0[2] * Rb.m[6 + j];
        }
        rigf[t] = !facing(t, false, &riga[t]);
    }
    // the fold guard: a triangle our blending turns over that the DS keeps facing right, or a fold of the DS's own that
    // it makes bigger -- its blended corners give up half their blending, up to three times, then all of it (and again
    // after: a corner dropped for one triangle can turn its neighbour)
    if (guard)
        for (int it = 0; it < 64; ++it) {   // (from the 4th pass on, corners are dropped: each pass drops one at least)
            bad.assign(nw, 0);
            bool any = false;
            for (int t = 0; t < nt; ++t) {
                const uint16_t *c = &m.gt[3 * t];
                if (!m.wv[c[0]].n && !m.wv[c[1]].n && !m.wv[c[2]].n) continue;
                float a;
                if (facing(t, true, &a) || (rigf[t] && a <= 1.05f * riga[t])) continue;
                for (int e = 0; e < 3; ++e) if (m.wv[c[e]].n) { bad[c[e]] = 1; any = true; }
            }
            if (!any) break;
            for (uint16_t w : m.blended)
                if (bad[w]) { m.scale[w] = it < 3 ? m.scale[w] * 0.5f : 0.0f; K_of(w); smooth_at(w); }
        }
    if (census) {   // (SM64DS_SKIN_FOLDS: this pose's folds, the DS's and ours)
        int rigid = 0, smooth = 0;
        float ra = 0, sa = 0, a;
        for (int t = 0; t < nt; ++t) {
            if (!facing(t, false, &a)) { ++rigid; ra += a; }
            if (!facing(t, true, &a)) { ++smooth; sa += a; }
        }
        if (rigid || smooth)
            std::fprintf(stderr, "skinfold %s|%s|%d joints %d rigid %d %.4f smooth %d %.4f\n", m.name, m.tex, m.nb, nt, rigid, ra, smooth, sa);
    }
}

uint32_t pose_hash(const int32_t *tw, int nb) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < 12 * nb; ++i) h = (h ^ (uint32_t)tw[i]) * 16777619u;
    return h;
}

}  // namespace

EXPORT("game_smooth_joints") void game_smooth_joints(uint32_t on) {
    static const bool env_off = std::getenv("SM64DS_NO_SKIN") != nullptr;
    g_on = on && !env_off;
}

// ModelComponents::func_0204488c (the hostfix), each display list: file the model's BMD_File, transforms its bones'
// matrices this frame (Matrix4x3, fx32), part the list's record. sm64ds_skin_end after the list is sent.
extern "C" void sm64ds_skin_part(const void *file, const void *transforms, const void *part) {
    static const bool census = std::getenv("SM64DS_SKIN_FOLDS") != nullptr;
    if ((!g_on && !census) || !file || !transforms || !part) return;
    const uint8_t *f = static_cast<const uint8_t *>(file);
    auto it = g_models.find(file);
    const uint32_t st = stamp_of(f);
    if (it == g_models.end() || it->second.stamp != st) {
        if (g_models.size() > 512) g_models.clear();   // (models come and go with the stages: bounded)
        it = g_models.emplace(file, ModelSkin{}).first;
        build(f, it->second);
    }
    ModelSkin &m = it->second;
    if (!m.any) return;
    const int32_t *tw = static_cast<const int32_t *>(transforms);
    // a new pose (the same model drawn twice -- two Goombas -- is two poses): K and the guard over the whole model,
    // once, whichever of its lists comes first
    const uint32_t h = pose_hash(tw, m.nb);
    if (!m.posed || h != m.pose) { pose(m, tw); m.pose = h; m.posed = true; }
    if (!g_on) return;
    const Part *p = static_cast<const Part *>(part);
    auto pi = m.parts.find(p->dl);
    if (pi == m.parts.end() || pi->second.wid.empty()) return;
    PartSkin &ps = pi->second;
    const float to_raw = 4096.0f / m.sigma;   // (K's translation in the list's own units)
    for (size_t i = 0; i < ps.wid.size(); ++i) {
        const float *kw = &m.kw[12 * (size_t)ps.wid[i]];
        float *k = &ps.k[12 * i];
        for (int e = 0; e < 9; ++e) k[e] = kw[e];
        for (int e = 9; e < 12; ++e) k[e] = kw[e] * to_raw;
    }
    sm64ds_gx_skin(static_cast<unsigned>(reinterpret_cast<uintptr_t>(p->dl)), ps.words, ps.map.data(), ps.k.data(),
                   static_cast<unsigned>(ps.wid.size()));
}
extern "C" void sm64ds_skin_end(void) { sm64ds_gx_skin(0, 0, nullptr, nullptr, 0); }

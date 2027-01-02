#include <cstddef>
// DS geometry engine: command decode, matrix stacks, vertex assembly, raster.
//
// Command encoding and parameter counts from GBATEK. Fixed-point inputs are 4.12
// (fx32); the transform runs in float, which is what any host renderer would do
// and is not a fidelity question for geometry this size.

#include <cstdio>
#include <cstdlib>
#include "ntr/gx.h"
#include "ntr/gx_raster.h"
#include "ntr/mmio.h"

#include "ntr/texture.h"

#include <cmath>
#include <cstring>
#include <deque>
#include <map>
#include <vector>

namespace ntr {
extern uint64_t g_swaps;   // (swap_buffers: 3D frames so far -- proj_eff eases once a frame)
void swap_buffers();
// SWAP_BUFFERS bit 1: the frame's depth buffer holds W instead of Z (fog reads it)
bool g_wbuffer, g_presented_wbuffer;
namespace {

constexpr float FX12 = 1.0f / 4096.0f;

// The frame's lists (triangles, their vertices' numbers): a std::vector of plain things, as far as they are used here.
// Its own, for one reason: a vector's growth can end in the library's error message, and from there anything might be
// called -- so the build (Asyncify, port/game/game.cmake) took every function that appends to one for one that could put
// its thread to sleep, and made each of its calls check for it. The functions under run() below are the game's busiest;
// they reach nothing but malloc, and carry no such checks.
template <class T> class Plain {
public:
    Plain() = default;
    Plain(const Plain &o) { *this = o; }
    Plain &operator=(const Plain &o) {
        if (this == &o) return *this;
        n_ = 0;
        if (o.n_ > cap_) grow(o.n_);
        if (o.n_) std::memcpy(static_cast<void *>(d_), o.d_, o.n_ * sizeof(T));
        n_ = o.n_;
        return *this;
    }
    ~Plain() { std::free(d_); }
    void swap(Plain &o) { std::swap(d_, o.d_); std::swap(n_, o.n_); std::swap(cap_, o.cap_); }
    T &add() { if (n_ == cap_) grow(n_ + 1); return d_[n_++]; }   // (not cleared)
    void push_back(const T &v) { add() = v; }
    void resize(size_t n) { if (n > cap_) grow(n); n_ = n; }      // (what is new is not cleared)
    void clear() { n_ = 0; }
    size_t size() const { return n_; }
    bool empty() const { return !n_; }
    T *data() { return d_; }
    const T *data() const { return d_; }
    T *begin() { return d_; }
    T *end() { return d_ + n_; }
    const T *begin() const { return d_; }
    const T *end() const { return d_ + n_; }
    T &operator[](size_t i) { return d_[i]; }
    const T &operator[](size_t i) const { return d_[i]; }
    T &back() { return d_[n_ - 1]; }
private:
    __attribute__((noinline)) void grow(size_t n) {
        const size_t c = std::max<size_t>(std::max(n, cap_ * 2), 64);
        void *p = std::realloc(static_cast<void *>(d_), c * sizeof(T));
        if (!p) __builtin_trap();
        d_ = static_cast<T *>(p); cap_ = c;
    }
    T *d_ = nullptr;
    size_t n_ = 0, cap_ = 0;
};

// --- matrices ---------------------------------------------------------------
// DS matrices are row-vector convention: v' = v * M, translation in row 3.
struct Mat {
    float m[16];
    static Mat identity() {
        Mat r{};
        r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
        return r;
    }
};

Mat mul(const Mat &a, const Mat &b) {
    Mat r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.m[i * 4 + k] * b.m[k * 4 + j];
            r.m[i * 4 + j] = s;
        }
    return r;
}

// A matrix times one that is mostly zeros and ones: mul()'s sums without the terms that add nothing -- to the bit
// (the + 0.0f is that sum's start: it makes a -0 a 0).
// m's rows 0..n-1 of three numbers each, the fourth 0; row 3 as it was, or (m43) of three and a 1
template <bool m43> void mul_rows3(const uint32_t *p, Mat &b) {
    Mat r;
    for (int i = 0; i < (m43 ? 4 : 3); ++i) {
        const float x = static_cast<int32_t>(p[i * 3]) * FX12, y = static_cast<int32_t>(p[i * 3 + 1]) * FX12,
                    z = static_cast<int32_t>(p[i * 3 + 2]) * FX12;
        for (int j = 0; j < 4; ++j) {
            const float s = 0.0f + x * b.m[j] + y * b.m[4 + j] + z * b.m[8 + j];
            r.m[i * 4 + j] = i == 3 ? s + b.m[12 + j] : s;
        }
    }
    if (!m43) for (int j = 0; j < 4; ++j) r.m[12 + j] = b.m[12 + j] + 0.0f;
    b = r;
}
void mul_scale(const uint32_t *p, Mat &b) {
    for (int i = 0; i < 3; ++i) {
        const float k = static_cast<int32_t>(p[i]) * FX12;
        for (int j = 0; j < 4; ++j) b.m[i * 4 + j] = k * b.m[i * 4 + j] + 0.0f;
    }
    for (int j = 0; j < 4; ++j) b.m[12 + j] += 0.0f;
}
void mul_trans(const uint32_t *p, Mat &b) {
    const float x = static_cast<int32_t>(p[0]) * FX12, y = static_cast<int32_t>(p[1]) * FX12, z = static_cast<int32_t>(p[2]) * FX12;
    for (int j = 0; j < 4; ++j) b.m[12 + j] = 0.0f + x * b.m[j] + y * b.m[4 + j] + z * b.m[8 + j] + b.m[12 + j];
    for (int j = 0; j < 12; ++j) b.m[j] += 0.0f;
}

struct Vec4 { float x, y, z, w; };

Vec4 mul(const Vec4 &v, const Mat &m) {
    return {v.x * m.m[0] + v.y * m.m[4] + v.z * m.m[8] + v.w * m.m[12],
            v.x * m.m[1] + v.y * m.m[5] + v.z * m.m[9] + v.w * m.m[13],
            v.x * m.m[2] + v.y * m.m[6] + v.z * m.m[10] + v.w * m.m[14],
            v.x * m.m[3] + v.y * m.m[7] + v.z * m.m[11] + v.w * m.m[15]};
}

// --- engine state -----------------------------------------------------------
enum MtxMode { MTX_PROJ = 0, MTX_POS = 1, MTX_POSVEC = 2, MTX_TEX = 3 };

struct State {
    int mode = MTX_POS;
    Mat proj = Mat::identity();
    Mat pos = Mat::identity();
    Mat vec = Mat::identity();
    Mat tex = Mat::identity();

    Mat proj_stack[2];
    Mat tex_stack[1];           // MTX_MODE 3 has its own one-entry stack
    Mat pos_stack[32];
    Mat vec_stack[32];
    int proj_sp = 0, pos_sp = 0;

    uint32_t color = 0xFFFFFFFFu;
    float u = 0, v = 0;                 // current TEXCOORD, in texels
    float s0 = 0, t0 = 0;               // the last TEXCOORD as written (texgen modes 2/3 add to it)
    const uint32_t *tex_rgba = nullptr; // bound texture (Mat tex above is the
    int tw = 0, th = 0;                 // texture *matrix* -- different thing)
    uint64_t tex_key = 0;               // identity of the bound texture
    uint32_t teximage = 0;              // TEXIMAGE_PARAM as written
    uint32_t polyattr = 0x001F00C0u;    // POLYGON_ATTR: opaque, back faces culled
    int prim = -1;                 // BEGIN_VTXS type, -1 when not inside a primitive
    int16_t vx = 0, vy = 0, vz = 0;
    // the last four vertices of the primitive being sent, each with its clip position as emit_tri works it out (its eye
    // position, w 1, through the projection as drawn) and how far that is before the near plane (behind it: below 0)
    struct Corner { GxVertex v; Vec4 clip; float ahead; };
    Corner corner[4];
    uint32_t corners = 0;               // how many it has had
    uint64_t corner_gen = 0;            // the projection they were made with (g_proj_gen) ...
    bool corner_mixed = false;          // ... and whether it changed among them: worked out again, by the one of now

    int vp_x = 0, vp_y = 0, vp_w = SCREEN_W, vp_h = SCREEN_H;

    // Lighting state. diffuse/ambient/specular/emission are 0..1 per channel.
    float diffuse[3] = {1, 1, 1}, ambient[3] = {0, 0, 0};
    float emission[3] = {0, 0, 0};
    float n[3] = {0, 0, 0};               // the eye-space normal vertices carry (0: none since BEGIN)
    struct Light { float dx, dy, dz; float r, g, b; } lights[4] = {};
    uint32_t light_mask = 0;
    bool polyattr_written = false;      // the stream sets POLYGON_ATTR (the game; the HAL may not)

    Plain<GxTriangle> tris;
    Plain<GxTriangle> cut;        // triangles the near plane cut, whole (for shadows: gx_frame_cut)
};

State g;
int g_store_count;

// TEXIMAGE_PARAM / PLTT_BASE only latch; the texture is decoded when geometry
// starts (BEGIN_VTXS), the way hardware samples whatever is bound at polygon
// time. Decoding on each write paired a new PLTT_BASE with the PREVIOUS
// material's TEXIMAGE_PARAM (the material bind writes the palette first).
bool g_tex_dirty = false;
uint32_t g_teximage, g_plttbase;   // the latched TEXIMAGE_PARAM / PLTT_BASE
void resolve_texture();

uint32_t bgr555_to_argb(uint16_t c) {
    const uint32_t r = c & 0x1F, gg = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
    return 0xFF000000u | ((r << 3 | r >> 2) << 16) | ((gg << 3 | gg >> 2) << 8)
           | (b << 3 | b >> 2);
}

Mat &current_pos() { return g.pos; }

// The projection as drawn: the game's, its small changes of zoom eased over a few 3D frames. A star appearing
// gives the view a short bounce -- the field of view ~5% wider, narrower, wider, dying away, one step a 3D frame;
// at 30 fps a punch, at 120 a flicker of the whole picture. Only a
// perspective's scale (the same aspect and depth: a zoom), only within 15% of where it is eased to -- a cut, a
// scope, anything bigger or of another kind is drawn at once. The game's own culling keeps the game's angle.
// (SM64DS_NO_ZOOM_SOFT: as the game has it)
namespace {
struct ZoomSoft { bool have = false; float ratio = 0, m10 = 0, m11 = 0, m14 = 0, out = 0; uint64_t swap = ~0ull; Mat src{}, eff{}; } g_zs;
}
uint64_t g_proj_gen = 1;   // bumped whenever the projection matrix changes (MTX_* in projection mode) and at each 3D frame's end
const bool g_no_zoom_soft = std::getenv("SM64DS_NO_ZOOM_SOFT") != nullptr;
const Mat *g_proj_eff = nullptr;   // the last answer, and the g_proj_gen it was for
uint64_t g_proj_eff_gen = 0;
__attribute__((noinline)) const Mat &proj_eff_anew() {
    const Mat &P = g.proj;
    const Mat *&answer = g_proj_eff;
    g_proj_eff_gen = g_proj_gen;
    if (g_no_zoom_soft || !(P.m[11] < -1e-6f && std::fabs(P.m[15]) < 1e-6f && P.m[0] > 1e-6f && P.m[5] > 1e-6f)) return *(answer = &P);
    if (g_zs.have && g_zs.swap == g_swaps && std::memcmp(&P, &g_zs.src, sizeof P) == 0) return *(answer = &g_zs.eff);   // (this frame's, again)
    const float sx = P.m[0], ratio = P.m[0] / P.m[5];
    auto near_eq = [](float a, float b) { return std::fabs(a - b) <= 1e-3f * std::max(std::fabs(a), std::fabs(b)) + 1e-7f; };
    const bool same_kind = g_zs.have && near_eq(ratio, g_zs.ratio) && near_eq(P.m[10], g_zs.m10) && near_eq(P.m[11], g_zs.m11) &&
                           near_eq(P.m[14], g_zs.m14) && std::fabs(sx / g_zs.out - 1.0f) < 0.15f;
    if (!same_kind) g_zs.out = sx;
    else if (g_zs.swap != g_swaps) g_zs.out += (sx - g_zs.out) * 0.35f;   // (once a 3D frame)
    g_zs.have = true; g_zs.ratio = ratio; g_zs.m10 = P.m[10]; g_zs.m11 = P.m[11]; g_zs.m14 = P.m[14]; g_zs.swap = g_swaps; g_zs.src = P;
    g_zs.eff = P;
    const float k = g_zs.out / sx;
    for (int i : {0, 4, 8, 12, 1, 5, 9, 13}) g_zs.eff.m[i] *= k;   // (x and y out of it: the view zoomed about its middle)
    return *(answer = &g_zs.eff);
}
// (asked for every vertex: answered from the last time unless the projection or the frame changed)
inline const Mat &proj_eff() { return g_proj_eff_gen == g_proj_gen ? *g_proj_eff : proj_eff_anew(); }

// Smooth joints (port/game/skin.cpp, sm64ds_gx_skin): while one display list of a model is sent, the vertices it
// names -- and the NORMALs before them -- are put through a correction before their matrix: blended toward a
// neighbouring bone's, so a joint bends over a few rows of triangles instead of folding inside out at one (the DS
// gives each vertex one bone: Mario's armpits). A word at skin_base + 4 i with skin_map[i] < skin_n takes
// skin_k[12 skin_map[i]]: a row-vector 4x3 (9 linear, then 3 translation in the list's units, 1.0 = 4096).
uint32_t g_skin_base = 0, g_skin_words = 0, g_skin_n = 0;
const uint16_t *g_skin_map = nullptr;
const float *g_skin_k = nullptr;
const float *skin_k(uint32_t src) {
    if (!g_skin_map || src < g_skin_base) return nullptr;
    const uint32_t i = (src - g_skin_base) >> 2;
    if (i >= g_skin_words) return nullptr;
    const uint16_t k = g_skin_map[i];
    return k < g_skin_n ? g_skin_k + 12 * k : nullptr;
}

uint32_t g_cur_src = 0;   // the address the word being fed came from (gx_write_fifo_src), 0 none
// The game marks what it draws (sm64ds_gx_mark): carried in the triangles' POLYGON_ATTR bits 31 and
// 30, which the DS leaves unused -- 1: the "?" blocks (bit 31), 2: the stars, coins, 1-ups and keys (bits 31 and 30), whose
// shadows the host casts straight down (round for all but the blocks, the size of the spin); 3: a player's own (bit 30
// alone -- the silhouette through walls)
uint32_t g_gx_mark = 0;
// The actor drawing (sm64ds_gx_obj: its unique id, folded to 1..65535; 0 none -- the stage, a scene): carried in the
// top bytes of the triangles' material words (dif low byte, amb high byte), which the colours leave unused -- the host
// fades a whole object standing between the camera and the player
uint32_t g_gx_obj = 0;
// Lit geometry the CPU sends straight to the registers (no display list: a painting's rippling grid)
// has no source address to know its triangles by between frames, and a grid of near-alike cells was
// paired by likeness to its neighbours at 60 fps -- the ripple torn. Such a vertex is known instead by
// its place in this frame's stream: which primitive of that texture and attributes, and which vertex
// in it (the same each frame for a thing drawn the same way). Only after a NORMAL in the primitive:
// particles and sprites, sent without normals and in counts that change, keep none.
// (texture, attributes) -> primitives begun this frame: a table of its own, emptied by the frame's number moving on
struct ImmBegins {
    struct Slot { uint64_t key; uint32_t n, frame; };
    Slot *slot = nullptr;
    uint32_t size = 0, used = 0, frame = 1;
    uint32_t count(uint64_t key) {   // how many before this one
        if (used * 2 >= size) grow();
        Slot &s = at(key);
        if (s.frame != frame) { s = Slot{key, 0, frame}; ++used; }
        return s.n++;
    }
    void clear() { used = 0; if (!++frame) { std::memset(slot, 0, size * sizeof(Slot)); frame = 1; } }
private:
    Slot &at(uint64_t key) {
        for (uint32_t i = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 32);; ++i) {
            Slot &s = slot[i & (size - 1)];
            if (s.frame != frame || s.key == key) return s;
        }
    }
    __attribute__((noinline)) void grow() {
        Slot *const old = slot; const uint32_t was = size;
        size = was ? was * 2 : 256;
        slot = static_cast<Slot *>(std::calloc(size, sizeof(Slot)));
        if (!slot) __builtin_trap();
        for (uint32_t i = 0; i < was; ++i) if (old[i].frame == frame) at(old[i].key) = old[i];
        std::free(old);
    }
} g_imm_begins;
uint32_t g_imm_prim = 0, g_imm_vtx = 0;                // this primitive's key-hash, its vertices so far
bool g_imm_normal = false;                             // a NORMAL came in this primitive

// DS-exact's frozen sub-steps (sm64ds_gx_discard, game_rt.cpp's tick): the game draws the step's scene again on the
// refreshes between its DS steps, and the host makes those pictures itself from the steps' -- except for one thing it
// takes from each refresh: the textures, by their place in that refresh's list. Draw-time texture changes (Yoshi's eyes
// blinking) reach the in-betweens that way. So on a frozen refresh the vertices are not transformed, lit or kept (the
// geometry engine's work, ~half the game's CPU time at 120); only the texture bound at each is noted, and the step's
// own triangles are presented again with the textures this refresh's would have had -- found by the vertex each was
// completed by, the frame's vertices numbered in the order they came (the same stream: the scene is frozen). Every
// other command runs as ever: matrices, materials and lights stay exactly where the game left them.
bool g_gx_discard = false;
bool g_gx_d3d_delay = false;   // (the two-screen 3D minigames: the 3D a frame late, as the DS's -- swap_buffers)
const bool g_no_imm = std::getenv("NTR_NO_IMM_IDENT") != nullptr;   // debugging: as before 47fc8ee (read once: it was read for every vertex)
uint32_t g_vseq = 0;                                  // this frame's vertices so far
Plain<uint32_t> g_tris_vseq, g_cut_vseq;        // each kept triangle's completing vertex (beside g.tris, g.cut)
struct HeldTex { const uint32_t *tex; int tw, th; uint64_t key; uint32_t teximage; };
Plain<HeldTex> g_held_states;                   // a frozen refresh's textures as they changed ...
Plain<uint32_t> g_held_at;                      // ... and which one each vertex had
uint32_t g_step_nv = ~0u;                             // the step's vertex count (~0: none to match)
uint32_t tri_ident(const GxVertex &a, const GxVertex &b, const GxVertex &c) {
    if (!a.src || !b.src || !c.src) return 0;
    uint32_t h = 2166136261u;
    for (uint32_t v : {a.src, b.src, c.src}) h = (h ^ v) * 16777619u;
    return h ? h : 1;
}

// What a triangle carries beside its corners (texture, attributes, material, viewport): the same for all of a primitive's,
// so worked out when one of them has changed (g_head_old: whoever changes one sets it) and copied in
GxTriangle g_head;
bool g_head_old = true;
__attribute__((noinline)) void head_anew() {
    GxTriangle &t = g_head;
    std::memset(static_cast<void *>(&t), 0, sizeof t);   // padding before tex_key: keep memcmp/hashes exact
    t.vp = (uint32_t)(g.vp_x & 0xFF) | (uint32_t)(g.vp_y & 0xFF) << 8 | (uint32_t)((g.vp_w - 1) & 0xFF) << 16 | (uint32_t)((g.vp_h - 1) & 0xFF) << 24;
    t.tex = g.tex_rgba; t.tw = g.tw; t.th = g.th;
    t.tex_key = g.tex_rgba ? g.tex_key : 0;
    t.teximage = g.teximage;
    t.polyattr = (g.polyattr & ~0xFu & 0x3FFFFFFFu) | (g.light_mask & 0xF) | (g_gx_mark == 1 || g_gx_mark == 2 ? 0x80000000u : 0u) | (g_gx_mark >= 2 ? 0x40000000u : 0u);
    auto pack = [](const float *c) {
        auto ch = [](float f) { return static_cast<uint32_t>(std::min(std::max(f, 0.0f), 1.0f) * 255.0f + 0.5f); };
        return (ch(c[0]) << 16) | (ch(c[1]) << 8) | ch(c[2]);
    };
    t.dif = pack(g.diffuse) | (g_gx_obj & 0xFFu) << 24;
    t.amb = pack(g.ambient) | ((g_gx_obj >> 8) & 0xFFu) << 24;
    t.emi = pack(g.emission);
    g_head_old = false;
}

inline void emit_tri_raw(const GxVertex &a, const GxVertex &b, const GxVertex &c, Plain<GxTriangle> &to, Plain<uint32_t> &seq, uint32_t ident,
                         uint32_t part = 0) {
    if (g_head_old) head_anew();
    GxTriangle &t = to.add();
    t.v[0] = a; t.v[1] = b; t.v[2] = c;
    constexpr size_t at = offsetof(GxTriangle, tex);
    std::memcpy(reinterpret_cast<char *>(&t) + at, reinterpret_cast<const char *>(&g_head) + at, sizeof t - at);
    t.ident = ident;
    t.part = part;
    seq.push_back(g_vseq - 1);   // (the vertex being placed)
}

// Near-plane clipping, as the hardware's clipper does: a triangle with a
// corner behind the camera would otherwise divide by a tiny or negative w and
// smear across the screen. Clip space is rebuilt from each vertex's eye-space
// position (the projection is fixed within a primitive); the near plane is
// z = -w, the same convention project()'s depth mapping uses.
GxVertex lerp_vertex(const GxVertex &a, const GxVertex &b, float t, const Vec4 &clip) {
    GxVertex o = a;
    auto L = [t](float x, float y) { return x + (y - x) * t; };
    o.u = L(a.u, b.u);
    o.v = L(a.v, b.v);
    o.ex = L(a.ex, b.ex);
    o.ey = L(a.ey, b.ey);
    o.ez = L(a.ez, b.ez);
    o.nx = L(a.nx, b.nx);
    o.ny = L(a.ny, b.ny);
    o.nz = L(a.nz, b.nz);
    uint32_t col = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        const float ca = (a.color >> sh) & 0xFF, cb = (b.color >> sh) & 0xFF;
        col |= static_cast<uint32_t>(L(ca, cb) + 0.5f) << sh;
    }
    o.color = col;
    o.w = clip.w;
    const float iw = 1.0f / clip.w;
    o.x = (clip.x * iw + 1.0f) * 0.5f * g.vp_w + g.vp_x;
    o.y = (1.0f - (clip.y * iw + 1.0f) * 0.5f) * g.vp_h + g.vp_y;
    o.z = (clip.z * iw + 1.0f) * 0.5f;
    return o;
}

// A triangle not wholly before the near plane -- or one whose projection changed within its primitive
__attribute__((noinline)) void emit_tri_cut(const State::Corner &ca, const State::Corner &cb, const State::Corner &cc) {
    const GxVertex *in[3] = {&ca.v, &cb.v, &cc.v};
    Vec4 cl[3] = {ca.clip, cb.clip, cc.clip};
    float d[3];
    int inside = 0;
    for (int i = 0; i < 3; ++i) {
        if (g.corner_mixed) cl[i] = mul(Vec4{in[i]->ex, in[i]->ey, in[i]->ez, 1.0f}, proj_eff());
        d[i] = cl[i].z + cl[i].w;                 // >= 0 in front of the near plane
        inside += d[i] >= 0;
    }
    const uint32_t id = tri_ident(ca.v, cb.v, cc.v);
    if (inside == 3) { emit_tri_raw(ca.v, cb.v, cc.v, g.tris, g_tris_vseq, id); return; }
    // cut by the near plane, or wholly behind it: kept whole as well, for a host's shadows -- what
    // stands behind the camera still casts them before it (and the plane turns with the camera:
    // tilting it changed which walls cast shadows). Shadow volumes are drawing tricks, not solids.
    // (Shadow volumes too, for a host's in-between frames -- their pieces blended from the whole; the
    // host's shadows skip them.)
    emit_tri_raw(ca.v, cb.v, cc.v, g.cut, g_cut_vseq, id);
    if (inside == 0) return;
    GxVertex poly[4];
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        if (d[i] >= 0) poly[n++] = *in[i];
        if ((d[i] >= 0) != (d[j] >= 0)) {         // the edge crosses the plane
            // the crossing reckoned from the edge's inside corner, whichever way round this triangle
            // runs it: the triangle beside it runs the shared edge the other way, and reckoned from
            // its own first corner the point came out a rounding apart -- at the near plane, where w
            // is tiny, a long crack across the screen (black lines through the sky and the
            // path at full-screen size)
            const int a = d[i] >= 0 ? i : j, b = d[i] >= 0 ? j : i;
            const float t = d[a] / (d[a] - d[b]);
            const Vec4 cp{cl[a].x + (cl[b].x - cl[a].x) * t, cl[a].y + (cl[b].y - cl[a].y) * t,
                          cl[a].z + (cl[b].z - cl[a].z) * t, cl[a].w + (cl[b].w - cl[a].w) * t};
            if (cp.w > 1e-6f) poly[n++] = lerp_vertex(*in[a], *in[b], t, cp);
        }
    }
    for (int k = 1; k + 1 < n; ++k) emit_tri_raw(poly[0], poly[k], poly[k + 1], g.tris, g_tris_vseq, id, (uint32_t)k);
}

inline void emit_tri(const State::Corner &a, const State::Corner &b, const State::Corner &c) {
    if (!g.corner_mixed && a.ahead >= 0 && b.ahead >= 0 && c.ahead >= 0)
        emit_tri_raw(a.v, b.v, c.v, g.tris, g_tris_vseq, tri_ident(a.v, b.v, c.v));
    else emit_tri_cut(a, b, c);
}

inline void no_corners() { g.corners = 0; g.corner_mixed = false; }

// A corner placed: what it completes, by the active BEGIN_VTXS primitive type.
void push_corner() {
    const uint32_t n = ++g.corners;
    const State::Corner *const k = g.corner;
    switch (g.prim) {
        case 0:                                        // separate triangles
            if (n == 3) { emit_tri(k[0], k[1], k[2]); no_corners(); }
            break;
        case 1:                                        // separate quads
            if (n == 4) { emit_tri(k[0], k[1], k[2]); emit_tri(k[0], k[2], k[3]); no_corners(); }
            break;
        case 2:                                        // triangle strip
            if (n >= 3) {
                const State::Corner &p0 = k[(n - 3) & 3], &p1 = k[(n - 2) & 3], &p2 = k[(n - 1) & 3];
                if ((n - 3) & 1) emit_tri(p1, p0, p2);  // alternate winding
                else emit_tri(p0, p1, p2);
            }
            break;
        case 3:                                        // quad strip
            if (n >= 4 && (n % 2) == 0) {
                const State::Corner &p0 = k[(n - 4) & 3], &p1 = k[(n - 3) & 3], &p2 = k[(n - 2) & 3], &p3 = k[(n - 1) & 3];
                emit_tri(p0, p1, p3);
                emit_tri(p0, p3, p2);
            }
            break;
        default: break;
    }
}

// A frozen refresh's vertex: the texture noted, nothing kept
__attribute__((noinline)) void held_vertex() {
    const HeldTex st{g.tex_rgba, g.tw, g.th, g.tex_rgba ? g.tex_key : 0, g.teximage};
    if (g_held_states.empty() || std::memcmp(&g_held_states.back(), &st, sizeof st) != 0) g_held_states.push_back(st);
    g_held_at.push_back((uint32_t)g_held_states.size() - 1);
    ++g_vseq;
    ++g_imm_vtx;
}

// src: where its command came from (GxVertex::src), 0 none
void vertex(int16_t x, int16_t y, int16_t z, uint32_t src) {
    g.vx = x; g.vy = y; g.vz = z;
    // TEXIMAGE_PARAM bits 30..31 = 3, "Vertex source": the texture coordinate
    // is the last TEXCOORD plus the (untransformed) position through the
    // texture matrix's 3x2 part, (S' T') = (Vx Vy Vz) * TexMtx + (S T).
    if ((g_teximage >> 30) == 3) {
        const float *m = g.tex.m, fx = x / 4096.0f, fy = y / 4096.0f, fz = z / 4096.0f;
        g.u = g.s0 + (fx * m[0] + fy * m[4] + fz * m[8]) / 16.0f;
        g.v = g.t0 + (fx * m[1] + fy * m[5] + fz * m[9]) / 16.0f;
    }
    if (g.prim < 0) return;
    if (g_gx_discard) { held_vertex(); return; }
    ++g_vseq;
    float fx = x, fy = y, fz = z;
    if (const float *k = g_skin_map ? skin_k(src) : nullptr) {   // (smooth joints)
        fx = x * k[0] + y * k[3] + z * k[6] + k[9];
        fy = x * k[1] + y * k[4] + z * k[7] + k[10];
        fz = x * k[2] + y * k[5] + z * k[8] + k[11];
    }
    // all the way to screen space (x, y, z in the list's units, 1.0 = 4096)
    State::Corner &o = g.corner[g.corners & 3];
    if (g.corners && g.corner_gen != g_proj_gen) g.corner_mixed = true;
    g.corner_gen = g_proj_gen;
    const Mat &proj = proj_eff();
    const Vec4 e = mul(Vec4{fx * FX12, fy * FX12, fz * FX12, 1.0f}, g.pos);
    const Vec4 c = mul(e, proj);
    o.clip = e.w == 1.0f ? c : mul(Vec4{e.x, e.y, e.z, 1.0f}, proj);
    o.ahead = o.clip.z + o.clip.w;
    const float iw = (std::fabs(c.w) > 1e-6f) ? 1.0f / c.w : 0.0f;
    GxVertex &v = o.v;
    // DS screen y runs bottom-up; the framebuffer is top-down.
    v.x = (c.x * iw + 1.0f) * 0.5f * g.vp_w + g.vp_x;
    v.y = (1.0f - (c.y * iw + 1.0f) * 0.5f) * g.vp_h + g.vp_y;
    v.z = (c.z * iw + 1.0f) * 0.5f;
    v.w = c.w;
    v.u = g.u; v.v = g.v;
    v.color = g.color;
    v.ex = e.x; v.ey = e.y; v.ez = e.z;
    v.nx = g.n[0]; v.ny = g.n[1]; v.nz = g.n[2];
    const uint32_t nv = g_imm_vtx++;
    v.src = src ? src : g_imm_normal && !g_no_imm ? ((g_imm_prim ^ nv * 0x9E3779B9u) | 0x80000000u) : 0u;   // (above any guest address)
    push_corner();
}

// --- command execution ------------------------------------------------------
void load_mtx(Mat &dst, const uint32_t *p, int n) {
    Mat m = Mat::identity();
    if (n == 16) {
        for (int i = 0; i < 16; ++i) m.m[i] = static_cast<int32_t>(p[i]) * FX12;
    } else {  // 4x3: three rows of 3 plus a translation row
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 3; ++c) m.m[r * 4 + c] = static_cast<int32_t>(p[r * 3 + c]) * FX12;
        m.m[3] = m.m[7] = m.m[11] = 0.0f;
        m.m[15] = 1.0f;
    }
    dst = m;
}

const bool g_trap_big = std::getenv("NTR_TRAP_BIG_3X3") != nullptr;   // (debugging switches: read once, not for each command)
const bool g_mtx_trace = std::getenv("NTR_MTX_TRACE") != nullptr;
const bool g_begin_trace = std::getenv("NTR_BEGIN_TRACE") != nullptr;
const bool g_debug = g_trap_big || g_mtx_trace || g_begin_trace;

// The lights as the last NORMAL found them: those on, with the material's part worked in
struct LightOn { float dx, dy, dz, dif[3], amb[3]; } g_lit[4];
int g_lit_n = 0;
bool g_lit_old = true;   // (whoever changes a light, the material or the mask sets it)
__attribute__((noinline)) void lit_anew() {
    g_lit_n = 0;
    for (int i = 0; i < 4; ++i) {
        if (!((g.light_mask >> i) & 1)) continue;
        const State::Light &L = g.lights[i];
        const float lc[3] = {L.r, L.g, L.b};
        LightOn &o = g_lit[g_lit_n++];
        o.dx = L.dx; o.dy = L.dy; o.dz = L.dz;
        for (int k = 0; k < 3; ++k) { o.dif[k] = g.diffuse[k] * lc[k]; o.amb[k] = g.ambient[k] * lc[k]; }
    }
    g_lit_old = false;
}
void set_light_mask(uint32_t m) { if (g.light_mask != m) { g.light_mask = m; g_lit_old = g_head_old = true; } }

void normal(uint32_t w, uint32_t src) {                         // NORMAL
    g_imm_normal = true;
    // 3 x 10-bit signed, 1.9 fixed point.
    auto n10 = [](uint32_t v) {
        return (static_cast<int32_t>(v << 22) >> 22) / 512.0f;
    };
    float nx = n10(w & 0x3FF);
    float ny = n10((w >> 10) & 0x3FF);
    float nz = n10((w >> 20) & 0x3FF);

    // TEXIMAGE_PARAM bits 30..31 = 2, "Normal source": environment
    // mapping. The coordinate is the last TEXCOORD plus the normal as
    // written (not the lighting-transformed one) through the texture
    // matrix's 3x2 part, (S' T') = (Nx Ny Nz) * TexMtx + (S T); games
    // fold the view rotation and texture size into that matrix.
    if ((g_teximage >> 30) == 2) {
        const float *m = g.tex.m;
        g.u = g.s0 + (nx * m[0] + ny * m[4] + nz * m[8]) / 16.0f;
        g.v = g.t0 + (nx * m[1] + ny * m[5] + nz * m[9]) / 16.0f;
    }

    if (const float *k = g_skin_map ? skin_k(src) : nullptr) {   // (smooth joints: as its vertex)
        const float ax = nx * k[0] + ny * k[3] + nz * k[6], ay = nx * k[1] + ny * k[4] + nz * k[7],
                    az = nx * k[2] + ny * k[5] + nz * k[8];
        nx = ax; ny = ay; nz = az;
    }
    // Normals are transformed by the directional matrix, not position.
    const Mat &v = g.vec;
    const float tx = nx * v.m[0] + ny * v.m[4] + nz * v.m[8];
    const float ty = nx * v.m[1] + ny * v.m[5] + nz * v.m[9];
    const float tz = nx * v.m[2] + ny * v.m[6] + nz * v.m[10];
    const float len = std::sqrt(tx * tx + ty * ty + tz * tz);
    nx = len > 1e-6f ? tx / len : 0;
    ny = len > 1e-6f ? ty / len : 0;
    nz = len > 1e-6f ? tz / len : 1;
    g.n[0] = nx; g.n[1] = ny; g.n[2] = nz;

    float c[3] = {g.emission[0], g.emission[1], g.emission[2]};
    if (g_lit_old) lit_anew();
    for (int i = 0; i < g_lit_n; ++i) {
        const LightOn &L = g_lit[i];
        // GBATEK: diffuse level is max(0, -dot(light_vector, normal)).
        float d = -(L.dx * nx + L.dy * ny + L.dz * nz);
        if (d < 0) d = 0;
        for (int k = 0; k < 3; ++k) c[k] += L.dif[k] * d + L.amb[k];
    }
    auto ch = [](float f) {
        const int i = static_cast<int>(f * 255.0f + 0.5f);
        return static_cast<uint32_t>(i < 0 ? 0 : (i > 255 ? 255 : i));
    };
    g.color = 0xFF000000u | (ch(c[0]) << 16) | (ch(c[1]) << 8) | ch(c[2]);
}

inline void texcoord(uint32_t w) {                               // TEXCOORD (1.4 fx)
    const float s = static_cast<int16_t>(w & 0xFFFF) / 16.0f;
    const float tt = static_cast<int16_t>(w >> 16) / 16.0f;
    g.s0 = s;
    g.t0 = tt;
    // TEXIMAGE_PARAM bits 30..31 = 1, "TexCoord source": the hardware
    // runs the coordinate through the texture matrix right here,
    // (S' T') = (S T 1/16 1/16) * TexMtx (GBATEK). Materials use it for
    // texture SRT -- Mario's eyes are one eye texture, scaled x2 in S
    // and mirrored by flip-repeat.
    if ((g_teximage >> 30) == 1) {
        const float *m = g.tex.m;
        g.u = s * m[0] + tt * m[4] + (m[8] + m[12]) / 16.0f;
        g.v = s * m[1] + tt * m[5] + (m[9] + m[13]) / 16.0f;
    } else {
        g.u = s;
        g.v = tt;
    }
}

// VTX_16, _10, _XY, _XZ, _YZ, _DIFF
inline void vtx(uint8_t cmd, const uint32_t *p, uint32_t src) {
    const uint32_t w = p[0];
    const int16_t lo = static_cast<int16_t>(w & 0xFFFF), hi = static_cast<int16_t>(w >> 16);
    auto s10 = [](uint32_t v) { return static_cast<int32_t>(v << 22) >> 22; };
    int16_t x, y, z;
    switch (cmd) {
        case 0x23: x = lo; y = hi; z = static_cast<int16_t>(p[1] & 0xFFFF); break;
        case 0x24:                                       // (s4.6 -> 4.12)
            x = static_cast<int16_t>(s10(w) << 6); y = static_cast<int16_t>(s10(w >> 10) << 6); z = static_cast<int16_t>(s10(w >> 20) << 6);
            break;
        case 0x25: x = lo; y = hi; z = g.vz; break;
        case 0x26: x = lo; y = g.vy; z = hi; break;
        case 0x27: x = g.vx; y = lo; z = hi; break;
        default: x = static_cast<int16_t>(g.vx + s10(w)); y = static_cast<int16_t>(g.vy + s10(w >> 10)); z = static_cast<int16_t>(g.vz + s10(w >> 20)); break;
    }
    vertex(x, y, z, src);
}

void begin(uint32_t type) {                                      // BEGIN_VTXS, its texture bound
    // POLYGON_ATTR takes effect here; bits 0-3 enable lights 0-3
    if (g.polyattr_written) set_light_mask(g.polyattr & 0xF);
    g.prim = type & 3;
    g.n[0] = g.n[1] = g.n[2] = 0;
    no_corners();
    const uint64_t k = (uint64_t)g_teximage << 32 ^ g.polyattr ^ (uint64_t)g.prim << 30;
    const uint32_t nth = g_imm_begins.count(k);
    uint32_t h = 2166136261u;
    for (uint32_t v : {(uint32_t)k, (uint32_t)(k >> 32), nth}) h = (h ^ v) * 16777619u;
    g_imm_prim = h;
    g_imm_vtx = 0;
    g_imm_normal = false;
}

// Every command but the two that can go further than this file's own state: BEGIN_VTXS with a texture to decode, and
// SWAP_BUFFERS (exec below)
void exec_plain(uint8_t cmd, const uint32_t *p, uint32_t src) {
    switch (cmd) {
        case 0x00: break;                                        // NOP
        case 0x10: g.mode = p[0] & 3; break;                     // MTX_MODE
        case 0x11:                                               // MTX_PUSH
            if (g.mode == MTX_PROJ) { if (g.proj_sp < 1) g.proj_stack[g.proj_sp++] = g.proj; }
            else if (g.mode == MTX_TEX) g.tex_stack[0] = g.tex;
            else if (g.pos_sp < 31) { g.pos_stack[g.pos_sp] = g.pos; g.vec_stack[g.pos_sp] = g.vec; ++g.pos_sp; }
            break;
        case 0x12: {                                             // MTX_POP
            int n = static_cast<int32_t>(p[0] << 26) >> 26;      // signed 6-bit
            if (g.mode == MTX_PROJ) { ++g_proj_gen; if (g.proj_sp > 0) g.proj = g.proj_stack[--g.proj_sp]; }
            else if (g.mode == MTX_TEX) g.tex = g.tex_stack[0];
            else { g.pos_sp -= n; if (g.pos_sp < 0) g.pos_sp = 0;
                   if (g.pos_sp < 31) { g.pos = g.pos_stack[g.pos_sp]; g.vec = g.vec_stack[g.pos_sp]; } }
            break;
        }
        case 0x13: {                                             // MTX_STORE
            ++g_store_count;
            const int i = p[0] & 31;
            if (g.mode == MTX_PROJ) g.proj_stack[0] = g.proj;
            else if (g.mode == MTX_TEX) g.tex_stack[0] = g.tex;
            else { g.pos_stack[i] = g.pos; g.vec_stack[i] = g.vec; }
            break;
        }
        case 0x14: {                                             // MTX_RESTORE
            const int i = p[0] & 31;
            if (g.mode == MTX_PROJ) { ++g_proj_gen; g.proj = g.proj_stack[0]; }
            else if (g.mode == MTX_TEX) g.tex = g.tex_stack[0];
            else { g.pos = g.pos_stack[i]; g.vec = g.vec_stack[i]; }
            break;
        }
        case 0x15:                                               // MTX_IDENTITY
            if (g.mode == MTX_PROJ) { ++g_proj_gen; g.proj = Mat::identity(); }
            else if (g.mode == MTX_TEX) g.tex = Mat::identity();
            else { g.pos = Mat::identity(); if (g.mode == MTX_POSVEC) g.vec = Mat::identity(); }
            break;
        case 0x16: case 0x17: {                                  // MTX_LOAD_4x4 / 4x3
            Mat m; load_mtx(m, p, cmd == 0x16 ? 16 : 12);
            if (g.mode == MTX_PROJ) { ++g_proj_gen; g.proj = m; }
            else if (g.mode == MTX_TEX) g.tex = m;
            else { g.pos = m; if (g.mode == MTX_POSVEC) g.vec = m; }
            break;
        }
        case 0x18: {                                             // MTX_MULT_4x4
            Mat m; load_mtx(m, p, 16);
            if (g.mode == MTX_PROJ) { ++g_proj_gen; g.proj = mul(m, g.proj); }
            else if (g.mode == MTX_TEX) g.tex = mul(m, g.tex);
            else { g.pos = mul(m, g.pos); if (g.mode == MTX_POSVEC) g.vec = mul(m, g.vec); }
            break;
        }
        case 0x19: case 0x1A: case 0x1C: {                       // MTX_MULT_4x3 / 3x3, MTX_TRANS
            auto by = [&](Mat &m) { if (cmd == 0x19) mul_rows3<true>(p, m); else if (cmd == 0x1A) mul_rows3<false>(p, m); else mul_trans(p, m); };
            if (g.mode == MTX_PROJ) { ++g_proj_gen; by(g.proj); }
            else if (g.mode == MTX_TEX) by(g.tex);
            else { by(g.pos); if (g.mode == MTX_POSVEC) by(g.vec); }
            break;
        }
        case 0x1B:                                               // MTX_SCALE (never the directional matrix)
            if (g.mode == MTX_PROJ) { ++g_proj_gen; mul_scale(p, g.proj); }
            else mul_scale(p, g.mode == MTX_TEX ? g.tex : g.pos);
            break;
        case 0x20: g.color = bgr555_to_argb(static_cast<uint16_t>(p[0] & 0x7FFF)); break;
        case 0x21: normal(p[0], src); break;
        case 0x22: texcoord(p[0]); break;
        case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28: vtx(cmd, p, src); break;
        case 0x29: g.polyattr = p[0]; g.polyattr_written = true; g_head_old = true; break;   // POLYGON_ATTR
        case 0x2A: g_teximage = p[0]; g_tex_dirty = true; break;               // TEXIMAGE_PARAM
        case 0x2B: gx_pltt_base(p[0]); break;                    // PLTT_BASE
        case 0x30: {                                             // DIF_AMB
            auto unpack = [](uint32_t v, float *o) {
                o[0] = (v & 0x1F) / 31.0f;
                o[1] = ((v >> 5) & 0x1F) / 31.0f;
                o[2] = ((v >> 10) & 0x1F) / 31.0f;
            };
            g_lit_old = g_head_old = true;
            unpack(p[0] & 0x7FFF, g.diffuse);
            unpack((p[0] >> 16) & 0x7FFF, g.ambient);
            // Bit 15 sets the vertex colour to the diffuse colour immediately,
            // which is what an unlit polygon then draws with.
            if ((p[0] >> 15) & 1) {
                auto ch = [](float f) { return static_cast<uint32_t>(f * 255.0f + 0.5f); };
                g.color = 0xFF000000u | (ch(g.diffuse[0]) << 16)
                          | (ch(g.diffuse[1]) << 8) | ch(g.diffuse[2]);
            }
            break;
        }
        case 0x31: {                                             // SPE_EMI
            g.emission[0] = ((p[0] >> 16) & 0x1F) / 31.0f;
            g.emission[1] = ((p[0] >> 21) & 0x1F) / 31.0f;
            g.emission[2] = ((p[0] >> 26) & 0x1F) / 31.0f;
            g_head_old = true;
            break;
        }
        case 0x32: {                                             // LIGHT_VECTOR
            const int i = (p[0] >> 30) & 3;
            auto n10 = [](uint32_t v) {
                return (static_cast<int32_t>(v << 22) >> 22) / 512.0f;
            };
            // the hardware multiplies the direction by the directional
            // matrix as it is written, so lights live where normals do
            const float lx = n10(p[0] & 0x3FF), ly = n10((p[0] >> 10) & 0x3FF), lz = n10((p[0] >> 20) & 0x3FF);
            const Mat &v = g.vec;
            g.lights[i].dx = lx * v.m[0] + ly * v.m[4] + lz * v.m[8];
            g.lights[i].dy = lx * v.m[1] + ly * v.m[5] + lz * v.m[9];
            g.lights[i].dz = lx * v.m[2] + ly * v.m[6] + lz * v.m[10];
            g_lit_old = true;
            break;
        }
        case 0x33: {                                             // LIGHT_COLOR
            const int i = (p[0] >> 30) & 3;
            g.lights[i].r = (p[0] & 0x1F) / 31.0f;
            g.lights[i].g = ((p[0] >> 5) & 0x1F) / 31.0f;
            g.lights[i].b = ((p[0] >> 10) & 0x1F) / 31.0f;
            g_lit_old = true;
            break;
        }
        case 0x34: break;                                        // SHININESS
        case 0x40: begin(p[0]); break;                           // BEGIN_VTXS (its texture resolved: exec, run)
        case 0x41: g.prim = -1; no_corners(); break;             // END_VTXS
        case 0x60:                                               // VIEWPORT
            g.vp_x = p[0] & 0xFF;
            g.vp_y = (p[0] >> 8) & 0xFF;
            g.vp_w = ((p[0] >> 16) & 0xFF) - g.vp_x + 1;
            g.vp_h = ((p[0] >> 24) & 0xFF) - g.vp_y + 1;
            g_head_old = true;
            break;
        default: break;
    }
}

// GBATEK parameter counts, indexed by command byte.
constexpr int param_count(uint8_t cmd) {
    switch (cmd) {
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
struct ParamCounts { uint8_t n[256] = {}; constexpr ParamCounts() { for (int i = 0; i < 256; ++i) n[i] = static_cast<uint8_t>(param_count(static_cast<uint8_t>(i))); } };
constexpr ParamCounts kParams;

void exec(uint8_t cmd, const uint32_t *p, int np) {
    const bool trap_big = g_trap_big;   // debugging: who sends it
    if (trap_big && cmd == 0x1A && g.mode == MTX_POSVEC) {
        for (int i = 0; i < 9; ++i) {
            const int32_t v = static_cast<int32_t>(p[i]);
            if (v > 0x3000 || v < -0x3000) __builtin_trap();
        }
    }
    const bool mtx_trace = g_mtx_trace;
    if (mtx_trace && ((cmd >= 0x10 && cmd <= 0x1C) || cmd == 0x40 || cmd == 0x50 || cmd == 0x29)) {
        std::fprintf(stderr, "gxc %02x mode %d sp %d", cmd, g.mode, g.pos_sp);
        for (int i = 0; i < np && i < 16; ++i) std::fprintf(stderr, " %x", p[i]);
        std::fprintf(stderr, "\n");
    }
    if (cmd == 0x50) { g_wbuffer = (p[0] >> 1) & 1; swap_buffers(); return; }   // SWAP_BUFFERS: bit 1 W-buffering
    if (g_begin_trace && cmd == 0x2A) std::fprintf(stderr, "gx: teximage %08x\n", p[0]);
    if (cmd == 0x40) {
        if (g_begin_trace)
            std::fprintf(stderr, "gx: begin attr %08x teximage %08x pltt %04x dirty %d\n", g.polyattr, g_teximage,
                         g_plttbase, g_tex_dirty);
        if (g_tex_dirty) resolve_texture();
    }
    exec_plain(cmd, p, g_cur_src);
}

// --- packed FIFO state machine ---------------------------------------------
uint8_t g_queue[4];
int g_queued = 0, g_qpos = 0;
uint32_t g_params[32];
int g_have = 0;

void feed(uint32_t word) {
    if (g_queued == 0) {                       // expecting a command word
        for (int i = 0; i < 4; ++i) g_queue[i] = static_cast<uint8_t>(word >> (i * 8));
        g_queued = 4;
        g_qpos = 0;
        g_have = 0;
        // Commands taking no parameters execute immediately.
        while (g_qpos < g_queued && param_count(g_queue[g_qpos]) == 0) {
            exec(g_queue[g_qpos], nullptr, 0);
            ++g_qpos;
        }
        if (g_qpos >= g_queued) g_queued = 0;
        return;
    }
    const uint8_t cmd = g_queue[g_qpos];
    g_params[g_have++] = word;
    if (g_have >= param_count(cmd)) {
        exec(cmd, g_params, g_have);
        g_have = 0;
        ++g_qpos;
        while (g_qpos < g_queued && param_count(g_queue[g_qpos]) == 0) {
            exec(g_queue[g_qpos], nullptr, 0);
            ++g_qpos;
        }
        if (g_qpos >= g_queued) g_queued = 0;
    }
}

// The word's command at g_qpos done: on to the next that takes parameters
void queue_on() {
    for (++g_qpos; g_qpos < g_queued && !kParams.n[g_queue[g_qpos]]; ++g_qpos) exec_plain(g_queue[g_qpos], nullptr, 0);
    if (g_qpos >= g_queued) g_queued = 0;
}

// A run of words from memory, decoded where they lie: what feed() does with each, for as long as every command is whole
// within them and one of exec_plain's. Returns how many it took; if it stopped at a command in the middle of its word, feed()
// goes on from that one (g_queue) with the next word.
int run(const uint32_t *const src, const int n) {
    int i = 0;
    while (i < n) {
        const uint32_t word = src[i++];
        int k = 0;
        for (uint32_t c = word; c; c >>= 8, ++k) {   // (what is left all 0: NOPs)
            const uint8_t cmd = static_cast<uint8_t>(c);
            const int np = kParams.n[cmd];
            if (np > n - i || cmd == 0x50 || (cmd == 0x40 && g_tex_dirty)) {
                for (int q = 0; q < 4; ++q) g_queue[q] = static_cast<uint8_t>(word >> (q * 8));
                g_queued = 4; g_qpos = k; g_have = 0;
                return i;
            }
            const uint32_t *const p = src + i;
            i += np;
            const uint32_t from = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(src + i - 1));
            if (cmd >= 0x23 && cmd <= 0x28) vtx(cmd, p, from);
            else if (cmd == 0x22) texcoord(p[0]);
            else if (cmd == 0x21) normal(p[0], from);
            else if (cmd) exec_plain(cmd, p, from);
        }
    }
    return i;
}

// --- direct port writes -----------------------------------------------------
uint8_t g_port_cmd = 0;
uint32_t g_port_params[32];
int g_port_have = 0;

}  // namespace

// Diagnostic: a running hash of every word entering the engine, so a smoke
// can tell "the game emitted a different stream" from "the decode ignored
// it". Reset returns the previous value; the first one starts it.
static uint32_t g_stream_hash = 2166136261u;
static bool g_stream_hashed = false;
static inline void gx_stream_note(uint32_t w) { if (g_stream_hashed) g_stream_hash = (g_stream_hash ^ w) * 16777619u; }
uint32_t gx_stream_hash_reset()
{
    const uint32_t h = g_stream_hash;
    g_stream_hash = 2166136261u;
    g_stream_hashed = true;
    return h;
}

void gx_write_fifo(uint32_t word) { gx_stream_note(word); feed(word); }
void gx_write_fifo_src(uint32_t word, uint32_t src_addr) {
    gx_stream_note(word);
    g_cur_src = src_addr;
    feed(word);
    g_cur_src = 0;
}
// a run of words to the FIFO from memory (a display list's transfer): each as gx_write_fifo_src, in one call
void gx_write_fifo_block(const uint32_t *src, int n) {
    if (g_stream_hashed) for (int i = 0; i < n; ++i) gx_stream_note(src[i]);
    for (int i = 0; i < n;) {
        if (!g_queued && !g_debug) {
            i += run(src + i, n - i);
            if (i >= n) break;
        }
        if (g_queued && !g_have && !g_debug) {   // (a command word written on its own, its numbers here: a matrix)
            const uint8_t cmd = g_queue[g_qpos];
            const int np = kParams.n[cmd];
            if (np <= n - i && cmd != 0x50 && !(cmd == 0x40 && g_tex_dirty)) {
                const uint32_t *const p = src + i;
                i += np;
                exec_plain(cmd, p, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(src + i - 1)));
                queue_on();
                continue;
            }
        }
        g_cur_src = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(src + i));
        feed(src[i++]);
    }
    g_cur_src = 0;
}

void gx_set_matrix_slot(int slot, const float m[16]) {
    if (slot < 0 || slot >= 32) return;
    Mat mm;
    for (int i = 0; i < 16; ++i) mm.m[i] = m[i];
    g.pos_stack[slot] = mm;
    g.vec_stack[slot] = mm;
}

void gx_set_material(uint32_t dif_amb, uint32_t spe_emi) {
    exec(0x30, &dif_amb, 1);
    exec(0x31, &spe_emi, 1);
}

void gx_set_light(int index, float dx, float dy, float dz, uint32_t bgr555) {
    if (index < 0 || index > 3) return;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len > 1e-6f) { dx /= len; dy /= len; dz /= len; }
    g.lights[index] = {dx, dy, dz,
                       (bgr555 & 0x1F) / 31.0f, ((bgr555 >> 5) & 0x1F) / 31.0f,
                       ((bgr555 >> 10) & 0x1F) / 31.0f};
    g_lit_old = true;
}

void gx_enable_lights(uint32_t mask) { set_light_mask(mask & 0xF); }

void gx_bind_texture(const uint32_t *rgba, int width, int height) {
    g.tex_rgba = rgba;
    g.tw = width;
    g.th = height;
    g_head_old = true;
    g.teximage = 0x30000;   // a direct bind repeats; bind_from_vram replaces it with the register
}

// --- VRAM-sourced texturing: the game path ----------------------------------
// The game binds textures by writing TEXIMAGE_PARAM / PLTT_BASE around each
// display list; the texel data was already uploaded through GX_LoadTex into
// the mapped texture-slot window and palettes through GX_LoadTexPltt. On
// hardware the slot addresses come from bank assignment; the port's HAL
// points the game's upload-base globals at these same windows, so a slot
// offset here is a plain host address.
extern uint64_t g_swaps;
extern uint32_t g_tex_generation;   // bumped whenever decoded textures may change
namespace {


std::map<uint64_t, std::vector<uint32_t>> g_vram_tex_cache;
// Decoded textures let go are kept a while, not freed: triangles already queued this frame -- and a presented frame
// set aside and shown again (gx_presented_keep: player 1's, while another player's picture is drawn) -- point into
// them (GxTriangle::tex). Freed mid-frame, those read memory a later texture had taken: models drawn with the wrong
// texels or black, patches of a picture garbage (the Battle: Bob-ombs and shells black blobs, player 1's
// picture corrupted -- the egg's palette copy and the Yoshi colours let textures go in the middle of a frame).
// Freed once eight frames have been swapped since (four players' pictures a frame, twice over).
struct RetiredTextures { uint64_t swap; std::map<uint64_t, std::vector<uint32_t>> cache; };
std::deque<RetiredTextures> g_retired_tex;
// ... and freed, their addresses are the next decoded textures': the host knows a texture by its address until the
// generation moves on, and had seen these under this one (a frame drawn from them after they were let go) -- the Battle's
// first shell on water wore the red Yoshi's face for its spray, in player 1's picture
void free_retired_textures() {
    bool freed = false;
    while (!g_retired_tex.empty() && g_retired_tex.front().swap + 8 < g_swaps) { g_retired_tex.pop_front(); freed = true; }
    static const bool old = std::getenv("NTR_TEX_OLD_GEN") != nullptr;   // (testing: as before)
    if (freed && !old) ++g_tex_generation;
}
void retire_textures() {
    static const bool free_now = std::getenv("NTR_TEX_FREE_NOW") != nullptr;   // (testing: freed at once, as before)
    if (free_now) { g_vram_tex_cache.clear(); return; }
    if (!g_vram_tex_cache.empty()) {
        g_retired_tex.push_back(RetiredTextures{g_swaps, std::move(g_vram_tex_cache)});
        g_vram_tex_cache.clear();
    }
    free_retired_textures();
}

void gx_invalidate_textures_churn();
void bind_from_vram() {
    g_tex_dirty = false;
    // NTR_TEX_CHURN=n (testing): the decoded textures let go every n-th bind -- mid-frame, as the Battle egg's palette
    // copy and the VS Yoshi colours do -- to check queued triangles keep their texels (g_retired_tex)
    static const int churn = std::getenv("NTR_TEX_CHURN") ? std::atoi(std::getenv("NTR_TEX_CHURN")) : 0;
    static int binds;
    if (churn > 0 && ++binds % churn == 0) gx_invalidate_textures_churn();
    const uint32_t fmt = (g_teximage >> 26) & 7;
    if (fmt == 0) { gx_bind_texture(nullptr, 0, 0); return; }
    const uint64_t key = (static_cast<uint64_t>(g_plttbase) << 32) | g_teximage;
    auto it = g_vram_tex_cache.find(key);
    if (it == g_vram_tex_cache.end()) {
        TextureDesc d;
        const uint32_t off = (g_teximage & 0xFFFF) << 3;
        d.width = 8 << ((g_teximage >> 20) & 7);
        d.height = 8 << ((g_teximage >> 23) & 7);
        d.format = static_cast<int>(fmt);
        d.color0_transparent = (g_teximage >> 29) & 1;
        // texture and palette slots, through whichever VRAM banks are mapped
        // to them (port/ntr/vram.cpp)
        d.data = vram_tex(off, &d.data_len);
        // Format 5 keeps its 4x4 palette-index words in slot 1: texel data in
        // slot 0 indexes slot 1 at half its offset, slot 2 at 0x10000 + half
        // its offset within slot 2 (GBATEK).
        if (fmt == 5) {
            const uint32_t ioff = 0x20000 + ((off < 0x40000) ? off / 2 : 0x10000 + (off - 0x40000) / 2);
            d.index = vram_tex(ioff, &d.index_len);
        }
        const uint32_t pal_off = g_plttbase * (fmt == 2 ? 8u : 16u);
        d.pal = vram_pltt(pal_off, &d.pal_len);
        std::vector<uint32_t> rgba;
        // A texture whose texels, palette-index words or palette would run
        // off the mapped slots is not drawable as given: untextured, logged.
        const size_t texels = static_cast<size_t>(d.width) * d.height;
        static const int bpp[8] = {0, 8, 2, 4, 8, 2, 8, 16};
        const size_t need = texels * bpp[fmt] / 8;
        if (d.data_len <= 0 || need > static_cast<size_t>(d.data_len) ||
            (fmt == 5 && (d.index_len <= 0 || texels / 8 > static_cast<size_t>(d.index_len)))) {
            static int logged;
            if (logged++ < 8)
                std::fprintf(stderr, "gx: texture off the slots (TEXIMAGE %08x PLTT %04x)\n", g_teximage, g_plttbase);
            gx_bind_texture(nullptr, 0, 0);
            return;
        }
        if (std::getenv("NTR_TEX_TRACE"))
            std::fprintf(stderr, "gx: decode fmt %u %dx%d data %p+%d idx %p+%d pal %p+%d\n", fmt, d.width, d.height,
                         (const void *)d.data, d.data_len, (const void *)d.index, d.index_len, (const void *)d.pal, d.pal_len);
        if (!texture_decode(d, rgba)) { gx_bind_texture(nullptr, 0, 0); return; }
        it = g_vram_tex_cache.emplace(key, std::move(rgba)).first;
    }
    const int w = 8 << ((g_teximage >> 20) & 7), h = 8 << ((g_teximage >> 23) & 7);
    gx_bind_texture(it->second.data(), w, h);
    g.tex_key = key;
    g.teximage = g_teximage;
    g_head_old = true;
}

}  // namespace

void gx_teximage_param(uint32_t v) {
    g_teximage = v;
    g_tex_dirty = true;
}
void gx_pltt_base(uint32_t v) { g_plttbase = v & 0x1FFF; g_tex_dirty = true; }   // a 13-bit register
namespace { void resolve_texture() { bind_from_vram(); } }  // the anon decl above

int gx_store_count_reset() { int n = g_store_count; g_store_count = 0; return n; }

uint32_t gx_state_hash()
{
    uint32_t h = 2166136261u;
    const unsigned char *b = reinterpret_cast<const unsigned char *>(&g.pos);
    for (size_t i = 0; i < sizeof(Mat); ++i) h = (h ^ b[i]) * 16777619u;
    b = reinterpret_cast<const unsigned char *>(g.pos_stack);
    for (size_t i = 0; i < sizeof(Mat) * 4; ++i) h = (h ^ b[i]) * 16777619u;
    return h;
}

void gx_write_port(uint32_t addr, uint32_t value) {
    gx_stream_note(addr ^ value);
    const uint8_t cmd = static_cast<uint8_t>((addr - 0x04000400u) >> 2);
    const int need = param_count(cmd);
    if (need <= 1) {
        if (cmd == 0x50 || cmd == 0x40 || g_debug) exec(cmd, &value, 1);
        else exec_plain(cmd, &value, 0);
        return;
    }
    // Multi-parameter ports are written repeatedly; accumulate until satisfied.
    if (cmd != g_port_cmd) { g_port_cmd = cmd; g_port_have = 0; }
    if (g_port_have < 32) g_port_params[g_port_have++] = value;
    if (g_port_have >= need) {
        exec(cmd, g_port_params, g_port_have);
        g_port_have = 0;
        g_port_cmd = 0;
    }
}

void gx_reset() {
    g.tris.clear(); g.cut.clear();
    g = State{};
    g_head_old = g_lit_old = true;
    g_tris_vseq.clear(); g_cut_vseq.clear(); g_held_states.clear(); g_held_at.clear(); g_vseq = 0;
    g_step_nv = ~0u;   // (nothing to match a frozen refresh against)
    // VRAM-decoded texture cache: uploads can be replaced between scenes
    // (the soak reuses slot offsets per model), so stale entries must go.
    retire_textures();
    g_teximage = g_plttbase = 0;
    g_tex_dirty = false;
    // The stack slots must start as identity, not zero. dExtSimpleModel_c display lists open
    // with MTX_RESTORE against a slot the *scene* filled in earlier; rendering a
    // model on its own would otherwise load an all-zero matrix and collapse every
    // vertex onto the origin -- geometry decodes fine and nothing draws.
    for (int i = 0; i < 32; ++i) {
        g.pos_stack[i] = Mat::identity();
        g.vec_stack[i] = Mat::identity();
    }
    g.proj_stack[0] = g.proj_stack[1] = Mat::identity();
    ++g_proj_gen;
    g_queued = g_qpos = g_have = 0;
    g_port_cmd = 0; g_port_have = 0;
}

// SWAP_BUFFERS ends a 3D frame: the polygon list becomes the presented
// frame and starts over; matrices, lights and material state carry on, as
// the geometry engine's do.
Plain<GxTriangle> g_presented, g_presented_cut;
uint64_t g_swaps;
float g_presented_lights[4][6];
float g_presented_proj[16];
Plain<uint32_t> g_presented_vseq, g_presented_cut_vseq;   // the presented triangles' completing vertices
Plain<HeldTex> g_step_tex, g_step_cut_tex;                 // their own textures, as the step drew them
Mat g_step_proj{};
uint64_t g_held_miss = 0;                                        // frozen refreshes whose stream did not match (trace)
void swap_buffers() {
    const Mat pe = proj_eff();   // (the projection as drawn this frame -- before the count moves on: the in-betweens re-project with it)
    auto own = [](const Plain<GxTriangle> &v, Plain<HeldTex> &out) {
        out.resize(v.size());
        for (size_t i = 0; i < v.size(); ++i) out[i] = HeldTex{v[i].tex, v[i].tw, v[i].th, v[i].tex_key, v[i].teximage};
    };
    if (!g_gx_discard) {
        g_presented_wbuffer = g_wbuffer;
        g_presented.swap(g.tris);
        g_presented_cut.swap(g.cut);
        g_presented_vseq.swap(g_tris_vseq);
        g_presented_cut_vseq.swap(g_cut_vseq);
        g_step_nv = g_vseq;
        g_step_proj = g.proj;
        own(g_presented, g_step_tex);
        own(g_presented_cut, g_step_cut_tex);
    } else {   // a frozen refresh: the step's triangles with this refresh's textures (its own if the stream differs)
        const bool match = g_vseq == g_step_nv && g_held_at.size() == g_vseq && std::memcmp(&g.proj, &g_step_proj, sizeof g.proj) == 0;
        if (!match) ++g_held_miss;
        auto put = [&](Plain<GxTriangle> &v, const Plain<uint32_t> &vs, const Plain<HeldTex> &mine) {
            for (size_t i = 0; i < v.size(); ++i) {
                const HeldTex &h = match && i < vs.size() && vs[i] < g_held_at.size() ? g_held_states[g_held_at[vs[i]]] : mine[i];
                v[i].tex = h.tex; v[i].tw = h.tw; v[i].th = h.th; v[i].tex_key = h.key; v[i].teximage = h.teximage;
            }
        };
        if (g_vseq == 0) {   // (nothing drawn this refresh -- a scene fading out: nothing presented, as the redraw had it)
            g_presented_wbuffer = g_wbuffer;
            g_presented.clear(); g_presented_cut.clear(); g_presented_vseq.clear(); g_presented_cut_vseq.clear();
            g_step_tex.clear(); g_step_cut_tex.clear();
            g_step_nv = ~0u;   // (the next frozen refresh has no step to match)
        } else {
            put(g_presented, g_presented_vseq, g_step_tex);
            put(g_presented_cut, g_presented_cut_vseq, g_step_cut_tex);
        }
        static const bool tr = std::getenv("SM64DS_HELD_TRACE") != nullptr;
        if (tr) std::fprintf(stderr, "held frame: %u vertices (step %u), %zu texture changes, %s, misses so far %llu\n", g_vseq, g_step_nv,
                             g_held_states.size(), match ? "matched" : "NOT matched", (unsigned long long)g_held_miss);
    }
    g.tris.clear();
    g.cut.clear();
    g_tris_vseq.clear();
    g_cut_vseq.clear();
    g_held_states.clear();
    g_held_at.clear();
    g_vseq = 0;
    g_imm_begins.clear();
    ++g_swaps;
    ++g_proj_gen;   // (proj_eff eases once a frame)
    free_retired_textures();
    for (int i = 0; i < 4; ++i) {
        const State::Light &L = g.lights[i];
        const float v[6] = {L.dx, L.dy, L.dz, L.r, L.g, L.b};
        for (int k = 0; k < 6; ++k) g_presented_lights[i][k] = v[k];
    }
    for (int k = 0; k < 16; ++k) g_presented_proj[k] = pe.m[k];
    // The two-screen 3D minigames (the Bounce and Trampoline games, sm64ds_gx_d3d_delay): on the DS a frame's 3D is on
    // screen the frame after it was drawn, and these games lean on it -- each frame they draw the other screen's camera
    // and set POWCNT's swap for the 3D going on screen then, the last frame's. Shown the frame it was drawn (the port's
    // way) each screen got the other's view (the touch screen the sky, Mario where a tap on him misses). So here the
    // presented frame is the one before, as the DS's: the capture and both presents take it with this frame's swap
    static bool d3d_was;
    if (g_gx_d3d_delay && !g_gx_discard) {
        static Plain<GxTriangle> d_tris, d_cut;
        static Plain<uint32_t> d_vseq, d_cut_vseq;
        static Plain<HeldTex> d_tex, d_cut_tex;
        static float d_lights[4][6], d_proj[16];
        static bool d_wb;
        static uint32_t d_nv = ~0u;
        static Mat d_sproj{};
        if (!d3d_was) {   // (arriving: no frame before -- an empty one, as the DS's first)
            d_tris.clear(); d_cut.clear(); d_vseq.clear(); d_cut_vseq.clear(); d_tex.clear(); d_cut_tex.clear();
            std::memcpy(d_lights, g_presented_lights, sizeof d_lights); std::memcpy(d_proj, g_presented_proj, sizeof d_proj);
            d_wb = g_presented_wbuffer; d_nv = ~0u; d_sproj = g_step_proj;
        }
        g_presented.swap(d_tris); g_presented_cut.swap(d_cut); g_presented_vseq.swap(d_vseq); g_presented_cut_vseq.swap(d_cut_vseq);
        g_step_tex.swap(d_tex); g_step_cut_tex.swap(d_cut_tex);
        std::swap(g_presented_wbuffer, d_wb); std::swap(g_step_nv, d_nv); std::swap(g_step_proj, d_sproj);
        for (int i = 0; i < 4; ++i) for (int k = 0; k < 6; ++k) std::swap(g_presented_lights[i][k], d_lights[i][k]);
        for (int k = 0; k < 16; ++k) std::swap(g_presented_proj[k], d_proj[k]);
    }
    if (!g_gx_discard) d3d_was = g_gx_d3d_delay;
    static const bool hash_on = std::getenv("SM64DS_GX_HASH") != nullptr;   // debugging: each frame's triangles, hashed (comparing builds)
    if (hash_on) {   // (every field but where things sit in memory: the texture's address, the vertices' sources and identities)
        uint64_t h = 1469598103934665603ull;
        auto mix = [&h](const void *p, size_t n) { for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t *>(p)[i]) * 1099511628211ull; };
        for (const auto *vec : {&g_presented, &g_presented_cut})
            for (const GxTriangle &t : *vec) {
                for (const GxVertex &v : t.v) { mix(&v, offsetof(GxVertex, src)); }
                mix(&t.tw, sizeof t.tw); mix(&t.th, sizeof t.th); mix(&t.tex_key, sizeof t.tex_key); mix(&t.teximage, sizeof t.teximage);
                mix(&t.polyattr, sizeof t.polyattr); mix(&t.dif, sizeof t.dif); mix(&t.amb, sizeof t.amb); mix(&t.emi, sizeof t.emi);
                mix(&t.part, sizeof t.part); mix(&t.vp, sizeof t.vp);
            }
        mix(g_presented_proj, sizeof g_presented_proj);
        std::fprintf(stderr, "gxhash %llu: %zu %zu %016llx\n", (unsigned long long)g_swaps, g_presented.size(), g_presented_cut.size(), (unsigned long long)h);
    }
}

namespace {
Plain<GxTriangle> g_kept, g_kept_cut;
Plain<uint32_t> g_kept_vseq, g_kept_cut_vseq;
Plain<HeldTex> g_kept_step_tex, g_kept_step_cut_tex;
uint32_t g_kept_step_nv = ~0u;
Mat g_kept_step_proj{};
float g_kept_lights[4][6], g_kept_proj[16];
bool g_kept_wbuffer;
}
void gx_presented_keep() {
    g_kept = g_presented; g_kept_cut = g_presented_cut; g_kept_wbuffer = g_presented_wbuffer;
    g_kept_vseq = g_presented_vseq; g_kept_cut_vseq = g_presented_cut_vseq; g_kept_step_tex = g_step_tex; g_kept_step_cut_tex = g_step_cut_tex;
    g_kept_step_nv = g_step_nv; g_kept_step_proj = g_step_proj;
    std::memcpy(g_kept_lights, g_presented_lights, sizeof g_kept_lights);
    std::memcpy(g_kept_proj, g_presented_proj, sizeof g_kept_proj);
}
void gx_presented_restore() {
    g_presented.swap(g_kept); g_presented_cut.swap(g_kept_cut); g_presented_wbuffer = g_kept_wbuffer;
    g_presented_vseq.swap(g_kept_vseq); g_presented_cut_vseq.swap(g_kept_cut_vseq); g_step_tex.swap(g_kept_step_tex); g_step_cut_tex.swap(g_kept_step_cut_tex);
    g_step_nv = g_kept_step_nv; g_step_proj = g_kept_step_proj;
    std::memcpy(g_presented_lights, g_kept_lights, sizeof g_kept_lights);
    std::memcpy(g_presented_proj, g_kept_proj, sizeof g_kept_proj);
}
bool gx_frame_wbuffer() { return g_presented_wbuffer; }

void gx_frame_proj(float out[16]) {
    for (int k = 0; k < 16; ++k) out[k] = g_presented_proj[k];
}

void gx_frame_lights(float out[4][6]) {
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 6; ++k) out[i][k] = g_presented_lights[i][k];
}

const GxTriangle *gx_frame_polygons(size_t &count, uint64_t *swaps) {
    count = g_presented.size();
    if (swaps) *swaps = g_swaps;
    return g_presented.data();
}

const GxTriangle *gx_frame_cut(size_t &count) {
    count = g_presented_cut.size();
    return g_presented_cut.data();
}

uint32_t g_tex_generation;
void gx_invalidate_textures() { retire_textures(); ++g_tex_generation; }
namespace { void gx_invalidate_textures_churn() { gx_invalidate_textures(); } }
uint32_t gx_texture_generation() { return g_tex_generation; }

const GxTriangle *gx_polygons(size_t &count) {
    count = g.tris.size();
    return g.tris.empty() ? nullptr : g.tris.data();
}

void (*gx_render_host)(const GxTriangle *tris, uint32_t n, Framebuffer &fb) = nullptr;

namespace {
void render_tris(const Plain<GxTriangle> &tris, Framebuffer &fb) {
    static const char *only = std::getenv("NTR_GX_ONLY_ID");   // debugging: one polygon ID
    if (gx_render_host && !only) { gx_render_host(tris.data(), static_cast<uint32_t>(tris.size()), fb); return; }
    static GxDepth d;
    std::vector<GxOrdered<GxTriangle>> order;
    gx_order(tris.data(), tris.size(), order, only ? std::strtol(only, nullptr, 0) : -1);
    d.clear(0, SCREEN_H);
    for (const auto &o : order) gx_fill(*o.t, o.group, o.t->tex, fb, d, 0, SCREEN_H);
}
}  // namespace

void gx_render(Framebuffer &fb) { render_tris(g.tris, fb); }
void gx_render_frame(Framebuffer &fb) { render_tris(g_presented, fb); }

}  // namespace ntr

extern "C" void sm64ds_gx_discard(int on) { ntr::g_gx_discard = on != 0; }   // (game_rt.cpp's tick: DS-exact's frozen sub-steps)
extern "C" void sm64ds_gx_d3d_delay(int on) { ntr::g_gx_d3d_delay = on != 0; }   // (game_rt.cpp mg_pad: the two-screen 3D minigames)
extern "C" int sm64ds_gx_d3d_on() { return ntr::g_gx_d3d_delay ? 1 : 0; }   // (present.cpp: HiresPresent::alt_screen)
// the zoom easing at rest (proj_eff): a frozen refresh's projection is then the step's (while it eases, each refresh's
// is its own: those refreshes are drawn whole)
extern "C" int sm64ds_gx_zoom_settled(void) {
    const auto &z = ntr::g_zs;
    return !z.have || std::fabs(z.out - z.src.m[0]) <= 1e-6f * std::fabs(z.src.m[0]);
}
extern "C" void sm64ds_gx_obj(unsigned id) { ntr::g_gx_obj = id ? id % 65535u + 1u : 0u; ntr::g_head_old = true; }   // (game hostfixes: dActor_c::BeforeRender)
// smooth joints (game/skin.cpp): the corrections for the display list about to be sent; map null: none
extern "C" void sm64ds_gx_skin(unsigned base, unsigned words, const unsigned short *map, const float *k, unsigned n) {
    ntr::g_skin_base = base; ntr::g_skin_words = words; ntr::g_skin_map = map; ntr::g_skin_k = k; ntr::g_skin_n = n;
}
extern "C" void sm64ds_gx_mark(int on) { ntr::g_gx_mark = on > 0 ? static_cast<uint32_t>(on) : 0u; ntr::g_head_old = true; }   // (game hostfixes)

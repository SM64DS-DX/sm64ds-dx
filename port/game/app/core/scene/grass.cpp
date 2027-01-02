// The grass and meadow flowers (grass.h).
#include "core/scene/fast_round.h"
#include "core/scene/grass.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include "core/pack/pack.h"
#include "core/scene/level_look.h"
#include "core/settings/settings.h"
#include "platform/platform.h"

using namespace pack;

namespace scene {

// A face's outside, for what grows on it: its front, by its winding -- the side the DS draws as the
// front. Not "the side the camera is on": a face seen nearly edge-on would flip as the camera moved,
// and everything on it jump through to the other side. Taken from the corners' own order in the
// world (W: the triangle's corners as drawn, world space; e1 x e2 points out of the front, as the DS
// projects it -- a front face has a negative screen area), not from their places on the screen:
// those are the DS's rounded pixels, and a thin face seen nearly edge-on (a sliver of bank along a
// crease) had an area of a pixel or two whose sign wobbled as the camera moved -- taken for an
// overhang, its blades went and came back, a dark line of grass. n: the face's normal
// (either way up) is turned to that side. (SM64DS_OUTWARD_CHECK: the old screen test, compared on
// faces big on the screen.)
void face_outward(float *n, const float (*W)[3], const float *c, const float *cam, const float *sx, const float *sy) {
    const float e1[3] = {W[1][0] - W[0][0], W[1][1] - W[0][1], W[1][2] - W[0][2]};
    const float e2[3] = {W[2][0] - W[0][0], W[2][1] - W[0][1], W[2][2] - W[0][2]};
    const float f[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    if (n[0] * f[0] + n[1] * f[1] + n[2] * f[2] < 0) for (int j = 0; j < 3; ++j) n[j] = -n[j];
    static const bool check = std::getenv("SM64DS_OUTWARD_CHECK") != nullptr;   // debugging
    if (check) {
        static long agree, disagree, small_agree, small_disagree;
        const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
        const bool facing = n[0] * (cam[0] - c[0]) + n[1] * (cam[1] - c[1]) + n[2] * (cam[2] - c[2]) > 0;
        if (std::fabs(area) > 400) (facing == (area < 0) ? agree : disagree)++;
        else (facing == (area < 0) ? small_agree : small_disagree)++;
        if ((agree + disagree + small_agree + small_disagree) % 1000 == 0)
            std::fprintf(stderr, "outward check: big on screen %ld agree, %ld not; small (<= 400) %ld agree, %ld not\n", agree, disagree, small_agree, small_disagree);
    }
}

// A triangle's lasting identity, for the hedge cache. Its corners come back
// from the camera a little different every frame the view moves or shakes (the chain
// chomp's thuds; a 60 fps in-between frame's blended view: up to ~2 units), and a key
// from the rounded corners flipped for dozens of triangles a frame: each refilled all
// its cells, and the cache filled within seconds. So a triangle takes the identity of
// one seen lately with the same texture and its corners within 2.5 units of these (the
// oldest, when more than one: the same one every frame); one reshaped more than that
// (cut by the near plane) is a new one, and filled again.
uint64_t Grass::id_of(const HiresPresent &hp, uint64_t tex, const float (*W)[3]) {
    const float G = 8, tol2 = 2.5f * 2.5f;
    int g[3];
    for (int j = 0; j < 3; ++j) g[j] = (int)ifloor((W[0][j] + W[1][j] + W[2][j]) / 3 / G);
    auto bucket = [tex](int x, int y, int z) {
        const uint64_t h = tex * 0x9E3779B97F4A7C15ull ^ (uint64_t)(uint32_t)x * 0xC2B2AE3D27D4EB4Full ^
                           (uint64_t)(uint32_t)y * 0x27D4EB2F165667C5ull ^ (uint64_t)(uint32_t)z * 0x165667B19E3779F9ull;
        return h ^ (h >> 31);
    };
    GrassId *best = nullptr;
    const bool sh = shares();
    for (auto *map : {&store->ids, sh ? &new_ids : nullptr})   // (a deferred picture's own after the store's: as if put in after them)
    if (map)
    for (int dz = -1; dz <= 1; ++dz)
    for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
        const auto [a, b] = map->equal_range(bucket(g[0] + dx, g[1] + dy, g[2] + dz));
        for (auto it = a; it != b; ++it) {
            GrassId &id = it->second;
            if (id.tex != tex) continue;
            bool same = true;   // each corner by one of its corners (whatever order they come in)
            for (int k = 0; k < 3 && same; ++k) {
                bool near = false;
                for (int m = 0; m < 3 && !near; ++m) {
                    const float ex = W[k][0] - id.w[m][0], ey = W[k][1] - id.w[m][1], ez = W[k][2] - id.w[m][2];
                    near = ex * ex + ey * ey + ez * ez < tol2;
                }
                same = near;
            }
            if (same && (!best || id.born < best->born || (id.born == best->born && id.tk < best->tk))) best = &id;
        }
    }
    if (best) { use(best->used); return best->tk; }
    GrassId id{};
    std::memcpy(id.w, W, sizeof id.w);
    id.tex = tex;
    for (int k = 0; k < 3; ++k) {   // a sum: whatever order the corners come in
        uint64_t z = ((uint64_t)iround(W[k][0] / 2) * 0x27D4EB2F165667C5ull) ^ ((uint64_t)iround(W[k][1] / 2) * 0x94D049BB133111EBull) ^
                     ((uint64_t)iround(W[k][2] / 2) << 21);
        z = (z ^ (z >> 29)) * 0xBF58476D1CE4E5B9ull;
        id.tk += z ^ (z >> 32);
    }
    id.used = id.born = hp.frame;
    (sh ? new_ids : store->ids).emplace(bucket(g[0], g[1], g[2]), id);
    return id.tk;
}

// A ground plane's lasting identity, for the grass cells on the flat: a cell's blades are
// its points on that plane on the inside of the edges that cross it, whatever else the
// triangle's outline. A ground triangle cut by the view's edges comes back reshaped every
// frame the camera turns or shakes (by the chain chomp, 5 to 12 units a frame), a new
// triangle each time, and all its cells were filled again; now only those on the edge that
// moved are. The same texture, normals within 2.5 degrees and the plane within 2.5 units
// of each of the triangle's corners -- here, not at the world's origin, where slopes a
// degree or two apart could pass for one and a lower one took a ledge's cells: the same
// plane (the oldest such).
uint64_t Grass::plane_of(const HiresPresent &hp, uint64_t tex, const float *n, const float (*W)[3]) {
    const float d = n[0] * W[0][0] + n[1] * W[0][1] + n[2] * W[0][2];
    GrassPlane *best = nullptr;
    const bool sh = shares();
    for (auto *map : {&store->planes, sh ? &new_planes : nullptr})   // (a deferred picture's own after the store's)
    if (map)
    for (auto [a, b] = map->equal_range(tex); a != b; ++a) {
        GrassPlane &g = a->second;
        if (n[0] * g.n[0] + n[1] * g.n[1] + n[2] * g.n[2] < 0.999f) continue;
        bool on = true;
        for (int k = 0; k < 3 && on; ++k) on = std::fabs(g.n[0] * W[k][0] + g.n[1] * W[k][1] + g.n[2] * W[k][2] - g.d) <= 2.5f;
        if (!on) continue;
        if (!best || g.born < best->born) best = &g;
    }
    if (best) { use(best->used); return best->id; }
    ++grass_new_planes;
    GrassPlane g{{n[0], n[1], n[2]}, d, 0, hp.frame, hp.frame};
    uint64_t z = tex ^ (next_serial(hp) * 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    g.id = (z ^ (z >> 27)) | 1;
    (sh ? new_planes : store->planes).emplace(tex, g);
    return g.id;
}

// An edge's line on a plane (grassPlane): the edge's inward normal m (in plan on the
// flat, in the face's plane on a steep face) and offset, m.p >= o inside; the same within
// 2 degrees and passing within 2 units of both its ends (the oldest such)
uint64_t Grass::line_of(const HiresPresent &hp, uint64_t plane, const float *m, const float *p0, const float *p1) {
    const float o = m[0] * p0[0] + m[1] * p0[1] + m[2] * p0[2];
    GrassLine *best = nullptr;
    const bool sh = shares();
    for (auto *map : {&store->lines, sh ? &new_lines : nullptr})   // (a deferred picture's own after the store's)
    if (map)
    for (auto [a, b] = map->equal_range(plane); a != b; ++a) {
        GrassLine &g = a->second;
        if (m[0] * g.m[0] + m[1] * g.m[1] + m[2] * g.m[2] < 0.9994f) continue;
        if (std::fabs(g.m[0] * p0[0] + g.m[1] * p0[1] + g.m[2] * p0[2] - g.o) > 2.0f ||
            std::fabs(g.m[0] * p1[0] + g.m[1] * p1[1] + g.m[2] * p1[2] - g.o) > 2.0f) continue;
        if (!best || g.born < best->born) best = &g;
    }
    if (best) { use(best->used); return best->id; }
    ++grass_new_lines;
    GrassLine g{{m[0], m[1], m[2]}, o, 0, hp.frame, hp.frame};
    uint64_t z = plane ^ (next_serial(hp) * 0xD6E8FEB86659FD93ull);
    z = (z ^ (z >> 32)) * 0xD6E8FEB86659FD93ull;
    g.id = z ^ (z >> 29);
    (sh ? new_lines : store->lines).emplace(plane, g);
    return g.id;
}

// The grass cache in bounds, once a frame: past 2.5M blades, the cells not seen for two
// seconds go, then the oldest down to 2M. (It was done on every new cell, and when all
// had been seen lately -- a cannon flight over new ground, the chomp's shake refilling
// cells -- each one scanned the whole cache for nothing: seconds a frame.)
void Grass::trim(const HiresPresent &hp) {
    const uint32_t now = hp.frame;
    // (by each picture built alone, as before: one built at once with others leaves the store alone -- player 1's,
    //  built first, trims it)
    if (shares()) return;
    auto &grass_ids = store->ids;
    auto &grass_planes = store->planes;
    auto &grass_lines = store->lines;
    auto &grass_cache = store->cache;
    size_t &grass_cached = store->cached;
    if (now % 60 == 0) {   // the identities not seen for two seconds
        for (auto e = grass_ids.begin(); e != grass_ids.end();)
            e = now - e->second.used > 120 ? grass_ids.erase(e) : std::next(e);
        for (auto e = grass_planes.begin(); e != grass_planes.end();)
            e = now - e->second.used > 120 ? grass_planes.erase(e) : std::next(e);
        for (auto e = grass_lines.begin(); e != grass_lines.end();)
            e = now - e->second.used > 120 ? grass_lines.erase(e) : std::next(e);
    }
    // (a store split screen's pictures share: as much for each of them as one had alone)
    const size_t cap = 2500000 * (size_t)std::max(1u, store->users), keep = 2000000 * (size_t)std::max(1u, store->users);
    if (grass_cached <= cap) return;
    auto drop_before = [&](auto old) {
        for (auto e = grass_cache.begin(); e != grass_cache.end();)
            if (old(e->second.used)) { grass_cached -= e->second.blades.size(); e = grass_cache.erase(e); }
            else ++e;
    };
    drop_before([&](uint32_t used) { return now - used > 120; });
    store->reindex();
    if (grass_cached <= keep) return;
    std::vector<std::pair<uint32_t, size_t>> by_age;   // (last seen, blades), newest first
    by_age.reserve(grass_cache.size());
    for (const auto &[k, g] : grass_cache) by_age.push_back({g.used, g.blades.size()});
    std::sort(by_age.begin(), by_age.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    size_t sum = 0;
    uint32_t cut = 0;
    for (const auto &[used, n] : by_age)
        if ((sum += n) > keep) { cut = used; break; }
    drop_before([&](uint32_t used) { return used < cut; });
    store->reindex();
}

GrassStore &shared_store() {
    static GrassStore s;
    return s;
}

namespace {
std::mutex g_lead_m;
std::condition_variable g_lead_cv;
bool g_lead_growing = false;
}  // namespace

void grass_lead_begin() {
    std::lock_guard<std::mutex> lk(g_lead_m);
    g_lead_growing = true;
}

void grass_lead_done() {
    {
        std::lock_guard<std::mutex> lk(g_lead_m);
        if (!g_lead_growing) return;
        g_lead_growing = false;
    }
    g_lead_cv.notify_all();
}

void grass_lead_wait() {
    std::unique_lock<std::mutex> lk(g_lead_m);
    g_lead_cv.wait(lk, [] { return !g_lead_growing; });
}

GrassTri &GrassStore::add(uint64_t ck, GrassTri &&g) {
    const auto [e, added] = cache.emplace(ck, std::move(g));
    if (!added) return e->second;
    cached += e->second.blades.size();
    at_.put_new(ck, &e->second);
    return e->second;
}

void GrassStore::reindex() {
    at_.reset(std::max<size_t>(4096, cache.size()));
    for (auto &[k, g] : cache) at_.put_new(k, &g);
}

void GrassTri::measure() {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    share.resize(blades.size());
    for (size_t i = 0; i < blades.size(); ++i) {
        share[i] = blades[i].pos_seed[3];
        for (int j = 0; j < 3; ++j) { lo[j] = std::min(lo[j], (float)blades[i].pos_seed[j]); hi[j] = std::max(hi[j], (float)blades[i].pos_seed[j]); }
    }
    for (int j = 0; j < 3; ++j) mid[j] = blades.empty() ? 0.0f : (lo[j] + hi[j]) * 0.5f;
    reach = blades.empty() ? 0.0f : std::hypot(hi[0] - lo[0], std::hypot(hi[1] - lo[1], hi[2] - lo[2])) * 0.5f;
}

size_t GrassStore::bytes() const {
    size_t b = 0;
    for (const auto &[k, g] : cache) b += g.blades.capacity() * (sizeof(Blade) + sizeof(float)) + sizeof(GrassTri) + 48;   // (+ a node's)
    return b + ids.size() * (sizeof(GrassId) + 48) + planes.size() * (sizeof(GrassPlane) + 48) + lines.size() * (sizeof(GrassLine) + 48);
}

bool Grass::shares() const { return deferred && store == &shared_store(); }

void Grass::use(uint32_t &used) {
    if (shares()) touched.push_back(&used);   // (the store's: stamped at flush, after the others have read it)
    else used = frame_;
}

uint64_t Grass::next_serial(const HiresPresent &hp) {
    // (one built alone: the store's count, as before. One built at once: its own -- the frame, the picture and its
    //  count, the same every run whatever the threads' timing -- the store's count left alone)
    if (!shares()) return ++store->serial;
    return 0x4000000000000000ull | (uint64_t)hp.frame << 24 | (uint64_t)(split_ & 3) << 22 | ++local_n;
}

// Player 1's picture takes the shared store, emptied for a new area. The others take it too while in that area (a
// co-op part elsewhere, or about to follow, its own -- as before)
void Grass::begin(const HiresPresent &hp, int split_index) {
    split_ = split_index;
    frame_ = hp.frame;
    GrassStore &sh = shared_store();
    const int sub = (int)hp.sublevel;
    if (split_index == 0 && !deferred) {
        if (sh.sublevel != sub) { sh.clear(); sh.sublevel = sub; }
        store = &sh;
    } else if (sh.sublevel == sub) {
        store = &sh;
    } else {
        if (own.sublevel != sub) { own.clear(); own.sublevel = sub; }
        store = &own;
    }
    if (shares()) gen_ = sh.gen;
    else {   // (the pictures that grow from it this frame: the next frame's cap; a deferred one's counted at flush)
        if (store->users_frame != hp.frame) { store->users = std::max(1u, store->users_now); store->users_now = 0; store->users_frame = hp.frame; }
        ++store->users_now;
    }
}

GrassTri *Grass::find_cell(const HiresPresent &hp, uint64_t ck) {
    (void)hp;
    if (GrassTri *g = store->find(ck)) { use(g->used); return g; }
    if (shares())
        if (auto it = new_cells.find(ck); it != new_cells.end()) return &it->second;
    return nullptr;
}

GrassTri &Grass::add_cell(uint64_t ck, GrassTri &&g) {
    if (shares()) return new_cells.emplace(ck, std::move(g)).first->second;   // (counted at flush)
    return store->add(ck, std::move(g));
}

void Grass::count_cell(const GrassTri &g) {
    if (!shares()) store->cached += g.blades.size();
}

// A deferred picture's frame into the shared store, on the game's thread, the pictures in order: the identities it
// made after the store's (in the order made), its new cells (one another picture made first is kept), its uses
void Grass::flush(const HiresPresent &hp) {
    GrassStore &sh = shared_store();
    if (deferred && store == &sh && frame_ == hp.frame) {   // (one that grew this frame)
        if (drop_pending) { sh.clear(); drop_pending = false; }
        else if (gen_ == sh.gen) {
            for (uint32_t *u : touched) *u = hp.frame;
            for (auto &[k, v] : new_ids) sh.ids.emplace(k, v);
            for (auto &[k, v] : new_planes) sh.planes.emplace(k, v);
            for (auto &[k, v] : new_lines) sh.lines.emplace(k, v);
            for (auto &[k, v] : new_cells) sh.add(k, std::move(v));
            if (sh.users_frame != hp.frame) { sh.users = std::max(1u, sh.users_now); sh.users_now = 0; sh.users_frame = hp.frame; }
            ++sh.users_now;
        }
    }
    touched.clear();
    new_ids.clear(); new_planes.clear(); new_lines.clear(); new_cells.clear();
    local_n = 0;
    deferred = false;
}

// the pack switched or grew: the blades' colours went with it (a deferred picture's: at its flush, the others
// still reading the store)
void Grass::drop_store() {
    if (deferred) drop_pending = true;
    else shared_store().clear();
    own.clear();
}

void Grass::grow(GrassFrame &f, const HiresTri *t, const std::vector<uint32_t> &list, const std::vector<uint64_t> &keys) {
    const HiresPresent &hp = f.hp;
    // the cover (f.cover) by 16-unit cells of the plan, each triangle in every cell its
    // outline (grown by the margin) touches
    // A flat grid over the covers' extent (a count per cell, then the triangles in order, as a
    // counting sort: in each cell the triangles in the order of f.cover); a map of cells where the
    // extent is too large for one
    const float CG = 16, margin = 0.6f;
    auto cg_key = [](int x, int z) { return (uint64_t)(uint32_t)x << 32 | (uint32_t)z; };
    struct CgRect { int x0, z0, x1, z1; uint32_t ci; };
    static std::vector<CgRect> cg_rects_of[4];   // (each renderer's: theirs may grow at once)
    static std::vector<uint32_t> cg_start_of[4], cg_ids_of[4], fillp_of[4];
    auto &cg_rects = cg_rects_of[f.split_index & 3];
    auto &cg_start = cg_start_of[f.split_index & 3], &cg_ids = cg_ids_of[f.split_index & 3];
    std::unordered_map<uint64_t, std::vector<uint32_t>> cover_map;   // (the extent too large)
    cg_rects.clear();
    int cgx0 = INT_MAX, cgz0 = INT_MAX, cgx1 = INT_MIN, cgz1 = INT_MIN;
    for (uint32_t ci = 0, nc = list.empty() ? 0u : (uint32_t)f.cover.size(); ci < nc; ++ci) {   // (nothing to grow: no grid)
        const auto &c = f.cover[ci];
        const float x0 = std::min({c[0], c[3], c[6]}) - margin, x1 = std::max({c[0], c[3], c[6]}) + margin;
        const float z0 = std::min({c[2], c[5], c[8]}) - margin, z1 = std::max({c[2], c[5], c[8]}) + margin;
        if ((x1 - x0) * (z1 - z0) > 400 * 400) continue;   // a vast floor: it is the ground itself, not something on it
        const CgRect r{(int)ifloor(x0 / CG), (int)ifloor(z0 / CG), (int)ifloor(x1 / CG), (int)ifloor(z1 / CG), ci};
        if (r.x1 < r.x0 || r.z1 < r.z0) continue;
        cg_rects.push_back(r);
        cgx0 = std::min(cgx0, r.x0); cgz0 = std::min(cgz0, r.z0); cgx1 = std::max(cgx1, r.x1); cgz1 = std::max(cgz1, r.z1);
    }
    const int64_t cgw = cg_rects.empty() ? 0 : (int64_t)cgx1 - cgx0 + 1, cgh = cg_rects.empty() ? 0 : (int64_t)cgz1 - cgz0 + 1;
    const bool cg_flat = cgw * cgh <= (1 << 22);
    if (cg_flat) {
        cg_start.assign((size_t)(cgw * cgh) + 1, 0);
        for (const CgRect &r : cg_rects)
            for (int gz = r.z0; gz <= r.z1; ++gz)
                for (int gx = r.x0; gx <= r.x1; ++gx) ++cg_start[(size_t)((gz - cgz0) * cgw + (gx - cgx0)) + 1];
        for (size_t i = 1; i < cg_start.size(); ++i) cg_start[i] += cg_start[i - 1];
        cg_ids.resize(cg_start.back());
        auto &fillp = fillp_of[f.split_index & 3];
        fillp.assign(cg_start.begin(), cg_start.end() - 1);
        for (const CgRect &r : cg_rects)
            for (int gz = r.z0; gz <= r.z1; ++gz)
                for (int gx = r.x0; gx <= r.x1; ++gx) cg_ids[fillp[(size_t)((gz - cgz0) * cgw + (gx - cgx0))]++] = r.ci;
    } else {
        for (const CgRect &r : cg_rects)
            for (int gz = r.z0; gz <= r.z1; ++gz)
                for (int gx = r.x0; gx <= r.x1; ++gx) cover_map[cg_key(gx, gz)].push_back(r.ci);
    }
    // the covers in a cell, in order: [first, last)
    auto cover_cell = [&](int gx, int gz, const uint32_t *&first, const uint32_t *&last) {
        first = last = nullptr;
        if (cg_flat) {
            if (gx < cgx0 || gx > cgx1 || gz < cgz0 || gz > cgz1) return;
            const size_t i = (size_t)((gz - cgz0) * cgw + (gx - cgx0));
            first = cg_ids.data() + cg_start[i];
            last = cg_ids.data() + cg_start[i + 1];
        } else if (auto it = cover_map.find(cg_key(gx, gz)); it != cover_map.end()) {
            first = it->second.data();
            last = first + it->second.size();
        }
    };
    // a point is covered when a cover triangle lies over it -- within the margin of its outline
    // in plan, its surface there between a little below and a few units above the point
    // (by: the cover found, SM64DS_GRASS_NEAR)
    auto covered = [&](const float *p, bool steep_blade, uint32_t *by) -> bool {
        const uint32_t *first, *last;
        cover_cell((int)ifloor(p[0] / CG), (int)ifloor(p[2] / CG), first, last);
        for (const uint32_t *cp_i = first; cp_i != last; ++cp_i) {
            const uint32_t ci = *cp_i;
            const CoverPart &cp = f.cover_part[ci];
            if (cp.key && !steep_blade) continue;
            const auto &c = f.cover[ci];
            const float det = (c[5] - c[8]) * (c[0] - c[6]) + (c[6] - c[3]) * (c[2] - c[8]);
            if (std::fabs(det) < 1e-6f) continue;
            const float l0 = ((c[5] - c[8]) * (p[0] - c[6]) + (c[6] - c[3]) * (p[2] - c[8])) / det;
            const float l1 = ((c[8] - c[2]) * (p[0] - c[6]) + (c[0] - c[6]) * (p[2] - c[8])) / det;
            const float l2 = 1 - l0 - l1;
            bool in = l0 >= 0 && l1 >= 0 && l2 >= 0;
            if (!in) {   // within the margin of an edge
                for (int e = 0; e < 3 && !in; ++e) {
                    const float ax = c[e * 3], az = c[e * 3 + 2], bx = c[((e + 1) % 3) * 3], bz = c[((e + 1) % 3) * 3 + 2];
                    const float ex = bx - ax, ez = bz - az, el = ex * ex + ez * ez;
                    const float tt = el > 0 ? std::clamp(((p[0] - ax) * ex + (p[2] - az) * ez) / el, 0.0f, 1.0f) : 0;
                    in = std::hypot(p[0] - ax - ex * tt, p[2] - az - ez * tt) < margin;
                }
            }
            if (!in) continue;
            const float lc[3] = {std::clamp(l0, 0.0f, 1.0f), std::clamp(l1, 0.0f, 1.0f), std::clamp(l2, 0.0f, 1.0f)};
            const float ls = std::max(lc[0] + lc[1] + lc[2], 1e-6f);
            const float y = (lc[0] * c[1] + lc[1] * c[4] + lc[2] * c[7]) / ls;
            // a steep face's blade: as far up as its tallest blade reaches (6.4 units and its
            // lean), and its root a little proud of the surface too (a buried bank's top lip
            // flush with the path it lies under)
            if (!(steep_blade ? (y - p[1] > -1.5f && y - p[1] < 8.0f) : (y - p[1] > -0.75f && y - p[1] < 6.0f))) continue;
            if (cp.key) {   // a part-grass surface: none where its own map says grass (the bank's gentler top over its steeper foot)
                auto mi = grass_masks.find(cp.key);
                if (mi == grass_masks.end()) continue;
                const GrassMask &m = mi->second;
                const float tu = (lc[0] * cp.u[0] + lc[1] * cp.u[1] + lc[2] * cp.u[2]) / ls, tv = (lc[0] * cp.v[0] + lc[1] * cp.v[1] + lc[2] * cp.v[2]) / ls;
                auto wrap = [](float x, bool rep, bool flip) {
                    if (!rep) return std::clamp(x, 0.0f, 0.9999f);
                    const float k = (float)ifloor(x), f = x - k;
                    return flip && ((int64_t)k & 1) ? 1.0f - f : f;
                };
                const float fu = wrap(tu / m.tw, cp.teximage & 0x10000, cp.teximage & 0x40000), fv = wrap(tv / m.th, cp.teximage & 0x20000, cp.teximage & 0x80000);
                const uint32_t mx = std::min(m.mw - 1, (uint32_t)(fu * m.mw)), my = std::min(m.mh - 1, (uint32_t)(fv * m.mh));
                if (m.a[(size_t)my * m.mw + mx] >= 128) continue;
            }
            *by = ci;
            return true;
        }
        return false;
    };
    grass_inst.clear();
    flower_inst.clear();
    grass_misses = grass_edge_misses = grass_new_planes = grass_new_lines = 0;
    std::memset(grass_rej, 0, sizeof grass_rej);
    begin(hp, f.split_index);   // (the store: its area's -- a new area's, player 1's, starts empty)
    if ((int)hp.sublevel != grass_sublevel) {
        grass_sublevel = (int)hp.sublevel;
        for (auto &tr : f.trail) tr.clear();
        f.mover_trail.clear();
        f.petals.clear();
        f.footprints.prints.clear();
        for (auto &st : f.footprints.stride) st.on = false;
    }
    trim(hp);
    const float now = (float)(hp.frame / DS_HZ);
    for (int i = 0; i < 4; ++i) {   // where the players have been
        auto &tr = f.trail[i];
        const float *pp = hp.players[i];
        if (pp[3] < 0.5f) { tr.clear(); continue; }
        const bool moved = tr.empty() || std::hypot(pp[0] - tr.back()[0], pp[2] - tr.back()[2]) > 0.6f || now - tr.back()[3] > 0.25f;
        if (moved) tr.push_back({pp[0], pp[1], pp[2], now, 0});
        while (!tr.empty() && (now - tr.front()[3] > 2.5f || tr.size() > 48)) tr.erase(tr.begin());
    }
    for (int i = 0; i < 24; ++i) {   // the moving actors: theirs too
        const float *mp = hp.movers[i];
        if (mp[3] == 0) continue;
        auto &tr = f.mover_trail[(uint32_t)mp[3]];
        if (tr.empty() || std::hypot(mp[0] - tr.back()[0], mp[2] - tr.back()[2]) > 0.6f || now - tr.back()[3] > 0.25f)
            tr.push_back({mp[0], mp[1], mp[2], now, 0});
    }
    for (auto it = f.mover_trail.begin(); it != f.mover_trail.end();) {
        auto &tr = it->second;
        while (!tr.empty() && (now - tr.front()[3] > 2.0f || tr.size() > 12)) tr.erase(tr.begin());
        it = tr.empty() ? f.mover_trail.erase(it) : std::next(it);
    }
    f.footprints.stamp(f.hp, now);
    if (list.empty()) return;
    const float *v = f.fx_view;
    // fewer, broader blades (in keeping with the game's look), out to a wider range
    static const float R1 = std::getenv("SM64DS_GRASS_RANGE") ? (float)std::atof(std::getenv("SM64DS_GRASS_RANGE")) : 800.0f;   // the range (SM64DS_GRASS_RANGE: debugging)
    const float R0 = R1 * 0.43f, density = 0.2f;
    const float RK = R1 * kKelpRange;   // the kelp's
    float cam[3];
    for (int i = 0; i < 3; ++i) cam[i] = -(v[9] * v[i * 3] + v[10] * v[i * 3 + 1] + v[11] * v[i * 3 + 2]);
    auto hash = [](uint64_t h, uint32_t i) {
        uint64_t z = h + 0x9E3779B97F4A7C15ull * (i + 1);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return (float)((z ^ (z >> 31)) >> 40) / 16777216.0f;   // 0 .. 1
    };
    auto cell = [](int a, int b) {
        uint32_t h = (uint32_t)a * 374761393u + (uint32_t)b * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return (float)((h ^ (h >> 16)) & 0xFFFFFF) / 16777216.0f;
    };
    auto vnoise = [&](float x, float z) {   // value noise: where flowers gather
        const int ix = (int)ifloor(x), iz = (int)ifloor(z);
        float fx = x - ix, fz = z - iz;
        fx = fx * fx * (3 - 2 * fx);
        fz = fz * fz * (3 - 2 * fz);
        const float a = cell(ix, iz), b = cell(ix + 1, iz), c = cell(ix, iz + 1), d = cell(ix + 1, iz + 1);
        return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fz;
    };
    static const uint32_t petals[6] = {0xF5F5EB, 0xFFE040, 0xFF8CC0, 0xC09CFF, 0x8CC0FF, 0xFF5A50};
    const bool snowy = g_set.ambience && (stage_weather(f.weather_stage) == 1 || stage_cave(f.weather_stage) != 0);   // (no meadow flowers in the snow or underground)
    // underground (Hazy Maze Cave, the Metal Cap's cave, the castle's basement): a grass texture grows
    // moss -- low, dense, damp and dark -- not meadow blades. Not the haunt's yard (stage_cave 1), which is in the open
    const bool moss = stage_cave(f.weather_stage) >= 2;
    // SM64DS_GRASS_NEAR="x,z,r" (debugging, game units): the grass triangles about there, and
    // the blades each grows within r of it; and the covers about there
    static float near_p[3] = {0, 0, -1};
    static const bool near_on = [] {
        const char *e = std::getenv("SM64DS_GRASS_NEAR");
        return e && std::sscanf(e, "%f,%f,%f", &near_p[0], &near_p[1], &near_p[2]) == 3;
    }();
    std::map<uint32_t, int> near_blades;
    if (near_on)
        for (const auto &c : f.cover) {
            const float cx = (c[0] + c[3] + c[6]) / 3 * 8, cz = (c[2] + c[5] + c[8]) / 3 * 8;
            if (std::hypot(cx - near_p[0], cz - near_p[1]) < near_p[2] * 2)
                std::fprintf(stderr, "near cover %u: %.0f %.0f %.0f | %.0f %.0f %.0f | %.0f %.0f %.0f\n", hp.frame, c[0] * 8, c[1] * 8, c[2] * 8,
                             c[3] * 8, c[4] * 8, c[5] * 8, c[6] * 8, c[7] * 8, c[8] * 8);
        }
    // a cell's blades into a list: thinned toward the range, those in view, not under a cover;
    // false when the list is full (SM64DS_GRASS_SERIAL=1: as each cell is met, on this thread)
    struct GrassDraw { const GrassTri *g; uint64_t ck; uint32_t idx; float Rt0, Rt; };
    constexpr size_t kGrassCap = 240000;
    static const bool grass_serial = std::getenv("SM64DS_GRASS_SERIAL") != nullptr || near_on;   // (the near trace in order)
    std::vector<GrassDraw> draws;
    auto cull = [&](const GrassDraw &dr, auto &out, std::vector<Blade> &flowers, int *rej) -> bool {
        const GrassTri &g = *dr.g;
        // the cell as a whole first, by its ball (a little over, for rounding): all of it past the range, behind the
        // camera or beside the view; and the most any of its blades may be kept by, its nearest edge's
        const float reach = g.reach + 0.25f;
        float most = 1;
        {
            const float m[3] = {g.mid[0] - cam[0], g.mid[1] - cam[1], g.mid[2] - cam[2]};
            const float near_d = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]) - reach;
            most = near_d <= dr.Rt0 ? 1.0f : near_d >= dr.Rt ? 0.0f : 1.0f - (near_d - dr.Rt0) / (dr.Rt - dr.Rt0);
            most = std::min(1.0f, most * most + 1e-4f);
            if (near_d >= dr.Rt) { rej[0] += (int)g.blades.size(); return true; }
            float e[3];
            for (int j = 0; j < 3; ++j) e[j] = g.mid[0] * v[j] + g.mid[1] * v[3 + j] + g.mid[2] * v[6 + j] + v[9 + j];
            if (e[2] - reach > -1.5f) { rej[1] += (int)g.blades.size(); return true; }
            const float ahead = reach - e[2];   // (as far before the camera as any is)
            if (std::fabs(e[0]) - reach > ahead * 1.9f + 6 || std::fabs(e[1]) - reach > ahead * 1.3f + 6) { rej[2] += (int)g.blades.size(); return true; }
        }
        const uint64_t ck = dr.ck;
        const uint32_t idx = dr.idx;
        const float Rt0 = dr.Rt0, Rt = dr.Rt;
        const float C = 32;
        uint32_t covered_by = 0;
        bool near_cover = false;   // a cover about the cell: its flat blades are tested (covered)
        for (int gz = (int)ifloor((g.c[2] - C * 0.5f - 1) / CG); gz <= (int)ifloor((g.c[2] + C * 0.5f + 1) / CG) && !near_cover; ++gz)
            for (int gx = (int)ifloor((g.c[0] - C * 0.5f - 1) / CG); gx <= (int)ifloor((g.c[0] + C * 0.5f + 1) / CG) && !near_cover; ++gx)
            {
                const uint32_t *first, *last;
                cover_cell(gx, gz, first, last);
                near_cover = first != last;
            }
        for (size_t bi = 0; bi < g.share.size(); ++bi) {
            if (g.share[bi] >= most) { ++rej[0]; continue; }
            const Blade &b = g.blades[bi];
            const float dx = b.pos_seed[0] - cam[0], dy = b.pos_seed[1] - cam[1], dz = b.pos_seed[2] - cam[2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float keep = d <= Rt0 ? 1.0f : d >= Rt ? 0.0f : 1.0f - (d - Rt0) / (Rt - Rt0);
            if (b.pos_seed[3] >= keep * keep) { ++rej[0]; continue; }
            float e[3];
            for (int j = 0; j < 3; ++j)
                e[j] = b.pos_seed[0] * v[j] + b.pos_seed[1] * v[3 + j] + b.pos_seed[2] * v[6 + j] + v[9 + j];
            if (e[2] > -1.5f) { ++rej[1]; continue; }
            if (std::fabs(e[0]) > -e[2] * 1.9f + 6 || std::fabs(e[1]) > -e[2] * 1.3f + 6) { ++rej[2]; continue; }
            // under another solid surface: none. A steep face's blade by the space in front of
            // its face (3 units out): capped there, the face is buried (a bank under the path,
            // the seam's blades poking up); a bank showing below a path's edge has open air
            const bool steep_b = b.pad[0] > 1.5f;
            const float probe_p[3] = {b.pos_seed[0] + (steep_b ? 3 * b.nrm_h[0] : 0), b.pos_seed[1] + (steep_b ? 3 * b.nrm_h[1] : 0),
                                      b.pos_seed[2] + (steep_b ? 3 * b.nrm_h[2] : 0)};
            if (near_cover && b.pad[0] > 0 && covered(probe_p, steep_b, &covered_by)) {
                if (near_on && b.pad[0] > 1.5f && std::hypot(b.pos_seed[0] * 8 - near_p[0], b.pos_seed[2] * 8 - near_p[1]) < near_p[2]) {
                    const auto &c = f.cover[covered_by];
                    std::fprintf(stderr, "near covered %u: tri %u tex %016llx root %.0f %.0f %.0f by cover %u part %d: %.0f %.0f %.0f | %.0f %.0f %.0f | %.0f %.0f %.0f\n", hp.frame, idx,
                                 (unsigned long long)keys[t[idx].tex], b.pos_seed[0] * 8, b.pos_seed[1] * 8, b.pos_seed[2] * 8, covered_by, f.cover_part[covered_by].key != 0,
                                 c[0] * 8, c[1] * 8, c[2] * 8, c[3] * 8, c[4] * 8, c[5] * 8, c[6] * 8, c[7] * 8, c[8] * 8);
                }
                ++rej[3];
                if (static const bool ct = std::getenv("SM64DS_COVER_TRACE") != nullptr; ct && covered_by < f.cover_key.size()) {
                    static std::mutex m;
                    std::lock_guard<std::mutex> lk(m);
                    ++f.cover_hits[f.cover_key[covered_by]];
                }
                continue;
            }
            if (near_on && std::hypot(b.pos_seed[0] * 8 - near_p[0], b.pos_seed[2] * 8 - near_p[1]) < near_p[2])
                std::fprintf(stderr, "near drawn %u: tri %u tex %016llx cell %016llx centre %.0f %.0f %.0f at %.0f %.0f %.0f\n", hp.frame, idx,
                             (unsigned long long)keys[t[idx].tex], (unsigned long long)ck, g.c[0] * 8, g.c[1] * 8, g.c[2] * 8,
                             b.pos_seed[0] * 8, b.pos_seed[1] * 8, b.pos_seed[2] * 8);
            out.push_back(b);
            if (b.flags & 1) flowers.push_back(b);
            if (out.size() >= kGrassCap) return false;
        }
        return true;
    };
    // SM64DS_GRASS_KEYTRACE=key (debugging): that texture's triangles in the grass list, the blade
    // spots tried on them, refused by its mask, and grown (the size bits of the key ignored)
    static const uint64_t gk_trace = std::getenv("SM64DS_GRASS_KEYTRACE") ? std::strtoull(std::getenv("SM64DS_GRASS_KEYTRACE"), nullptr, 16) : 0;
    int gkc[5] = {};   // listed, past the range and plane tests, tried, masked out, grown
    // the distance from a point to a triangle's edges (it lies outside): in plan (x, z), and in 3D for a point on its plane
    auto tri_dist2 = [](float px, float pz, const float (*T)[3]) {
        float best = 1e30f;
        for (int k = 0; k < 3; ++k) {
            const float *a = T[k], *b = T[(k + 1) % 3];
            const float ex = b[0] - a[0], ez = b[2] - a[2], l2 = ex * ex + ez * ez;
            const float t = l2 > 1e-12f ? std::clamp(((px - a[0]) * ex + (pz - a[2]) * ez) / l2, 0.0f, 1.0f) : 0.0f;
            best = std::min(best, std::hypot(px - (a[0] + ex * t), pz - (a[2] + ez * t)));
        }
        return best;
    };
    auto tri_dist3 = [](const float *P, const float (*T)[3]) {
        float best = 1e30f;
        for (int k = 0; k < 3; ++k) {
            const float *a = T[k], *b = T[(k + 1) % 3];
            const float e[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, l2 = e[0] * e[0] + e[1] * e[1] + e[2] * e[2];
            const float t = l2 > 1e-12f ? std::clamp(((P[0] - a[0]) * e[0] + (P[1] - a[1]) * e[1] + (P[2] - a[2]) * e[2]) / l2, 0.0f, 1.0f) : 0.0f;
            best = std::min(best, std::hypot(P[0] - (a[0] + e[0] * t), std::hypot(P[1] - (a[1] + e[1] * t), P[2] - (a[2] + e[2] * t))));
        }
        return best;
    };
    // A face as its new cells are filled from it: kept past the loop below, which only notes them -- each cell is filled
    // from its own face alone, so all together on all cores, after it
    struct FillFace {
        const HiresTri *tr;
        uint32_t idx;
        float W[3][3], n[3], tol[3];
        float e1[3], e2[3], d00, d01, d11, den;   // a steep face's: its edges, and the sums its points are placed by (den: the flat's determinant)
        const std::array<float, 3> *mean;
        const GrassMask *mask;
        float kelp_surface;
        bool steep, kelp, tuft, gk;
    };
    struct FillCell { const FillFace *ff; GrassTri *g; int cx, cy, cz; uint64_t cs; };
    std::deque<FillFace> faces;
    std::vector<FillCell> fills;
    // a blade at barycentrics bc (point i of cell seed cs), into g -- unless a part-grass
    // texture's map says the spot is not grass
    auto add_blade = [&](const FillFace &ff, GrassTri &g, const float bc[3], float px, float pz, uint64_t cs, int i) {
        const HiresTri &tr = *ff.tr;
        const auto &W = ff.W;
        const auto &n = ff.n;
        const auto &mean = *ff.mean;
        const GrassMask *mask = ff.mask;
        const bool steep = ff.steep, kelp = ff.kelp, tuft = ff.tuft, gk = ff.gk;
        const float kelp_surface = ff.kelp_surface;
        if (tuft && (vnoise(px / 30.0f + 31.7f, pz / 30.0f) * 0.6f + vnoise(px / 7.0f, pz / 7.0f + 9.1f) * 0.4f < 0.62f || hash(cs, 7 * i + 1) > 0.07f)) return;   // a clump here and there
        // moss in patches, the floor bare between them; a cushion every so often within one
        if (moss && !kelp && !tuft && (vnoise(px / 16.0f + 3.3f, pz / 16.0f) * 0.65f + vnoise(px / 5.0f + 7.7f, pz / 5.0f) * 0.35f < 0.5f || hash(cs, 7 * i + 1) > 0.3f)) return;
        // stands of it, a few broad fronds each: patches over about a third of the seabed (fewer, a
        // whole bay floor showed one or two fronds)
        // (thin enough to see through)
        if (kelp && (vnoise(px / 22.0f + 5.1f, pz / 22.0f) * 0.7f + vnoise(px / 5.0f, pz / 5.0f + 2.2f) * 0.3f < 0.68f || hash(cs, 7 * i + 1) > 0.07f)) return;
        if (gk) ++gkc[2];
        if (mask) {   // a part-grass texture: only where its map says grass
            // read at the nearest point inside the face: a point in the edge's grace
            // past it would read past the texture's edge, and a repeating texture
            // wraps -- the grass strip along a plinth's foot sprouted along its top
            float bi[3] = {std::max(bc[0], 0.0f), std::max(bc[1], 0.0f), std::max(bc[2], 0.0f)};
            const float bs = std::max(bi[0] + bi[1] + bi[2], 1e-6f);
            for (float &q : bi) q /= bs;
            const float tu = bi[0] * tr.u[0] + bi[1] * tr.u[1] + bi[2] * tr.u[2];
            const float tv = bi[0] * tr.v[0] + bi[1] * tr.v[1] + bi[2] * tr.v[2];
            // the texture's own wrap (TEXIMAGE_PARAM): repeat (bits 16, 17), each
            // mirrored every other copy (18, 19), else clamped
            auto wrap = [](float x, bool rep, bool flip) {
                if (!rep) return std::clamp(x, 0.0f, 0.9999f);
                const float k = (float)ifloor(x), f = x - k;
                return flip && ((int64_t)k & 1) ? 1.0f - f : f;
            };
            const uint32_t ti = tr.teximage;
            const float fu = wrap(tu / mask->tw, ti & 0x10000, ti & 0x40000);
            const float fv = wrap(tv / mask->th, ti & 0x20000, ti & 0x80000);
            const uint32_t mx = std::min(mask->mw - 1, (uint32_t)(fu * mask->mw)), my = std::min(mask->mh - 1, (uint32_t)(fv * mask->mh));
            if (mask->a[(size_t)my * mask->mw + mx] < 128) { if (gk) ++gkc[3]; return; }
        }
        if (gk) ++gkc[4];
        Blade b{};
        // tested against the covers as it is drawn (draw_cell), not here: what covers it
        // depends on what the frame draws, and a cell filled while a cover was out of the
        // drawn scene would keep its blades
        b.pad[0] = kelp ? 0.0f : steep ? 2.0f : 1.0f;   // 1 flat, 2 a steep face's, 0 untested (seaweed: the seabed it stands on is a cover)
        float vc[3] = {0, 0, 0};
        for (int k = 0; k < 3; ++k) {
            for (int j = 0; j < 3; ++j) b.pos_seed[j] += bc[k] * W[k][j];
            const uint32_t col = tr.color[k];
            vc[0] += bc[k] * ((col >> 16) & 0xFF) / 255.0f;
            vc[1] += bc[k] * ((col >> 8) & 0xFF) / 255.0f;
            vc[2] += bc[k] * (col & 0xFF) / 255.0f;
        }
        b.pos_seed[3] = hash(cs, 7 * i + 3);
        for (int j = 0; j < 3; ++j) b.nrm_h[j] = n[j];
        b.nrm_h[3] = (3.4f + 3.0f * hash(cs, 7 * i + 4)) * (kelp ? 11.0f : tuft ? 0.8f : 1.0f);
        if (kelp) {   // no taller than most of the water over it (none breaking the surface)
            b.flags = 16u;
            // each frond's own root under water too (a big face's middle under it, its top edge
            // above it -- up a pool's bank)
            const float sy = water_over(f.kelp_water, b.pos_seed[0], b.pos_seed[1], b.pos_seed[2]);
            if (!(sy > b.pos_seed[1] + 4)) return;
            const float surf = std::min(kelp_surface, sy);
            // no taller than 60% of the water over it, nor than ~2 Marios (22 view units): a surface
            // reached over the wrong water (the bay's over its cave pool) grew it out of the water
            b.nrm_h[3] = std::min({b.nrm_h[3], (surf - b.pos_seed[1]) * 0.6f, 22.0f});
            if (b.nrm_h[3] < 3.0f) return;
        }
        const float var = 0.82f + 0.32f * hash(cs, 7 * i + 5);
        uint32_t rgb = 0;
        for (int j = 0; j < 3; ++j)
            rgb |= (uint32_t)std::clamp(mean[j] * vc[j] * var * 1.08f * 255.0f, 0.0f, 255.0f) << (16 - 8 * j);
        b.col = rgb;
        if (moss && !kelp && !tuft) {
            // a moss cushion: a low dome of many fine, short strands, each leaning out from its middle
            // (as the desert's tufts, flags 32), so it reads as fuzz in a patch, not blades
            static const float tint[3] = {0.88f, 0.98f, 0.66f};   // the ground's colour gone a little olive
            const int nb = 80 + (int)(hash(cs, 7 * i + 6) * 50);   // (two dozen read as a sprig of spikes: the nap needs them packed)
            const float R = 1.3f + 1.3f * hash(cs, 7 * i + 2);   // (view units: a cushion a hand or two across)
            for (int q = 0; q < nb; ++q) {
                Blade t = b;
                const float a = hash(cs, 97 * q + 11) * 6.2831853f, rr = std::sqrt(hash(cs, 97 * q + 13)) * R;
                t.pos_seed[0] += std::cos(a) * rr; t.pos_seed[2] += std::sin(a) * rr;
                t.pos_seed[3] = hash(cs, 97 * q + 17);
                t.nrm_h[3] = (0.3f + 0.3f * hash(cs, 97 * q + 19)) * (1.0f - 0.6f * rr / R) * (0.8f + 0.25f * R);   // domed and low: tallest in the middle
                t.flags = 32u;
                t.pad[1] = a + (hash(cs, 97 * q + 23) - 0.5f) * 0.8f;   // its lean: out from the cushion's middle
                const float v = 0.85f + 0.3f * hash(cs, 97 * q + 31);
                uint32_t mc = 0;
                for (int j = 0; j < 3; ++j) mc |= (uint32_t)std::clamp(((rgb >> (16 - 8 * j)) & 0xFF) * tint[j] * v, 0.0f, 255.0f) << (16 - 8 * j);
                t.col = mc;
                g.blades.push_back(t);
            }
            return;
        }
        const float bloom = vnoise(px / 24.0f, pz / 24.0f);
        if (!steep && !snowy && !tuft && !kelp && bloom > 0.68f && hash(cs, 7 * i + 6) < 0.1f) {   // a meadow flower (none on the snowy stages)
            const int pi = ((int)(cell((int)ifloor(px / 24.0f), (int)ifloor(pz / 24.0f)) * 6) +
                            (hash(cs, 7 * i + 7) < 0.2f ? 1 : 0)) % 6;
            b.flags = 1u | (uint32_t)pi << 8;
            b.col = petals[pi];
            b.nrm_h[3] = 4.2f + 2.4f * hash(cs, 7 * i + 4);
        }
        if (tuft) {   // desert grass: a dense clump of thin blades fanning out from its middle
            static const float tan_[3] = {1.0f, 0.88f, 0.62f}, sage_[3] = {0.78f, 0.8f, 0.64f};
            const int nb = 26 + (int)(hash(cs, 7 * i + 6) * 14);
            const float big = 0.75f + 0.6f * hash(cs, 7 * i + 2);   // some clumps bigger than others
            for (int q = 0; q < nb; ++q) {
                Blade t = b;
                const float a = hash(cs, 97 * q + 11) * 6.2831853f, rr = std::sqrt(hash(cs, 97 * q + 13)) * 0.5f * big;
                t.pos_seed[0] += std::cos(a) * rr; t.pos_seed[2] += std::sin(a) * rr;
                t.pos_seed[3] = hash(cs, 97 * q + 17);
                t.nrm_h[3] = (6.0f + 3.5f * hash(cs, 97 * q + 19)) * big * (1.0f - 0.4f * rr / (0.5f * big + 1e-3f));   // taller in the middle
                t.flags = 32u;
                t.pad[1] = a + (hash(cs, 97 * q + 23) - 0.5f) * 0.6f;   // its lean: out from the clump's middle
                const float *m = hash(cs, 97 * q + 29) < 0.3f ? sage_ : tan_;
                const float v = 0.85f + 0.3f * hash(cs, 97 * q + 31);
                uint32_t col = 0;
                for (int j = 0; j < 3; ++j) col |= (uint32_t)std::clamp(m[j] * (0.75f + 0.25f * vc[j]) * v * 255.0f, 0.0f, 255.0f) << (16 - 8 * j);
                t.col = col;
                g.blades.push_back(t);
            }
            return;
        }
        g.blades.push_back(b);
        if (near_on && std::hypot(b.pos_seed[0] * 8 - near_p[0], b.pos_seed[2] * 8 - near_p[1]) < near_p[2]) ++near_blades[ff.idx];
    };
    // a new cell's blades, of the face it was first met on
    auto fill_cell = [&](const FillCell &fc) {
        const FillFace &ff = *fc.ff;
        GrassTri &g = *fc.g;
        const auto &W = ff.W;
        const auto &n = ff.n;
        const auto &tol = ff.tol;
        const float C = 32;
        const int cx = fc.cx, cy = fc.cy, cz = fc.cz;
        const uint64_t cs = fc.cs;
        if (ff.steep) {
            const auto &e1 = ff.e1;
            const auto &e2 = ff.e2;
            const float d00 = ff.d00, d01 = ff.d01, d11 = ff.d11, den = ff.den;
            const int count = (int)(C * C * density);   // a slab a cell thick: the face's share of it
            for (int i = 0; i < count; ++i) {
                const float p[3] = {(cx + hash(cs, 3 * i + 1)) * C, (cy + hash(cs, 3 * i + 2)) * C, (cz + hash(cs, 3 * i + 3)) * C};
                const float dist = (p[0] - W[0][0]) * n[0] + (p[1] - W[0][1]) * n[1] + (p[2] - W[0][2]) * n[2];
                if (std::fabs(dist) > C * 0.5f) continue;
                const float q[3] = {p[0] - n[0] * dist - W[0][0], p[1] - n[1] * dist - W[0][1], p[2] - n[2] * dist - W[0][2]};
                const float d20 = q[0] * e1[0] + q[1] * e1[1] + q[2] * e1[2], d21 = q[0] * e2[0] + q[1] * e2[1] + q[2] * e2[2];
                const float b1 = (d11 * d20 - d01 * d21) / den, b2 = (d00 * d21 - d01 * d20) / den, b0 = 1 - b1 - b2;
                if (b0 < tol[0] || b1 < tol[1] || b2 < tol[2]) continue;
                // (in the grace past an edge: within a unit of the face itself -- by the edges'
                //  lines alone, a sliver's sharp tip took points 20 units past it: blades in the
                //  air off a ledge's corner, in Bob-omb Battlefield)
                if (b0 < 0 || b1 < 0 || b2 < 0) {
                    const float P3[3] = {W[0][0] + q[0], W[0][1] + q[1], W[0][2] + q[2]};
                    if (tri_dist3(P3, W) > 1.0f) continue;
                }
                const float bc[3] = {b0, b1, b2};
                add_blade(ff, g, bc, p[0], p[2], cs, i);
            }
        } else {
            const float det = ff.den;
            // the cell's points are one sequence for every triangle in it; this one takes
            // as many as its surface needs (a slope: more, as its plan is smaller)
            const int count = (int)(C * C * density / std::max(n[1], 0.08f));
            for (int i = 0; i < count; ++i) {
                const float px = (cx + hash(cs, 2 * i + 1)) * C, pz = (cz + hash(cs, 2 * i + 2)) * C;
                const float l0 = ((W[1][2] - W[2][2]) * (px - W[2][0]) + (W[2][0] - W[1][0]) * (pz - W[2][2])) / det;
                const float l1 = ((W[2][2] - W[0][2]) * (px - W[2][0]) + (W[0][0] - W[2][0]) * (pz - W[2][2])) / det;
                const float l2 = 1 - l0 - l1;
                if (l0 < tol[0] || l1 < tol[1] || l2 < tol[2]) continue;
                // (in the grace past an edge: within a unit of the triangle in plan -- by the edges'
                //  lines alone, a sliver's sharp tip took points far past it, blades in the air)
                if ((l0 < 0 || l1 < 0 || l2 < 0) && tri_dist2(px, pz, W) > 1.0f) continue;
                const float bc[3] = {l0, l1, l2};
                add_blade(ff, g, bc, px, pz, cs, i);
            }
        }
        g.measure();
    };
    constexpr float kGrassSlack = 3.0f;
    for (uint32_t idx : list) {
        const HiresTri &tr = t[idx];
        const bool gk = gk_trace && ((keys[tr.tex] ^ gk_trace) & 0xFFFFFFFFFFFFull) == 0;
        if (gk) ++gkc[0];
        float W[3][3];
        uint64_t h = 1469598103934665603ull ^ keys[tr.tex];
        for (int k = 0; k < 3; ++k) {
            const float d[3] = {tr.ex[k] - v[9], tr.ey[k] - v[10], tr.ez[k] - v[11]};
            for (int r = 0; r < 3; ++r) {
                W[k][r] = d[0] * v[r * 3] + d[1] * v[r * 3 + 1] + d[2] * v[r * 3 + 2];
                h = (h ^ (uint64_t)iround(W[k][r] * 8)) * 1099511628211ull;
            }
        }
        float c[3], r = 0;
        for (int j = 0; j < 3; ++j) c[j] = (W[0][j] + W[1][j] + W[2][j]) / 3;
        for (int k = 0; k < 3; ++k) r = std::max(r, std::hypot(W[k][0] - c[0], std::hypot(W[k][1] - c[1], W[k][2] - c[2])));
        const float cd = std::hypot(c[0] - cam[0], std::hypot(c[1] - cam[1], c[2] - cam[2]));
        if (cd - r > RK) continue;   // (the kelp's range; the rest's below, once it is known which)
        // the triangle's plane: ground only (not walls or cliffs)
        const float u[3] = {W[1][0] - W[0][0], W[1][1] - W[0][1], W[1][2] - W[0][2]};
        const float w[3] = {W[2][0] - W[0][0], W[2][1] - W[0][1], W[2][2] - W[0][2]};
        float n[3] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
        const float nl = std::hypot(n[0], std::hypot(n[1], n[2]));
        if (nl < 1e-6f) continue;
        for (float &q : n) q /= nl;
        if (n[1] < 0) for (float &q : n) q = -q;
        static const int probe = std::getenv("SM64DS_GRASS_PROBE") ? std::atoi(std::getenv("SM64DS_GRASS_PROBE")) : -1;   // debugging: one triangle
        if ((int)idx == probe)
            std::fprintf(stderr, "grass probe %u: n %.2f %.2f %.2f, centre %.1f %.1f %.1f (cam %.1f %.1f %.1f), corners y %.1f %.1f %.1f\n", idx, n[0], n[1], n[2],
                         c[0], c[1], c[2], cam[0], cam[1], cam[2], W[0][1], W[1][1], W[2][1]);
        // Steep faces (past 60 degrees, banks and cliff sides) are seeded in their own plane
        // from a 3D world grid, as the hedges are: from above, their plan is a sliver that the
        // corners' drift reshapes every frame (the grass flickered), and the walls past 85
        // degrees grew none at all. Gentler ground is seeded on its plan, below.
        const bool steep = n[1] < 0.5f;
        if (steep) {   // its outside: its front (a bank's face, not its inside)
            face_outward(n, W, c, cam, tr.x, tr.y);
            if (n[1] < -0.05f) continue;   // an overhang: nothing grows under it
        }
        const float C = 32;
        // dry tufts on the desert's sand (not a grass texture): straw, in sparse clumps, short
        const auto mean_it = grass_tex.find(keys[tr.tex]);
        bool kelp = false;   // seaweed: not a grass texture, under water (the list took it for that)
        float kelp_surface = 0;
        if (mean_it == grass_tex.end())
            if (const float sy = water_over(f.kelp_water, c[0], c[1], c[2]); sy > c[1] + 16) { kelp = true; kelp_surface = sy; }
        if (kelp && steep) continue;
        // the kelp further out than the grass: sparse, it popped in near the camera; thinning out over the far half
        // of its range
        if (!kelp && cd - r > R1) continue;
        const float Rt = kelp ? RK : R1, Rt0 = kelp ? RK * 0.5f : R0;
        const bool tuft = mean_it == grass_tex.end() && !kelp;
        static const std::array<float, 3> straw = {0.62f, 0.6f, 0.3f};   // dry khaki-olive (sand-coloured ones vanished on the sand)
        static const std::array<float, 3> weed = {0.3f, 0.24f, 0.08f};   // dark olive-brown kelp, not grass green
        // desert grass: clumps of sun-bleached gold, some dusty sage, now and then a rusty dead one
        // -- not the meadow's green (a clump all one shade, set by where it grows)
        const auto &mean = kelp ? weed : tuft ? straw : mean_it->second;
        auto mi = grass_masks.find(keys[tr.tex]);
        const GrassMask *mask = mi != grass_masks.end() ? &mi->second : nullptr;
        if (gk) ++gkc[1];
        const FillFace *ff = nullptr;   // (this triangle's, once a cell of it is new)
        auto face = [&](const float *tol, float den, const float *e1, const float *e2, float d00, float d01, float d11) {
            if (ff) return ff;
            FillFace &q = faces.emplace_back();
            q.tr = &tr; q.idx = idx;
            std::memcpy(q.W, W, sizeof q.W); std::memcpy(q.n, n, sizeof q.n); std::memcpy(q.tol, tol, sizeof q.tol);
            if (e1) { std::memcpy(q.e1, e1, sizeof q.e1); std::memcpy(q.e2, e2, sizeof q.e2); }
            q.d00 = d00; q.d01 = d01; q.d11 = d11; q.den = den;
            q.mean = &mean; q.mask = mask; q.kelp_surface = kelp_surface;
            q.steep = steep; q.kelp = kelp; q.tuft = tuft; q.gk = gk;
            return ff = &q;
        };
        // a cell's blades, cached by ck (filled the first time: fill_cell), into this frame's
        // list: thinned toward the range, those in view; false when the list is full
        auto draw_cell = [&](uint64_t ck, const float centre[3], auto of_face, int cx, int cy, int cz, uint64_t cs) {
            GrassTri *gp = find_cell(hp, ck);   // (its use noted)
            if (!gp) {
                ++grass_misses;   // (trimGrassCache keeps the cache in bounds)
                GrassTri g;
                for (int j = 0; j < 3; ++j) g.c[j] = centre[j];
                g.r = C;
                g.born = hp.frame;
                gp = &add_cell(ck, std::move(g));
                gp->used = hp.frame;
                fills.push_back(FillCell{of_face(), gp, cx, cy, cz, cs});
                if (grass_serial) { fill_cell(fills.back()); count_cell(*gp); fills.pop_back(); }
            }
            const GrassTri &g = *gp;
            if (!grass_serial) {   // its blades thinned and culled later, on all cores
                draws.push_back(GrassDraw{&g, ck, idx, Rt0, Rt});
                return true;
            }
            return cull(GrassDraw{&g, ck, idx, Rt0, Rt}, grass_inst, flower_inst, grass_rej);
        };
        if (steep) {
            // 3D world cells (32 units): each cell's points within half a cell of the face,
            // brought onto it, kept where they fall inside it (a unit's grace past an edge,
            // measured along the face, so neighbours meet as on the flat)
            float lo[3], hi[3];
            for (int j = 0; j < 3; ++j) {
                lo[j] = std::max(std::min({W[0][j], W[1][j], W[2][j]}), cam[j] - Rt);
                hi[j] = std::min(std::max({W[0][j], W[1][j], W[2][j]}), cam[j] + Rt);
                if (lo[j] > hi[j]) goto next_grass_tri;
            }
            {
                const float e1[3] = {W[1][0] - W[0][0], W[1][1] - W[0][1], W[1][2] - W[0][2]};
                const float e2[3] = {W[2][0] - W[0][0], W[2][1] - W[0][1], W[2][2] - W[0][2]};
                const float d00 = e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2], d01 = e1[0] * e2[0] + e1[1] * e2[1] + e1[2] * e2[2];
                const float d11 = e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2], den = d00 * d11 - d01 * d01;
                if (std::fabs(den) < 1e-6f) continue;
                const float area2 = std::sqrt(den);   // twice the triangle's area
                float tol[3];
                for (int k = 0; k < 3; ++k) {
                    const float *a0 = W[(k + 1) % 3], *a1 = W[(k + 2) % 3];
                    tol[k] = -1.0f * std::hypot(a1[0] - a0[0], std::hypot(a1[1] - a0[1], a1[2] - a0[2])) / area2;
                }
                // for the cache, as on the flat: the plane, and each edge's line in it (its
                // inward normal along the face: the points are brought onto the face, and
                // m is across it, so m.p is the same for a point and where it lands)
                const uint64_t plane = plane_of(hp, keys[tr.tex] ^ 0x57ee9u, n, W);
                float em[3][4];
                uint64_t line[3];
                for (int k = 0; k < 3; ++k) {
                    const float *a0 = W[(k + 1) % 3], *a1 = W[(k + 2) % 3];
                    const float ed[3] = {a1[0] - a0[0], a1[1] - a0[1], a1[2] - a0[2]};
                    float m[3] = {n[1] * ed[2] - n[2] * ed[1], n[2] * ed[0] - n[0] * ed[2], n[0] * ed[1] - n[1] * ed[0]};
                    const float ml = std::max(std::hypot(m[0], std::hypot(m[1], m[2])), 1e-6f);
                    for (float &q : m) q /= ml;
                    if (m[0] * (W[k][0] - a0[0]) + m[1] * (W[k][1] - a0[1]) + m[2] * (W[k][2] - a0[2]) < 0) for (float &q : m) q = -q;
                    for (int j = 0; j < 3; ++j) em[k][j] = m[j];
                    em[k][3] = m[0] * a0[0] + m[1] * a0[1] + m[2] * a0[2];
                    line[k] = line_of(hp, plane, m, a0, a1);
                }
                // A cell the face does not come near holds no blade of it: of a slanting face's box of cells most are so,
                // thousands a picture, each looked up (and filled, point by point, to nothing, as it came into view).
                // (kGrassSlack: well past the unit's grace and what one line or plane may be off another it is taken for)
                const float half = C * 0.5f, across = half * (std::fabs(n[0]) + std::fabs(n[1]) + std::fabs(n[2])) + half + kGrassSlack;
                const float n_o = n[0] * W[0][0] + n[1] * W[0][1] + n[2] * W[0][2];
                float e_out[3];   // (each edge: the cell's middle this far inside it or more)
                for (int k = 0; k < 3; ++k) e_out[k] = em[k][3] - 1.0f - kGrassSlack - half * (std::fabs(em[k][0]) + std::fabs(em[k][1]) + std::fabs(em[k][2]));
                auto near_face = [&](const float *m) {
                    if (std::fabs(n[0] * m[0] + n[1] * m[1] + n[2] * m[2] - n_o) > across) return false;
                    for (int k = 0; k < 3; ++k)
                        if (em[k][0] * m[0] + em[k][1] * m[1] + em[k][2] * m[2] < e_out[k]) return false;
                    return true;
                };
                for (int cz = (int)ifloor(lo[2] / C); cz <= (int)ifloor(hi[2] / C); ++cz)
                for (int cy = (int)ifloor(lo[1] / C); cy <= (int)ifloor(hi[1] / C); ++cy)
                for (int cx = (int)ifloor(lo[0] / C); cx <= (int)ifloor(hi[0] / C); ++cx) {
                    const float centre[3] = {(cx + 0.5f) * C, (cy + 0.5f) * C, (cz + 0.5f) * C};
                    if (!near_face(centre)) continue;
                    if (std::hypot(centre[0] - cam[0], centre[2] - cam[2]) > Rt + C * 0.71f) continue;
                    const uint64_t cs = (keys[tr.tex] * 0x9E3779B97F4A7C15ull) ^ 0x5DEECE66Dull ^ ((uint64_t)(uint32_t)cx * 0xC2B2AE3D27D4EB4Full) ^
                                        ((uint64_t)(uint32_t)cy * 0x27D4EB2F165667C5ull) ^ ((uint64_t)(uint32_t)cz * 0x165667B19E3779F9ull);
                    uint64_t ck = cs ^ plane;   // and the lines of the edges that cross the cell
                    for (int k = 0; k < 3; ++k) {
                        float dmin = 1e30f;
                        for (int q = 0; q < 8; ++q)
                            dmin = std::min(dmin, em[k][0] * (cx + (q & 1)) * C + em[k][1] * (cy + (q >> 1 & 1)) * C + em[k][2] * (cz + (q >> 2)) * C);
                        if (dmin - em[k][3] < 1.0f) ck ^= line[k];
                    }
                    const size_t m0 = grass_misses;
                    if (!draw_cell(ck, centre, [&] { return face(tol, den, e1, e2, d00, d01, d11); }, cx, cy, cz, cs)) return;
                    grass_edge_misses += grass_misses - m0;   // (counted with the edges)
                }
            }
            continue;
        }
        {
        // by 32-unit world cells (x, z): every cell near the camera that the triangle
        // covers is filled at full density, however big the triangle (the castle
        // grounds are a few huge ones)
        const float x0 = std::max(std::min({W[0][0], W[1][0], W[2][0]}), cam[0] - Rt), x1 = std::min(std::max({W[0][0], W[1][0], W[2][0]}), cam[0] + Rt);
        const float z0 = std::max(std::min({W[0][2], W[1][2], W[2][2]}), cam[2] - Rt), z1 = std::min(std::max({W[0][2], W[1][2], W[2][2]}), cam[2] + Rt);
        if (x0 > x1 || z0 > z1) continue;
        // barycentric in x, z
        const float det = (W[1][2] - W[2][2]) * (W[0][0] - W[2][0]) + (W[2][0] - W[1][0]) * (W[0][2] - W[2][2]);
        if (std::fabs(det) < 1e-6f) continue;
        // A point a unit outside an edge still counts (each corner's barycentric a unit
        // across, by that edge's plan length). The corners come back from the camera's
        // fixed-point matrix up to about a unit off as the view moves, and two neighbours
        // cached on different frames disagreed on their shared edge: the points in the
        // sliver between them were in neither, a bare line down the join. Now both take
        // them -- the same blade twice (the seed is the cell's), not a gap.
        float tol[3];
        for (int k = 0; k < 3; ++k) {
            const float *a0 = W[(k + 1) % 3], *a1 = W[(k + 2) % 3];
            tol[k] = -1.0f * std::hypot(a1[0] - a0[0], a1[2] - a0[2]) / std::fabs(det);
        }
        // for the cache: the plane, and each edge's line in plan (grassPlane, grassLine)
        const uint64_t plane = plane_of(hp, keys[tr.tex], n, W);
        float en[3][3];   // each edge's inward normal x, z and offset
        uint64_t line[3];
        for (int k = 0; k < 3; ++k) {
            const float *a0 = W[(k + 1) % 3], *a1 = W[(k + 2) % 3];
            float nx = -(a1[2] - a0[2]), nz = a1[0] - a0[0];
            const float nl = std::max(std::hypot(nx, nz), 1e-6f);
            nx /= nl; nz /= nl;
            if (nx * (W[k][0] - a0[0]) + nz * (W[k][2] - a0[2]) < 0) { nx = -nx; nz = -nz; }
            en[k][0] = nx; en[k][1] = nz; en[k][2] = nx * a0[0] + nz * a0[2];
            const float m[3] = {nx, 0, nz};
            line[k] = line_of(hp, plane, m, a0, a1);
        }
        float e_out[3];
        for (int k = 0; k < 3; ++k) e_out[k] = en[k][2] - 1.0f - kGrassSlack - C * 0.5f * (std::fabs(en[k][0]) + std::fabs(en[k][1]));
        for (int cz = (int)ifloor(z0 / C); cz <= (int)ifloor(z1 / C); ++cz)
            for (int cx = (int)ifloor(x0 / C); cx <= (int)ifloor(x1 / C); ++cx) {
                {   // (a cell beside the triangle, in its box of cells only: no blade of it -- as on a steep face)
                    const float px = (cx + 0.5f) * C, pz = (cz + 0.5f) * C;
                    if (en[0][0] * px + en[0][1] * pz < e_out[0] || en[1][0] * px + en[1][1] * pz < e_out[1] || en[2][0] * px + en[2][1] * pz < e_out[2]) continue;
                }
                const float mx = (cx + 0.5f) * C - cam[0], mz = (cz + 0.5f) * C - cam[2];
                if (std::hypot(mx, mz) > Rt + C * 0.71f) continue;
                // The blades' seed is the world cell and the grass texture alone -- never
                // the triangle's corners, which come back from the camera a hair different
                // every frame the view moves (that reseeded the grass: it reshuffled as the
                // camera turned). Every triangle in the cell draws the same points and keeps
                // those inside it, so the grass stays put however the scene is cut up.
                const uint64_t cs = (keys[tr.tex] * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)(uint32_t)cx * 0xC2B2AE3D27D4EB4Full) ^
                                    ((uint64_t)(uint32_t)cz * 0x165667B19E3779F9ull);
                const float centre[3] = {(cx + 0.5f) * C, c[1], (cz + 0.5f) * C};
                // the cell's key: its seed, the plane, and the lines of the edges that cross
                // it (any corner less than a unit inside: the fill takes a unit past each)
                uint64_t ck = cs ^ plane;
                bool edge = false;
                for (int k = 0; k < 3; ++k) {
                    const float x0c = cx * C, z0c = cz * C;
                    const float dmin = std::min({en[k][0] * x0c + en[k][1] * z0c, en[k][0] * (x0c + C) + en[k][1] * z0c,
                                                 en[k][0] * x0c + en[k][1] * (z0c + C), en[k][0] * (x0c + C) + en[k][1] * (z0c + C)}) - en[k][2];
                    if (dmin < 1.0f) { ck ^= line[k]; edge = true; }
                }
                const size_t m0 = grass_misses;
                if (!draw_cell(ck, centre, [&] { return face(tol, det, nullptr, nullptr, 0, 0, 0); }, cx, 0, cz, cs)) return;
                if (edge) grass_edge_misses += grass_misses - m0;
            }
        }
    next_grass_tri:;
    }
    if (!fills.empty()) {   // the new cells, filled on all cores (a part each of every face's, a few at a time: some are far fuller than others)
        constexpr size_t kFew = 8;
        const size_t nf = fills.size();
        auto some = [&](size_t a) { for (size_t q = a * kFew, e = std::min(nf, q + kFew); q < e; ++q) fill_cell(fills[q]); };
        if (nf <= kFew || gk_trace) for (size_t a = 0; a * kFew < nf; ++a) some(a);   // (the trace's counts: in order)
        else plat::tasks().parallel_for((nf + kFew - 1) / kFew, some, plat::Priority::inherit);
        for (const FillCell &q : fills) count_cell(*q.g);
    }
    if (!draws.empty()) {   // the cells met, culled on all cores, joined in order
        constexpr size_t kChunks = 32;
        struct Part { std::vector<Blade> blades, flowers; int rej[4]; bool full; };
        static Part parts_of[4][kChunks];   // (each renderer's)
        auto &parts = parts_of[f.split_index & 3];
        const size_t nd = draws.size(), per = (nd + kChunks - 1) / kChunks;
        auto run = [&](size_t c) {
            Part &pt = parts[c];
            pt.blades.clear(); pt.flowers.clear();
            std::memset(pt.rej, 0, sizeof pt.rej);
            pt.full = false;
            for (size_t d = c * per, e = std::min(nd, d + per); d < e && !pt.full; ++d)
                pt.full = !cull(draws[d], pt.blades, pt.flowers, pt.rej);
        };
        plat::tasks().parallel_for(kChunks, [&](size_t c) { run(c); }, plat::Priority::inherit);
        size_t whole = 0, sum = 0, at[kChunks];   // (the parts that fit before the list is full)
        for (size_t c = 0; c < kChunks; ++c) {
            if (whole == c && sum + parts[c].blades.size() < kGrassCap) { at[c] = sum; sum += parts[c].blades.size(); ++whole; }
            if (whole < c) break;
            for (int k = 0; k < 4; ++k) grass_rej[k] += parts[c].rej[k];
        }
        grass_inst.resize(sum);
        plat::tasks().parallel_for(whole, [&](size_t c) {
            if (!parts[c].blades.empty()) std::memcpy(&grass_inst[at[c]], parts[c].blades.data(), parts[c].blades.size() * sizeof(Blade));
        }, plat::Priority::inherit);
        for (size_t c = 0; c < whole; ++c) flower_inst.insert(flower_inst.end(), parts[c].flowers.begin(), parts[c].flowers.end());
        if (whole < kChunks)
            for (const Blade &b : parts[whole].blades) {   // the list fills up in this part: as far as that
                grass_inst.push_back(b);
                if (b.flags & 1) flower_inst.push_back(b);
                if (grass_inst.size() >= kGrassCap) break;
            }
    }
    if (near_on) std::fprintf(stderr, "near cam %u: %.0f %.0f %.0f (game units), range %.0f..%.0f\n", hp.frame, cam[0] * 8, cam[1] * 8, cam[2] * 8, R0 * 8, R1 * 8);
    for (const auto &[i, nb] : near_blades) {
        const HiresTri &tr = t[i];
        float W[3][3];
        for (int k = 0; k < 3; ++k) {
            const float d[3] = {tr.ex[k] - v[9], tr.ey[k] - v[10], tr.ez[k] - v[11]};
            for (int r = 0; r < 3; ++r) W[k][r] = 8 * (d[0] * v[r * 3] + d[1] * v[r * 3 + 1] + d[2] * v[r * 3 + 2]);
        }
        std::fprintf(stderr, "near grass %u: tri %u tex %016llx mask %d teximage %08x uv %.1f,%.1f %.1f,%.1f %.1f,%.1f; %d blades; %.0f %.0f %.0f | %.0f %.0f %.0f | %.0f %.0f %.0f; colour %06x %06x %06x\n", hp.frame, i,
                     (unsigned long long)keys[tr.tex], (int)grass_masks.count(keys[tr.tex]), tr.teximage, tr.u[0], tr.v[0], tr.u[1], tr.v[1], tr.u[2], tr.v[2], nb,
                     W[0][0], W[0][1], W[0][2], W[1][0], W[1][1], W[1][2], W[2][0], W[2][1], W[2][2], tr.color[0] & 0xFFFFFFu, tr.color[1] & 0xFFFFFFu, tr.color[2] & 0xFFFFFFu);
    }
    if (gk_trace) std::fprintf(stderr, "grasskey %u: %016llx listed %d, in range %d, spots tried %d, masked out %d, grown %d (new cells only)\n", hp.frame,
                               (unsigned long long)gk_trace, gkc[0], gkc[1], gkc[2], gkc[3], gkc[4]);
}

}  // namespace scene

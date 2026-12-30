// Sound around corners and through openings (acoustics.h).
#include "core/audio/acoustics.h"

#include "platform/platform.h"   // plat::tasks (the worker's queue)

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <unordered_map>

namespace acoustics {
namespace {

// A hash grid of the triangles (cells 24 view units: ~2 m), rays stepped through it cell by cell.
struct Grid {
    static constexpr float kCell = 24.0f;
    std::vector<float> tris;
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
    std::vector<uint32_t> mark;   // (a triangle tested this ray already)
    uint32_t stamp = 0;
    static uint64_t key(int x, int y, int z) { return (uint64_t)(uint32_t)(x & 0x1FFFFF) << 42 | (uint64_t)(uint32_t)(y & 0x1FFFFF) << 21 | (uint32_t)(z & 0x1FFFFF); }
    void build(const std::vector<float> &t) {
        tris = t;
        cells.clear();
        const uint32_t n = (uint32_t)(tris.size() / 9);
        mark.assign(n, 0);
        for (uint32_t i = 0; i < n; ++i) {
            const float *v = &tris[i * 9];
            float lo[3], hi[3];
            for (int k = 0; k < 3; ++k) { lo[k] = std::min({v[k], v[3 + k], v[6 + k]}); hi[k] = std::max({v[k], v[3 + k], v[6 + k]}); }
            int c0[3], c1[3];
            for (int k = 0; k < 3; ++k) { c0[k] = (int)std::floor(lo[k] / kCell); c1[k] = (int)std::floor(hi[k] / kCell); }
            if ((int64_t)(c1[0] - c0[0] + 1) * (c1[1] - c0[1] + 1) * (c1[2] - c0[2] + 1) > 4096) continue;   // (a vast plane: the sky, a sea)
            for (int x = c0[0]; x <= c1[0]; ++x)
                for (int y = c0[1]; y <= c1[1]; ++y)
                    for (int z = c0[2]; z <= c1[2]; ++z) cells[key(x, y, z)].push_back(i);
        }
    }
    // segment a -> b blocked? An end that is the camera or the sound is let off a little (the sound's own
    // floor, a wall the camera grazes); a bend point is not (one on a wall's face must not pass through it)
    bool blocked(const float a[3], const float b[3], bool spare_a = true, bool spare_b = true) {
        if (tris.empty()) return false;
        ++stamp;
        float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len < 1e-3f) return false;
        const float t0 = spare_a ? std::min(0.45f, 3.0f / len) : -0.5f / len, t1 = spare_b ? 1.0f - std::min(0.45f, 3.0f / len) : 1.0f + 0.5f / len;
        // the cells along it (Amanatides & Woo)
        int c[3], step[3];
        float tmax[3], tdelta[3];
        for (int k = 0; k < 3; ++k) {
            const float p = a[k] + d[k] * t0;
            c[k] = (int)std::floor(p / kCell);
            step[k] = d[k] > 0 ? 1 : d[k] < 0 ? -1 : 0;
            const float next = (c[k] + (step[k] > 0 ? 1 : 0)) * kCell;
            tmax[k] = step[k] ? (next - a[k]) / d[k] : 1e30f;
            tdelta[k] = step[k] ? kCell / std::fabs(d[k]) : 1e30f;
        }
        for (int guard = 0; guard < 4096; ++guard) {
            auto it = cells.find(key(c[0], c[1], c[2]));
            if (it != cells.end())
                for (uint32_t ti : it->second) {
                    if (mark[ti] == stamp) continue;
                    mark[ti] = stamp;
                    if (hit(&tris[ti * 9], a, d, t0, t1)) return true;
                }
            const int k = tmax[0] < tmax[1] ? (tmax[0] < tmax[2] ? 0 : 2) : (tmax[1] < tmax[2] ? 1 : 2);
            if (tmax[k] > t1) break;
            c[k] += step[k];
            tmax[k] += tdelta[k];
        }
        return false;
    }
    static bool hit(const float *v, const float o[3], const float d[3], float t0, float t1) {   // Moller-Trumbore
        const float e1[3] = {v[3] - v[0], v[4] - v[1], v[5] - v[2]}, e2[3] = {v[6] - v[0], v[7] - v[1], v[8] - v[2]};
        const float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
        const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
        if (std::fabs(det) < 1e-8f) return false;
        const float inv = 1.0f / det;
        const float s[3] = {o[0] - v[0], o[1] - v[1], o[2] - v[2]};
        const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;
        if (u < 0 || u > 1) return false;
        const float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
        const float w = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
        if (w < 0 || u + w > 1) return false;
        const float t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
        return t > t0 && t < t1;
    }
};

// The worker's state is never torn down: the process's exit runs the globals' destructors while the worker may
// still be on a job (a test's exit aborted in ~Grid, the worker freeing at the same moment, 15 Dec -- most likely
// a first request from the sound thread while the exit was already under way, so shutdown was never run), so
// these live on the heap and are left for the system to reclaim
std::mutex &g_mu = *new std::mutex;                  // the geometry waiting, the requests, the answers
std::shared_ptr<const std::vector<float>> &g_pending = *new std::shared_ptr<const std::vector<float>>;
std::vector<Request> &g_requests = *new std::vector<Request>;
Path g_paths[22];
uint64_t g_stamp;
std::atomic<bool> g_busy{false};
Grid &g_grid = *new Grid;                            // (the worker's own)
Path g_best[22];                                     // (the worker's: each sound's best so far, kept and re-checked)
float g_best_src[22][3];
int g_search_at[22];                                 // (where each sound's search had got to)
float g_step[22];                                    // (each sound's refining step)
std::unique_ptr<plat::Queue> &g_q = *new std::unique_ptr<plat::Queue>;
bool g_stopped = false;                              // (under g_mu: shutdown has run, nothing more is posted)

// one bend: points about the camera and about the sound -- level, 16 ways round, 2 to 16 m out, at the
// height and a metre and a half above -- the shortest way that both ends see
constexpr int kAz = 16, kDist = 5, kUp = 2, kCands = 2 * kAz * kDist * kUp;
void candidate(int i, const float cam[3], const float src[3], float out[3]) {
    static const float dists[kDist] = {25, 50, 88, 138, 200};   // view units (x 0.08: metres)
    const int around = i / (kAz * kDist * kUp), r = i % (kAz * kDist * kUp);
    const int az = r % kAz, di = (r / kAz) % kDist, up = r / (kAz * kDist);
    const float *c = around ? src : cam;
    const float a = az * 6.2831853f / kAz;
    out[0] = c[0] + std::sin(a) * dists[di];
    out[1] = c[1] + up * 19.0f;
    out[2] = c[2] + std::cos(a) * dists[di];
}
float dist3(const float a[3], const float b[3]) { const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); }

void work() {
    std::shared_ptr<const std::vector<float>> geo;
    std::vector<Request> req;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        geo.swap(g_pending);
        req = g_requests;
    }
    if (geo) g_grid.build(*geo);
    for (const Request &r : req) {
        if (r.id < 0 || r.id >= 22) continue;
        Path &best = g_best[r.id];
        // only where these surfaces see the wall too: the game's own line test is what says blocked, and
        // a wall in a room not being drawn (or past the surfaces' reach) is not here -- then there is no
        // knowing a way round, and the sound stays muffled through the wall
        if (!g_grid.blocked(r.cam, r.src)) {
            best = Path();
            std::lock_guard<std::mutex> lock(g_mu);
            g_paths[r.id] = best;
            g_paths[r.id].stamp = ++g_stamp;
            continue;
        }
        // a sound moved far since its best was found: start over
        if (best.found && dist3(g_best_src[r.id], r.src) > 40) best = Path();
        // the best so far still open from both ends?
        if (best.found && (g_grid.blocked(r.cam, best.bend, true, false) || g_grid.blocked(best.bend, r.src, false, true))) best = Path();
        if (best.found) best.length = dist3(r.cam, best.bend) + dist3(best.bend, r.src);
        // and a share of the search (all of it over a few frames)
        const float direct = dist3(r.cam, r.src);
        for (int n = 0; n < kCands / 4; ++n) {
            const int i = g_search_at[r.id]++ % kCands;
            float p[3];
            candidate(i, r.cam, r.src, p);
            const float len = dist3(r.cam, p) + dist3(p, r.src);
            if (len > direct * 3 + 125 || (best.found && len >= best.length)) continue;
            if (g_grid.blocked(r.cam, p, true, false) || g_grid.blocked(p, r.src, false, true)) continue;
            best.found = true;
            for (int k = 0; k < 3; ++k) best.bend[k] = p[k];
            best.length = len;
            g_step[r.id] = 16;
        }
        // and drawn in toward the shortest: the bend point nudged a step at a time while both halves stay
        // open and the way shortens, the step halving when none does (into the doorway, round the corner)
        if (best.found) {
            float &st = g_step[r.id];
            if (st < 1) st = 16;
            for (int it = 0; it < 24 && st >= 1; ++it) {
                bool better = false;
                static const int dirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
                for (const auto &dd : dirs) {
                    const float p[3] = {best.bend[0] + dd[0] * st, best.bend[1] + dd[1] * st, best.bend[2] + dd[2] * st};
                    const float len = dist3(r.cam, p) + dist3(p, r.src);
                    if (len >= best.length - 0.01f) continue;
                    if (g_grid.blocked(r.cam, p, true, false) || g_grid.blocked(p, r.src, false, true)) continue;
                    for (int k = 0; k < 3; ++k) best.bend[k] = p[k];
                    best.length = len;
                    better = true;
                    break;
                }
                if (!better) st *= 0.5f;
            }
        } else {
            g_step[r.id] = 16;
        }
        if (best.found) {   // the bend's angle: how far the way turns at the opening
            const float u[3] = {best.bend[0] - r.cam[0], best.bend[1] - r.cam[1], best.bend[2] - r.cam[2]};
            const float v[3] = {r.src[0] - best.bend[0], r.src[1] - best.bend[1], r.src[2] - best.bend[2]};
            const float lu = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]), lv = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            best.angle = lu > 1e-3f && lv > 1e-3f ? std::acos(std::clamp((u[0] * v[0] + u[1] * v[1] + u[2] * v[2]) / (lu * lv), -1.0f, 1.0f)) : 0;
            for (int k = 0; k < 3; ++k) g_best_src[r.id][k] = r.src[k];
        }
        std::lock_guard<std::mutex> lock(g_mu);
        g_paths[r.id] = best;
        g_paths[r.id].stamp = ++g_stamp;
    }
    g_busy = false;
}

}  // namespace

void set_geometry(std::shared_ptr<const std::vector<float>> tris) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_pending = std::move(tris);
}

void request(const Request *r, int n) {
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_stopped) return;
        g_requests.assign(r, r + n);
    }
    if (g_busy.exchange(true)) return;   // (the worker still on the last: it takes the newest next)
    static const bool sync = std::getenv("SM64DS_ACOUSTICS_SYNC") != nullptr;   // (test runs: here, so each run hears the same)
    if (sync) { work(); return; }
    // the post under the lock shutdown stops it with: a post lands before the stop (and shutdown waits for
    // it) or not at all
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_stopped) { g_busy = false; return; }
    if (!g_q) {
        g_q = plat::tasks().serial("sm64ds.acoustics", plat::Priority::utility);
        std::atexit(shutdown);   // (registered after this file's globals were made: run before they are torn down)
    }
    g_q->post([] { work(); });
}

void shutdown() {
    plat::Queue *q;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_stopped = true;
        q = g_q.get();
    }
    if (q) q->wait();   // (outside g_mu: work() takes it)
}

bool path(int id, Path &out) {
    if (id < 0 || id >= 22) return false;
    std::lock_guard<std::mutex> lock(g_mu);
    out = g_paths[id];
    return out.found;
}

}  // namespace acoustics

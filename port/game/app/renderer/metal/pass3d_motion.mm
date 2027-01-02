// What post-processing is told of what moves (pass3d.h): each by game time against the picture before, so what is kept
// between pictures (_moves) is each renderer's own.
#include "renderer/metal/pass3d.h"

namespace {
// The world into the drawn camera's eye space (its view is eye -> world: turned round)
struct ToEye {
    const float *m;
    double inv[9];
    bool ok = false;   // (a view that cannot be turned round: nothing to draw by)
    explicit ToEye(const float *view) : m(view) {
        const double a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], hh = m[7], i = m[8];
        const double det = a * (e * i - f * hh) - b * (d * i - f * g) + c * (d * hh - e * g);
        if (std::fabs(det) <= 1e-12) return;
        ok = true;
        const double r[9] = {(e * i - f * hh) / det, (c * hh - b * i) / det, (b * f - c * e) / det,
                             (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
                             (d * hh - e * g) / det, (b * g - a * hh) / det, (a * e - b * d) / det};
        std::memcpy(inv, r, sizeof inv);
    }
    // a point (w 1) or a way (w 0)
    void operator()(const float *wp, float w, float *ev) const {
        for (int k = 0; k < 3; ++k) ev[k] = (float)(inv[k * 3] * wp[0] + inv[k * 3 + 1] * wp[1] + inv[k * 3 + 2] * wp[2]) + m[9 + k] * w;
    }
};
// A point (eye xyz, w 1) or a way (w 0) onto the picture: pixels, false behind the camera
struct OntoPicture {
    const PostInput &in;
    float pw, ph;
    bool operator()(const float *ev, float w, float &x, float &y) const {
        float cl[4];
        for (int c2 = 0; c2 < 4; ++c2) cl[c2] = in.proj[c2] * ev[0] + in.proj[4 + c2] * ev[1] + in.proj[8 + c2] * ev[2] + in.proj[12 + c2] * w;
        if (cl[3] < 1e-3f) return false;
        x = (cl[0] / cl[3] * in.xscale * 0.5f + 0.5f) * pw;
        y = (0.5f - cl[1] / cl[3] * 0.5f) * ph;
        return true;
    }
};
}  // namespace

@implementation GameRenderer (Pass3DMotion)

// a cut: a new place, or the camera jumped (its place in the world, or a big turn, in one refresh)
- (void)takeCut:(PostInput &)in {
    uint32_t &last_sub = _moves.cut_sub;
    float (&last_v)[12] = _moves.cut_view;
    auto cam = [](const float *v, int r) { return -(v[r * 3] * v[9] + v[r * 3 + 1] * v[10] + v[r * 3 + 2] * v[11]); };   // world = M (0 - t)
    float moved = 0, turned = 0;
    for (int r = 0; r < 3; ++r) moved = std::max(moved, std::fabs(cam(_fx_view, r) - cam(last_v, r)));
    for (int k = 0; k < 9; ++k) turned = std::max(turned, std::fabs(_fx_view[k] - last_v[k]));
    in.cut = _hp.sublevel != last_sub || moved > 25.0f || turned > 0.35f;
    last_sub = _hp.sublevel;
    std::memcpy(last_v, _fx_view, sizeof last_v);
}

// the ground pounds' (and cannon landings') shockwaves (wave_kernel): each landing into eye
// space, its age by the refresh's own time, its place on the picture
- (void)takeWaves:(PostInput &)in {
    if (_hg.waves.empty()) return;
    const ToEye eye(_fx_view);
    if (!eye.ok) return;
    const double *inv = eye.inv;
    // world = M (eye - t): eye = M^-1 world + t; world up -> eye: M^-1 (0, 1, 0)
    const float upl = (float)std::sqrt(inv[1] * inv[1] + inv[4] * inv[4] + inv[7] * inv[7]);
    for (int k = 0; k < 3; ++k) in.up[k] = (float)inv[k * 3 + 1] / upl;
    const OntoPicture onto{in, (float)_t3.width, (float)_t3.height};
    for (size_t j = 0; j + 4 <= _hg.waves.size() && in.wave_n < 4; j += 4) {
        const float age = (float)((_hp.frame - _hg.waves[j + 3]) / DS_HZ - _fx_sub);
        if (age < 0 || age > 0.6f) continue;
        float ev[3], x = 0, y = 0;
        eye(&_hg.waves[j], 1, ev);
        if (!onto(ev, 1, x, y)) continue;   // (behind the camera)
        float *o = in.waves[in.wave_n++];
        o[0] = ev[0]; o[1] = ev[1]; o[2] = ev[2]; o[3] = age;
        o[4] = x;
        o[5] = y;
        if (static const bool tr = std::getenv("SM64DS_WAVE_TRACE") != nullptr; tr)
            std::fprintf(stderr, "wave %u: at %.1f %.1f %.1f, age %.3f, on the picture %.0f %.0f\n", _hp.frame, ev[0], ev[1], ev[2], age, o[4], o[5]);
    }
}

// motion blur for fast moments (mblur_kernel): how fast player one goes, by game
// time -- from well past a run (a slide, a long fall, a cannon's flight) -- eased in quickly and out more slowly
- (void)takeMotionBlur:(PostInput &)in {
    if (!g_set.motion_blur || !_hp.play) return;
    float &last_t = _moves.fast_t, &k = _moves.fast, (&lp)[3] = _moves.fast_at;
    const float t = _hp.hud_time, dt = t - last_t;
    const float *pp = _hp.players[0];
    float target = 0, v = 0;
    if (last_t >= 0 && pp[3] > 0.5f && dt > 1e-4f && dt < 0.5f) {
        v = std::hypot(pp[0] - lp[0], std::hypot(pp[1] - lp[1], pp[2] - lp[2])) / dt;
        const float x = std::clamp((v - 170.0f) / 160.0f, 0.0f, 1.0f);
        target = v < 2500.0f ? x * x * (3 - 2 * x) : 0.0f;   // (faster than that: put somewhere, not moving)
    }
    if (dt > 1e-4f && dt < 0.5f) k += (target - k) * (1.0f - std::exp(-dt / (target > k ? 0.1f : 0.3f)));
    else if (dt != 0) k = 0;   // (dt 0: an in-between picture -- as it was)
    if (dt != 0) { last_t = t; for (int i = 0; i < 3; ++i) lp[i] = pp[i]; }
    in.mblur_track = true;
    in.mblur = k > 0.01f ? k * (0.5f / 60.0f) / std::max(dt, 1.0f / 120.0f) : 0.0f;   // (a 120th of a second's shutter: subtle)
    if (static const bool tr = std::getenv("SM64DS_MBLUR_TRACE") != nullptr; tr)
        std::fprintf(stderr, "mblur %u: speed %.0f, fast %.2f, scale %.2f\n", _hp.frame, v, k, in.mblur);
}

// a cannon flight (flight_kernel): where he heads on
// the picture, how strongly, his trail (each flying player's path: segments on the picture, behind what is nearer)
- (void)takeFlight:(PostInput &)in {
    const bool shows = scene::flight_update(_flight, _hp, g_set.cannon_fx != 0);
    if (!_split_index) g_amb.rush = _flight.k * std::clamp(_flight.speed / 700.0f, 0.4f, 1.0f);   // (the wind's rush: player one's)
    if (!shows) return;
    const ToEye eye(_fx_view);
    if (!eye.ok) return;
    const float pw = (float)_t3.width, ph = (float)_t3.height;
    const OntoPicture onto{in, pw, ph};
    if (_flight.k > 0) {
        float hv[3], px = 0, py = 0;
        eye(_flight.heading, 0, hv);
        if (!onto(hv, 0, px, py)) {   // (heading at the camera: out from him instead)
            float pv[3];
            eye(_hp.players[0], 1, pv);
            if (!onto(pv, 1, px, py)) { px = pw * 0.5f; py = ph * 0.5f; }
        }
        in.flight[0] = std::clamp(px, -pw, 2 * pw);
        in.flight[1] = std::clamp(py, -ph, 2 * ph);
        in.flight[2] = _flight.k;
    }
    in.flight[3] = (float)std::fmod(_hp.hud_time - _fx_sub, 1000.0);
    in.flight[4] = _flight.flash;
    const float now = _hp.hud_time - _fx_sub, focal = in.proj[5] * 0.5f * ph;
    int n = 0;
    for (const auto &tr : _flight.trail)
        for (size_t j = 1; j < tr.size() && n < 16; ++j) {
            float r[2][4], al[2];
            bool ok = true;
            for (int s = 0; s < 2; ++s) {
                const scene::FlightPt &q = tr[j - 1 + s];
                float ev[3];
                eye(q.p, 1, ev);
                const float dist = std::sqrt(ev[0] * ev[0] + ev[1] * ev[1] + ev[2] * ev[2]);
                ok = ok && dist > 4.0f && onto(ev, 1, r[s][0], r[s][1]);
                r[s][2] = dist;
                r[s][3] = std::clamp(1.4f * focal / std::max(dist, 1.0f), 0.75f, ph * 0.03f);   // (1.4 view units across)
                const float age = now - q.t, x = std::clamp(1.0f - age / scene::kFlightTrail, 0.0f, 1.0f);
                const float u = std::clamp((age - 0.08f) / 0.17f, 0.0f, 1.0f);
                const float nd = std::clamp((dist - 30.0f) / 40.0f, 0.0f, 1.0f);   // (none close by the camera: it follows his path)
                al[s] = x * x * u * u * (3 - 2 * u) * nd * nd;   // (its newest stretch, by him, left out)
            }
            if (!ok || (al[0] < 0.01f && al[1] < 0.01f)) continue;
            std::memcpy(in.trail[n * 3], r[0], sizeof r[0]);
            std::memcpy(in.trail[n * 3 + 1], r[1], sizeof r[1]);
            in.trail[n * 3 + 2][0] = al[0];
            in.trail[n * 3 + 2][1] = al[1];
            ++n;
        }
    in.flight[6] = (float)n;
}

// eye adaptation (adapt_kernel): by game time; a new place starts adapted (no catching up)
- (void)takeAdaptation:(PostInput &)in {
    if (!g_set.eye_adapt) return;
    float &last_t = _moves.eye_t, &flip_t = _moves.eye_flip;
    uint32_t &last_sub = _moves.eye_sub, &last_3d = _moves.eye_3d;
    const float t = _hp.hud_time, dt = t - last_t;
    // (the two-screen 3D games: each picture the other screen's -- while they alternate, and half a second after,
    //  started again each picture, so none shows)
    if (last_3d != ~0u && _hp.three_d != last_3d) flip_t = t;
    last_3d = _hp.three_d;
    const bool flipped = flip_t >= 0 && t >= flip_t && t - flip_t < 0.5f;
    in.adapt[0] = 0.5f;
    in.adapt[1] = std::clamp(dt, 0.0f, 0.25f);
    in.adapt[2] = last_t < 0 || dt < 0 || dt > 0.5f || _hp.sublevel != last_sub || flipped ? 1.0f : 0.0f;
    last_t = t;
    last_sub = _hp.sublevel;
}

@end

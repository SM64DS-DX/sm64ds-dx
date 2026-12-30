// DS-exact's camera lead (lead.h).
#include "core/scene/lead.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include "core/game/step.h"

namespace scene {

namespace {
// DS-exact's camera lead (leadCamera): a triangle's corner in the eye, projected as the DS does (the
// scene's projection, the triangle's viewport) -- as interpolate's put_v -- and a triangle cut at the
// near plane as the DS's clipper does (interpolate's clip_into)
struct LeadV { float e[3], n[3], u, v; uint32_t c; };
void lead_put(HiresTri &t, int k, const LeadV &h, const float *Pj) {
    float c[4];
    for (int r = 0; r < 4; ++r) c[r] = Pj[r] * h.e[0] + Pj[4 + r] * h.e[1] + Pj[8 + r] * h.e[2] + Pj[12 + r];
    const float vx = (float)(t.vp & 0xFF), vy = (float)((t.vp >> 8) & 0xFF), vw = (float)(((t.vp >> 16) & 0xFF) + 1), vh = (float)(((t.vp >> 24) & 0xFF) + 1);
    const float iw = std::fabs(c[3]) > 1e-6f ? 1.0f / c[3] : 0.0f;
    t.x[k] = (c[0] * iw + 1.0f) * 0.5f * vw + vx;
    t.y[k] = (1.0f - (c[1] * iw + 1.0f) * 0.5f) * vh + vy;
    t.z[k] = (c[2] * iw + 1.0f) * 0.5f;
    t.w[k] = c[3];
    t.ex[k] = h.e[0]; t.ey[k] = h.e[1]; t.ez[k] = h.e[2];
    t.nx[k] = h.n[0]; t.ny[k] = h.n[1]; t.nz[k] = h.n[2];
    t.u[k] = h.u; t.v[k] = h.v; t.color[k] = h.c;
}
uint32_t lead_lerp_c(uint32_t c0, uint32_t c1, float f) {
    uint32_t o = 0;
    for (int sh = 0; sh < 32; sh += 8) o |= (uint32_t)(((c0 >> sh) & 0xFF) + ((float)((c1 >> sh) & 0xFF) - (float)((c0 >> sh) & 0xFF)) * f + 0.5f) << sh;
    return o;
}

void lead_clip(const HiresTri &tmpl, const LeadV hv[3], const float *Pj, std::vector<HiresTri> &out) {
    float d[3], cw[3][4];
    int inside = 0;
    for (int k = 0; k < 3; ++k) {
        for (int r = 0; r < 4; ++r) cw[k][r] = Pj[r] * hv[k].e[0] + Pj[4 + r] * hv[k].e[1] + Pj[8 + r] * hv[k].e[2] + Pj[12 + r];
        d[k] = cw[k][2] + cw[k][3];
        inside += d[k] >= 0;
    }
    if (inside == 0) return;
    LeadV poly[4];
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        if (d[i] >= 0) poly[n++] = hv[i];
        if ((d[i] >= 0) != (d[j] >= 0)) {   // (reckoned from the edge's inside corner: ntr gx.cpp's emit_tri)
            const int a = d[i] >= 0 ? i : j, b = d[i] >= 0 ? j : i;
            const float f = d[a] / (d[a] - d[b]);
            if (cw[a][3] + (cw[b][3] - cw[a][3]) * f <= 1e-6f) continue;
            LeadV o;
            for (int r = 0; r < 3; ++r) { o.e[r] = hv[a].e[r] + (hv[b].e[r] - hv[a].e[r]) * f; o.n[r] = hv[a].n[r] + (hv[b].n[r] - hv[a].n[r]) * f; }
            o.u = hv[a].u + (hv[b].u - hv[a].u) * f; o.v = hv[a].v + (hv[b].v - hv[a].v) * f;
            o.c = lead_lerp_c(hv[a].c, hv[b].c, f);
            poly[n++] = o;
        }
    }
    for (int k = 1; k + 1 < n; ++k) {
        HiresTri t = tmpl;
        lead_put(t, 0, poly[0], Pj); lead_put(t, 1, poly[k], Pj); lead_put(t, 2, poly[k + 1], Pj);
        t.part = inside == 3 ? 0 : (uint32_t)k;
        out.push_back(t);
    }
}
// drawn through the scene's projection (its corners projected again land where the game drew them), as
// interpolate's own_proj -- not a menu's or the letter scene's models, which have projections of their own
bool lead_own_proj(const HiresTri &t, const float *Pj) {
    for (int k = 0; k < 3; ++k) {
        if (t.w[k] < 0.5f) continue;   // (a near-plane corner: too sensitive to judge by)
        LeadV h{{t.ex[k], t.ey[k], t.ez[k]}, {0, 0, 0}, 0, 0, 0};
        HiresTri q = t;
        lead_put(q, k, h, Pj);
        if (std::fabs(q.x[k] - t.x[k]) > 1.0f || std::fabs(q.y[k] - t.y[k]) > 1.0f || std::fabs(q.w[k] - t.w[k]) > 0.01f * std::max(1.0f, t.w[k])) return false;
    }
    return true;
}
}  // namespace

void Lead::apply(const HiresPresent *hp, HiresPresent &shown, float *fx_view, bool step_ok, Interp &interp, const HiresTri *snap_cut, bool fresh,
                 int k, int n, bool mixed, const HiresTri **tp, uint32_t *countp) {
    static const bool off = std::getenv("SM64DS_LEAD_OFF") != nullptr, dbg = std::getenv("SM64DS_LEAD_DBG") != nullptr;
    const int sy = g_lead_cam_x > 0 ? 1 : g_lead_cam_x < 0 ? -1 : 0, sp = g_lead_cam_y > 0 ? 1 : g_lead_cam_y < 0 ? -1 : 0;
    if (sy != lead_dir_y) { lead_dir_y = sy; lead_push_y = 0; }   // (pushed, let go or turned round: no step has seen it yet)
    if (sp != lead_dir_p) { lead_dir_p = sp; lead_push_p = 0; }
    if (fresh) {   // a DS step: what it took
        lead_L[0] = lead_L[1]; lead_L[1] = hp->cam_turn;
        lead_P[0] = lead_P[1]; lead_P[1] = hp->cam_pitch;
        std::memcpy(lead_at[0], lead_at[1], sizeof lead_at[0]);
        for (int i = 0; i < 3; ++i) lead_at[1][i] = hp->cam_at[i];
        if (sy) ++lead_push_y;   // (the step saw the stick: game_cam came first)
        if (sp) ++lead_push_p;
    }
    // in play, two steps' pictures drawn part-way (or the newest as it is), the camera's look-at known
    // (and only where the stick turns the game's camera: not a cannon's aim -- the picture turned a step's worth there
    //  and eased back, the scope's ring with it, the world showing round it)
    const bool live = !off && hp->play && hp->cam_stick && !hp->cutscene && !hp->menu_input && !hp->in_painting && hp->cam_at[3] > 0 && step_ok &&
                      (mixed || k >= n);
    if (!live) { lead_yaw = lead_pitch = lead_last_y = lead_last_p = 0; lead_have = false; return; }
    const double fi = k >= n ? 1.0 : (double)k / n;
    const int32_t dl = (int32_t)(lead_L[1] - lead_L[0]);
    const double Ty = (double)lead_L[0] + dl * fi, Tp = lead_P[0] + (double)(lead_P[1] - lead_P[0]) * fi;
    const double dTy = lead_have ? Ty - lead_Ty : 0.0, dTp = lead_have ? Tp - lead_Tp : 0.0;
    lead_Ty = Ty; lead_Tp = Tp; lead_have = true;
    // the stick's turn this refresh, as the game's camera takes it a step (sm64ds_cam_rate, sm64ds_cam_pitch)
    double ry = 0;
    if (g_lead_cam_x) {
        const long long a = std::llabs((long long)g_lead_cam_x), t2 = a * a / 4096;
        const int r = std::max(0x20, (int)(t2 * g_lead_cam_max / 4096));
        ry = (double)(sy * r) / n;
    }
    const double ty = g_lead_cam_y / 4096.0, rp = ty * std::fabs(ty) * 0.024 * (g_lead_cam_max / (double)0x2c0) / n;
    const bool hy = lead_push_y == 0 || dl * sy > 0, hpch = lead_push_p == 0 || (lead_P[1] - lead_P[0]) * sp > 0;
    // Let go (or not taken): the picture turns on with the steps only as far as it had not gone (they took a
    // refresh's turn more than it: it follows them on); past where they end (it took the more), it eases back.
    const double decay = std::pow(0.5, 2.0 / n);   // (half a refresh at 60: gone in a few)
    auto advance = [&](double &O, double &last, double r, bool honoured, double dT, double tiny) {
        if (r != 0 && honoured) { O = std::clamp(O + r - dT, -std::fabs(r) * n, std::fabs(r) * n); last = r; }
        else {
            O -= dT;
            if (last != 0 && O * last < 0) O = 0;
            if (dT == 0) O *= decay;
        }
        if (std::fabs(O) < tiny) { O = 0; if (r == 0) last = 0; }
    };
    advance(lead_yaw, lead_last_y, ry, hy, dTy, 1.0);
    advance(lead_pitch, lead_last_p, rp, hpch, dTp, 1e-4);
    // (the trace: the drawn view's heading and elevation, degrees -- the eye's forward in the world)
    auto heading = [](const float *M, double &h, double &e) {
        const double f[3] = {-M[2], -M[5], -M[8]};
        h = std::atan2(f[0], f[2]) * 57.29578; e = std::atan2(f[1], std::sqrt(f[0] * f[0] + f[2] * f[2])) * 57.29578;
    };
    double h0 = 0, e0 = 0;
    if (dbg) heading(fx_view, h0, e0);
    if (dbg && lead_yaw == 0 && lead_pitch == 0)
        std::fprintf(stderr, "lead f%u k %d/%d fresh %d stick %d,%d L %d P %.4f yaw 0 pitch 0 view %.2f %.2f%s\n", hp->frame, k, n, fresh,
                     g_lead_cam_x, g_lead_cam_y, (int)lead_L[1], lead_P[1], h0, e0, mixed ? "" : " (as is)");
    if (static const double force = std::getenv("SM64DS_LEAD_FORCE") ? std::atof(std::getenv("SM64DS_LEAD_FORCE")) : 0.0; force != 0) {   // debugging: a lead turn (DS angle units) and tilt (radians / 1000), every refresh
        lead_yaw = force; lead_pitch = force / 1000.0;
    }
    if (lead_yaw == 0 && lead_pitch == 0) return;
    // the turn: about the look-at (drawn part-way, as the steps are), round the world's up, then the tilt
    // round the view's sideways axis. (The stick's right turns the camera's yaw down -- sm64ds_cam_turn_step
    // -- the view right; up lowers the camera about the look-at, the view up.)
    static const double kYaw = std::getenv("SM64DS_LEAD_SY") ? std::atof(std::getenv("SM64DS_LEAD_SY")) : 1.0;
    static const double kPitch = std::getenv("SM64DS_LEAD_SP") ? std::atof(std::getenv("SM64DS_LEAD_SP")) : -1.0;
    const float *V = fx_view;
    double at[3], q[3], up[3] = {V[3], V[4], V[5]};
    for (int i = 0; i < 3; ++i) at[i] = lead_at[0][i] + (lead_at[1][i] - lead_at[0][i]) * fi;
    for (int j = 0; j < 3; ++j) q[j] = V[9 + j] + at[0] * V[j] + at[1] * V[3 + j] + at[2] * V[6 + j];
    {
        const double l = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
        if (l < 1e-6) return;
        for (double &c : up) c /= l;
    }
    double R[3][3];
    {
        const double a = lead_yaw * kYaw * (6.283185307179586 / 65536.0), c = std::cos(a), s = std::sin(a), C = 1 - c;
        const double x = up[0], y = up[1], z = up[2];
        const double Ry[3][3] = {{c + x * x * C, x * y * C - z * s, x * z * C + y * s},
                                 {y * x * C + z * s, c + y * y * C, y * z * C - x * s},
                                 {z * x * C - y * s, z * y * C + x * s, c + z * z * C}};
        const double b = lead_pitch * kPitch, cb = std::cos(b), sb = std::sin(b);
        const double Rp[3][3] = {{1, 0, 0}, {0, cb, -sb}, {0, sb, cb}};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) R[i][j] = Rp[i][0] * Ry[0][j] + Rp[i][1] * Ry[1][j] + Rp[i][2] * Ry[2][j];
    }
    auto turn_p = [&](float &x, float &y, float &z) {
        const double d[3] = {x - q[0], y - q[1], z - q[2]};
        x = (float)(q[0] + R[0][0] * d[0] + R[0][1] * d[1] + R[0][2] * d[2]);
        y = (float)(q[1] + R[1][0] * d[0] + R[1][1] * d[1] + R[1][2] * d[2]);
        z = (float)(q[2] + R[2][0] * d[0] + R[2][1] * d[1] + R[2][2] * d[2]);
    };
    auto turn_v = [&](float &x, float &y, float &z) {
        const double d[3] = {x, y, z};
        x = (float)(R[0][0] * d[0] + R[0][1] * d[1] + R[0][2] * d[2]);
        y = (float)(R[1][0] * d[0] + R[1][1] * d[1] + R[1][2] * d[2]);
        z = (float)(R[2][0] * d[0] + R[2][1] * d[1] + R[2][2] * d[2]);
    };
    const float *Pj = shown.proj;
    auto corners = [&](const HiresTri &tr, LeadV hv[3]) {   // its corners turned
        for (int k2 = 0; k2 < 3; ++k2) {
            LeadV &h = hv[k2];
            h.e[0] = tr.ex[k2]; h.e[1] = tr.ey[k2]; h.e[2] = tr.ez[k2];
            h.n[0] = tr.nx[k2]; h.n[1] = tr.ny[k2]; h.n[2] = tr.nz[k2];
            turn_p(h.e[0], h.e[1], h.e[2]);
            turn_v(h.n[0], h.n[1], h.n[2]);
            h.u = tr.u[k2]; h.v = tr.v[k2]; h.c = tr.color[k2];
        }
    };
    // the whole triangles the near plane cut, in the drawn picture's eye: their pieces are cut again
    // from them where the turned near plane falls (an in-between's as interpolate blended them)
    const bool cut_mixed = mixed && interp.cut_mix_ok;
    const HiresTri *cut = cut_mixed ? interp.cut_mix.data() : snap_cut;
    const size_t cut_n = cut_mixed ? interp.cut_mix.size() : hp->cut_count;
    std::unordered_map<uint32_t, size_t> whole_of;
    for (size_t i = 0; i < cut_n; ++i) if (cut[i].ident) whole_of.emplace(cut[i].ident, i);
    std::unordered_set<uint32_t> recut;
    const HiresTri *t = *tp;
    const uint32_t cnt = *countp;
    lead_tris.clear();
    lead_tris.reserve(cnt + 64);
    LeadV hv[3];
    // SM64DS_SPLIT_TRACE (debugging): shared corners (bit for bit coming in) the lead puts in two places
    static const bool split_tr = std::getenv("SM64DS_SPLIT_TRACE") != nullptr;
    struct LSeen { float x, y; bool as_is; };
    std::unordered_map<uint64_t, LSeen> lseen;
    size_t lsplit = 0, lsplit_asis = 0;
    auto lkey = [](const HiresTri &q, int k) {
        uint32_t b[4];
        std::memcpy(&b[0], &q.x[k], 4); std::memcpy(&b[1], &q.y[k], 4); std::memcpy(&b[2], &q.z[k], 4); std::memcpy(&b[3], &q.w[k], 4);
        uint64_t h = 1469598103934665603ull;
        for (uint32_t v : b) h = (h ^ v) * 1099511628211ull;
        return h;
    };
    auto lnote = [&](const HiresTri &in, const HiresTri &out, bool as_is) {
        if (!split_tr || in.part || ((in.polyattr >> 16) & 31) < 31 || ((in.polyattr >> 4) & 3) == 3) return;
        for (int k = 0; k < 3; ++k) {
            if (in.w[k] <= 0) continue;
            auto [it, fresh] = lseen.try_emplace(lkey(in, k), LSeen{out.x[k], out.y[k], as_is});
            if (!fresh && fhyp(out.x[k] - it->second.x, out.y[k] - it->second.y) > 0.01f) { ++lsplit; if (as_is || it->second.as_is) ++lsplit_asis; }
        }
    };
    for (uint32_t i = 0; i < cnt; ++i) {
        const HiresTri &tr = t[i];
        if (!lead_own_proj(tr, Pj)) { lead_tris.push_back(tr); lnote(tr, tr, true); continue; }   // (its own projection: as drawn)
        if (tr.part && tr.ident) {
            const auto it = whole_of.find(tr.ident);
            if (it != whole_of.end()) {
                if (recut.insert(tr.ident).second) { corners(cut[it->second], hv); HiresTri tm = tr; tm.part = 0; lead_clip(tm, hv, Pj, lead_tris); }
                continue;
            }
        }
        corners(tr, hv);
        const size_t at0 = lead_tris.size();
        lead_clip(tr, hv, Pj, lead_tris);
        if (tr.part) for (size_t j = at0; j < lead_tris.size(); ++j) lead_tris[j].part = std::max<uint32_t>(lead_tris[j].part, tr.part);
        if (lead_tris.size() == at0 + 1 && lead_tris[at0].part == 0) lnote(tr, lead_tris[at0], false);
    }
    if (split_tr) std::fprintf(stderr, "lead split %u: %zu shared corners apart (%zu with a triangle left as drawn)\n", hp->frame, lsplit, lsplit_asis);
    *tp = lead_tris.data();
    *countp = (uint32_t)lead_tris.size();
    // the shadows' cut list goes with it: an in-between's turned here, else moved through the turned view
    if (cut_mixed) for (HiresTri &c : interp.cut_mix) for (int k2 = 0; k2 < 3; ++k2) { turn_p(c.ex[k2], c.ey[k2], c.ez[k2]); turn_v(c.nx[k2], c.ny[k2], c.nz[k2]); }
    else { interp.cut_mix_ok = false; interp.cut_skip.clear(); }
    // the view the effects place the world by: each world axis turned, the eye's origin about the look-at
    float W[12];
    for (int r = 0; r < 3; ++r) {
        float a0 = V[r * 3], a1 = V[r * 3 + 1], a2 = V[r * 3 + 2];
        turn_v(a0, a1, a2);
        W[r * 3] = a0; W[r * 3 + 1] = a1; W[r * 3 + 2] = a2;
    }
    W[9] = V[9]; W[10] = V[10]; W[11] = V[11];
    turn_p(W[9], W[10], W[11]);
    std::memcpy(fx_view, W, sizeof W);
    for (int i = 0; i < 4; ++i) turn_v(shown.lights[i][0], shown.lights[i][1], shown.lights[i][2]);   // (eye-space lights)
    if (dbg) {
        double h1, e1;
        heading(fx_view, h1, e1);
        std::fprintf(stderr, "lead f%u k %d/%d fresh %d stick %d,%d L %d P %.4f yaw %.1f pitch %.4f view %.2f %.2f -> %.2f %.2f%s\n", hp->frame, k, n, fresh,
                     g_lead_cam_x, g_lead_cam_y, (int)lead_L[1], lead_P[1], lead_yaw, lead_pitch, h0, e0, h1, e1, mixed ? "" : " (as is)");
    }
}

}  // namespace scene

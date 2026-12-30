// gap_find: thin uncovered gaps (1-2 px) between drawn opaque triangles in SM64DS_CRACK_RING captures
// (J key, or SM64DS_CRACK_AT=frame in a batch run), the sky (the capture's first
// texture, its dome) left out; with SM64DS_PROV=1 the gaps are counted by how each side was made.
//   c++ -O2 -std=c++17 port/tools/gap_find.cpp -o build/gap_find; [V=1] build/gap_find W H files...
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>
#include <map>
struct HiresTri {
    float x[3], y[3], z[3], w[3], u[3], v[3]; uint32_t color[3]; uint32_t tex, teximage, polyattr;
    float ex[3], ey[3], ez[3], nx[3], ny[3], nz[3];
    uint32_t dif, amb, emi;
    uint32_t ident, part, vp;
};
static std::map<std::pair<int,int>, size_t> provs;
int main(int argc, char **argv) {
    int W = std::atoi(argv[1]), H = std::atoi(argv[2]);
    const bool verbose = std::getenv("V") != nullptr;
    for (int a = 3; a < argc; ++a) {
        FILE *f = std::fopen(argv[a], "rb"); if (!f) continue;
        uint32_t hdr[4]; float xs = 1;
        std::fread(hdr, 4, 4, f); std::fread(&xs, 4, 1, f);
        std::vector<HiresTri> t(hdr[3]); t.resize(std::fread(t.data(), sizeof(HiresTri), t.size(), f)); std::fclose(f);
        auto px = [&](float x) { return (double)(((x / 128.0f - 1.0f) * xs + 1.0f) * 0.5f * W); };
        auto py = [&](float y) { return (double)(y / 192.0f * H); };
        const uint32_t skytex = t.empty() ? ~0u : t[0].tex;
        std::vector<int32_t> id((size_t)W * H, -1);
        for (uint32_t i = 0; i < t.size(); ++i) {
            const HiresTri &q = t[i];
            if (((q.polyattr >> 16) & 31) != 31 || ((q.polyattr >> 4) & 3) == 3) continue;
            if (q.tex == skytex) continue;
            if (q.w[0] <= 0 || q.w[1] <= 0 || q.w[2] <= 0) continue;
            const double X[3] = {px(q.x[0]), px(q.x[1]), px(q.x[2])}, Y[3] = {py(q.y[0]), py(q.y[1]), py(q.y[2])};
            const double area = (X[1] - X[0]) * (Y[2] - Y[0]) - (Y[1] - Y[0]) * (X[2] - X[0]);
            if (std::fabs(area) < 1e-12) continue;
            const double s = area > 0 ? 1 : -1;
            const int x0 = std::max(0, (int)std::floor(std::min({X[0], X[1], X[2]}))), x1 = std::min(W - 1, (int)std::ceil(std::max({X[0], X[1], X[2]})));
            const int y0 = std::max(0, (int)std::floor(std::min({Y[0], Y[1], Y[2]}))), y1 = std::min(H - 1, (int)std::ceil(std::max({Y[0], Y[1], Y[2]})));
            for (int yy = y0; yy <= y1; ++yy) for (int xx = x0; xx <= x1; ++xx) {
                const double cx = xx + 0.5, cy = yy + 0.5; bool in = true;
                for (int k = 0; k < 3 && in; ++k) { const int k2 = (k + 1) % 3; in = s * ((X[k2] - X[k]) * (cy - Y[k]) - (Y[k2] - Y[k]) * (cx - X[k])) >= 0; }
                if (in) id[(size_t)yy * W + xx] = (int32_t)i;
            }
        }
        auto at = [&](int x, int y) { return (x < 0 || y < 0 || x >= W || y >= H) ? -1 : id[(size_t)y * W + x]; };
        size_t gaps = 0; int shown = 0; size_t pp[3] = {0,0,0};
        for (int yy = 0; yy < H; ++yy) for (int xx = 0; xx < W; ++xx) {
            if (at(xx, yy) >= 0) continue;
            int A = -1, B = -1;
            for (int r = 1; r <= 2 && A < 0; ++r) if (at(xx - r, yy) >= 0 && at(xx + r, yy) >= 0) { A = at(xx - r, yy); B = at(xx + r, yy); }
            for (int r = 1; r <= 2 && A < 0; ++r) if (at(xx, yy - r) >= 0 && at(xx, yy + r) >= 0) { A = at(xx, yy - r); B = at(xx, yy + r); }
            if (A < 0) continue;
            { int pa = t[A].emi >> 24, pb = t[B].emi >> 24; if (t[A].part) pa |= 128; if (t[B].part) pb |= 128; provs[{std::min(pa,pb), std::max(pa,pb)}]++; }
            ++gaps; pp[(t[A].part ? 1 : 0) + (t[B].part ? 1 : 0)]++;
            if (verbose && shown < 6 && A != B) {
                ++shown;
                for (int T : {A, B}) { const HiresTri &q = t[T];
                    std::printf("   gap %d,%d tri %d tex %u part %u ident %08x: (%.3f,%.3f) (%.3f,%.3f) (%.3f,%.3f) w %.2f %.2f %.2f  eye (%.3f %.3f %.3f) (%.3f %.3f %.3f) (%.3f %.3f %.3f)\n", xx, yy, T, q.tex, q.part, q.ident,
                        q.x[0], q.y[0], q.x[1], q.y[1], q.x[2], q.y[2], q.w[0], q.w[1], q.w[2], q.ex[0], q.ey[0], q.ez[0], q.ex[1], q.ey[1], q.ez[1], q.ex[2], q.ey[2], q.ez[2]); }
            }
        }
        std::printf("%s frame %u k %u/%u: %zu gap px (whole-whole %zu, whole-piece %zu, piece-piece %zu)\n", argv[a], hdr[0], hdr[1], hdr[2], gaps, pp[0], pp[1], pp[2]);
    }
    for (auto &[k, v] : provs) std::printf("prov %s%d/%s%d: %zu\n", (k.first & 128) ? "piece:" : "", k.first & 127, (k.second & 128) ? "piece:" : "", k.second & 127, v);
}

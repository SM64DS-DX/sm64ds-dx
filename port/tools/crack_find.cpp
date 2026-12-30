// crack_find: find cracks in a picture captured with SM64DS_CRACK_RING (the J key in the app).
// Each capture file holds one picture's triangles exactly as drawn (core/scene/hires.h's HiresTri).
// The opaque triangles (the sky dome among them) are drawn again at the given size, pixel centres
// tested against each triangle's edges; with the sky drawn, every pixel of the view is covered, so
// an uncovered one is a crack. For each crack the triangles whose edges pass within a pixel of it
// are listed, with how far their nearby corners lie from each other.
//
//   c++ -O2 -std=c++17 port/tools/crack_find.cpp -o build/crack_find
//   build/crack_find [--cull] [W H] capture.bin...
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

static float g_ratio = 2.0f;   // CRACK_RATIO: how much deeper than both sides a crack pixel's surface is
struct HiresTri {
    float x[3], y[3], z[3], w[3], u[3], v[3]; uint32_t color[3]; uint32_t tex, teximage, polyattr;
    float ex[3], ey[3], ez[3], nx[3], ny[3], nz[3];
    uint32_t dif, amb, emi;
    uint32_t ident, part, vp;
};
static_assert(sizeof(HiresTri) == 192, "HiresTri");

int main(int argc, char **argv) {
    if (const char *r = std::getenv("CRACK_RATIO")) g_ratio = (float)std::atof(r);
    int W = 3024, H = 1890, a = 1;
    bool cull = false;   // --cull: leave out the triangles turned from the camera, as the renderer does
    if (argc > a && std::strcmp(argv[a], "--cull") == 0) { cull = true; ++a; }
    if (argc > a + 2 && std::atoi(argv[a]) > 0 && std::atoi(argv[a + 1]) > 0) { W = std::atoi(argv[a]); H = std::atoi(argv[a + 1]); a += 2; }
    for (; a < argc; ++a) {
        FILE *f = std::fopen(argv[a], "rb");
        if (!f) { std::fprintf(stderr, "cannot read %s\n", argv[a]); continue; }
        uint32_t hdr[4];
        float xscale = 1;
        if (std::fread(hdr, 4, 4, f) != 4 || std::fread(&xscale, 4, 1, f) != 1) { std::fclose(f); continue; }
        std::vector<HiresTri> t(hdr[3]);
        const size_t got = std::fread(t.data(), sizeof(HiresTri), t.size(), f);
        std::fclose(f);
        t.resize(got);
        // screen: DS x 0..256 (y 0..192) as the renderer places them (x narrowed for the wide view)
        auto px = [&](float x) { return (double)(((x / 128.0f - 1.0f) * xscale + 1.0f) * 0.5f * W); };
        auto py = [&](float y) { return (double)(y / 192.0f * H); };
        std::vector<uint8_t> cov((size_t)W * H, 0);
        std::vector<float> depth((size_t)W * H, 1e30f);   // the nearest surface's w at each pixel
        std::vector<uint32_t> solid;
        for (uint32_t i = 0; i < t.size(); ++i) {
            const HiresTri &q = t[i];
            if (((q.polyattr >> 16) & 31) != 31 || ((q.polyattr >> 4) & 3) == 3) continue;
            if (q.w[0] <= 0 || q.w[1] <= 0 || q.w[2] <= 0) continue;
            if (cull) {   // (the area of its DS screen corners; polyattr 0x40 draws the front, 0x80 the back)
                const float ar = (q.x[1] - q.x[0]) * (q.y[2] - q.y[0]) - (q.y[1] - q.y[0]) * (q.x[2] - q.x[0]);
                if (std::fabs(ar) < 1e-6f || (ar > 0 ? !(q.polyattr & 0x40) : !(q.polyattr & 0x80))) continue;
            }
            solid.push_back(i);
            const double X[3] = {px(q.x[0]), px(q.x[1]), px(q.x[2])}, Y[3] = {py(q.y[0]), py(q.y[1]), py(q.y[2])};
            const double area = (X[1] - X[0]) * (Y[2] - Y[0]) - (Y[1] - Y[0]) * (X[2] - X[0]);
            if (std::fabs(area) < 1e-9) continue;
            const int x0 = std::max(0, (int)std::floor(std::min({X[0], X[1], X[2]}))), x1 = std::min(W - 1, (int)std::ceil(std::max({X[0], X[1], X[2]})));
            const int y0 = std::max(0, (int)std::floor(std::min({Y[0], Y[1], Y[2]}))), y1 = std::min(H - 1, (int)std::ceil(std::max({Y[0], Y[1], Y[2]})));
            const double s = area > 0 ? 1 : -1;
            for (int yy = y0; yy <= y1; ++yy)
                for (int xx = x0; xx <= x1; ++xx) {
                    const double cx = xx + 0.5, cy = yy + 0.5;
                    bool in = true;
                    for (int k = 0; k < 3 && in; ++k) {
                        const int k2 = (k + 1) % 3;
                        in = s * ((X[k2] - X[k]) * (cy - Y[k]) - (Y[k2] - Y[k]) * (cx - X[k])) >= 0;
                    }
                    if (in) {
                        cov[(size_t)yy * W + xx] = 1;
                        // w there: 1/w is linear on the screen
                        const double l1 = ((X[2] - X[1]) * (cy - Y[1]) - (Y[2] - Y[1]) * (cx - X[1])) / area;
                        const double l2 = ((X[0] - X[2]) * (cy - Y[2]) - (Y[0] - Y[2]) * (cx - X[2])) / area;
                        const double l3 = 1 - l1 - l2;
                        const double iw = l1 / q.w[0] + l2 / q.w[1] + l3 / q.w[2];
                        const float wz = iw > 1e-12 ? (float)(1.0 / iw) : 1e30f;
                        float &dz = depth[(size_t)yy * W + xx];
                        if (wz < dz) dz = wz;
                    }
                }
        }
        // the view's own extent: the DS screen widened (x from 0 to W); y the whole height
        size_t holes = 0;
        std::vector<std::pair<int, int>> sample;
        for (int yy = 1; yy < H - 1; ++yy)
            for (int xx = 1; xx < W - 1; ++xx) {
                // a crack: this pixel's nearest surface far behind (twice as far, or nothing) what lies on
                // both sides of it (above and below, or left and right, 2 pixels off) -- which agree
                // with each other: the sky (or the ground far off) seen through a thin gap
                const float me = depth[(size_t)yy * W + xx];
                auto d = [&](int x, int y) { return (x >= 0 && y >= 0 && x < W && y < H) ? depth[(size_t)y * W + x] : 1e30f; };
                auto gap = [&](float a, float b) { return a < 1e29f && b < 1e29f && std::fabs(a - b) < 0.1f * std::min(a, b) && me > g_ratio * std::max(a, b); };
                const bool v = gap(d(xx, yy - 2), d(xx, yy + 2)) && gap(d(xx, yy - 1), d(xx, yy + 1));
                const bool h = gap(d(xx - 2, yy), d(xx + 2, yy)) && gap(d(xx - 1, yy), d(xx + 1, yy));
                if (!v && !h) continue;
                ++holes;
                if (sample.size() < 6 && (sample.empty() || std::abs(sample.back().first - xx) + std::abs(sample.back().second - yy) > 40)) sample.push_back({xx, yy});
            }
        std::printf("%s: frame %u (k %u/%u), %zu triangles (%zu solid), %zu crack pixels at %dx%d\n", argv[a], hdr[0], hdr[1], hdr[2], t.size(), solid.size(), holes, W, H);
        for (const auto &[hx, hy] : sample) {
            std::printf("  crack at %d,%d:\n", hx, hy);
            // the triangles with an edge within 1.5 pixels of it
            for (uint32_t i : solid) {
                const HiresTri &q = t[i];
                const double X[3] = {px(q.x[0]), px(q.x[1]), px(q.x[2])}, Y[3] = {py(q.y[0]), py(q.y[1]), py(q.y[2])};
                for (int k = 0; k < 3; ++k) {
                    const int k2 = (k + 1) % 3;
                    const double ex = X[k2] - X[k], ey = Y[k2] - Y[k], L2 = ex * ex + ey * ey;
                    if (L2 < 1e-9) continue;
                    const double s = std::clamp(((hx + 0.5 - X[k]) * ex + (hy + 0.5 - Y[k]) * ey) / L2, 0.0, 1.0);
                    const double d = std::hypot(X[k] + ex * s - (hx + 0.5), Y[k] + ey * s - (hy + 0.5));
                    if (d > 1.5) continue;
                    std::printf("    tri %u tex %u pa %08x part %u ident %08x edge %d-%d: (%.3f,%.3f w%.3f e %.3f %.3f %.3f) - (%.3f,%.3f w%.3f e %.3f %.3f %.3f), %.2f px off\n", i, q.tex,
                                q.polyattr, q.part, q.ident, k, k2, q.x[k], q.y[k], q.w[k], q.ex[k], q.ey[k], q.ez[k], q.x[k2], q.y[k2], q.w[k2], q.ex[k2], q.ey[k2], q.ez[k2], d);
                }
            }
        }
    }
}

// A picture's dumps and traces (frame_upload.h), each off unless its environment variable is set (docs/TESTING.md).
#include "renderer/metal/frame_upload.h"

@implementation GameRenderer (UploadDebug)

// SM64DS_DUMP_BOTTOM="dir,n" (test runs): the DS's bottom screen as it stands, every n-th frame, as a .ppm -- what a
// one-screen layout hides
- (void)dumpBottom:(const FrameUpload &)pic {
    const HiresPresent *hp = pic.hp;
    static const char *db = std::getenv("SM64DS_DUMP_BOTTOM");
    if (!db || !pic.lead) return;
    static int every = 0; static std::string dir;
    if (!every) { const char *c = std::strchr(db, ','); dir.assign(db, c ? (size_t)(c - db) : std::strlen(db)); every = c ? std::max(1, std::atoi(c + 1)) : 30; }
    if (hp->frame % (uint32_t)every == 0)
        if (FILE *f = std::fopen((dir + "/b" + std::to_string(hp->frame) + ".ppm").c_str(), "wb")) {
            const uint8_t *px = reinterpret_cast<const uint8_t *>(guest_pixels(hp->bottom));
            std::fprintf(f, "P6 %d %d 255\n", DS_W, DS_H);
            for (int i = 0; i < DS_W * DS_H; ++i) { const uint8_t rgb[3] = {px[i * 4 + 2], px[i * 4 + 1], px[i * 4]}; std::fwrite(rgb, 1, 3, f); }
            std::fclose(f);
        }
}

// The game's own triangles, textures and view, before anything is done to them
- (void)dumpPicture:(const FrameUpload &)pic {
    const HiresPresent *hp = pic.hp;
    if (const char *td = std::getenv("SM64DS_TRI_DUMP")) {   // debugging: every triangle of this 3D frame (a %u in the path: one file a frame, its number)
        static unsigned dump_n = 0;
        static const unsigned dump_from = std::getenv("SM64DS_SHOT_FROM") ? (unsigned)std::atoi(std::getenv("SM64DS_SHOT_FROM")) : 0u;   // (with a %u: only from the shots' first frame)
        char tdp[1024];
        std::snprintf(tdp, sizeof tdp, td, hp->frame * 4 + (dump_n++ & 3));
        if (FILE *f = std::strstr(td, "%u") && hp->frame < dump_from ? nullptr : std::fopen(tdp, "w")) {
            const HiresTri *st = reinterpret_cast<const HiresTri *>(_gsnap.at(hp->tris));
            const HiresTex *tl = reinterpret_cast<const HiresTex *>(_gsnap.at(hp->texs));
            for (uint32_t i = 0; i < hp->tri_count; ++i) {
                const HiresTri &t = st[i];
                std::fprintf(f, "%u tex %08x attr %08x", i, t.tex == ~0u ? 0u : tl[t.tex].teximage, t.polyattr);
                for (int k = 0; k < 3; ++k)
                    std::fprintf(f, " | %.1f %.1f z %.5f w %.4f uv %.1f %.1f eye %.3f %.3f %.3f n %.3f %.3f %.3f c %08x", t.x[k], t.y[k], t.z[k], t.w[k],
                                 t.u[k], t.v[k], t.ex[k], t.ey[k], t.ez[k], t.nx[k], t.ny[k], t.nz[k], t.color[k]);
                std::fprintf(f, "\n");
            }
            std::fclose(f);
            if (FILE *pf = std::fopen((std::string(tdp) + ".proj").c_str(), "w")) {   // (its projection and view, and the 3D's viewport)
                for (int k = 0; k < 16; ++k) std::fprintf(pf, "%g ", hp->proj[k]);
                std::fprintf(pf, "\nview ");
                for (int k = 0; k < 12; ++k) std::fprintf(pf, "%g ", hp->view[k]);
                std::fprintf(pf, "\nvp %08x three_d %u\n", hp->tri_count ? reinterpret_cast<const HiresTri *>(_gsnap.at(hp->tris))[0].vp : 0u, hp->three_d);
                std::fclose(pf);
            }
        }
    }
    if (const char *xd = std::getenv("SM64DS_TEX_DUMP")) {   // debugging: TEXIMAGE@path.rgba -- one decoded texture, raw RGBA
        unsigned want = 0;
        char path[512] = {};
        if (std::sscanf(xd, "%x@%511s", &want, path) == 2) {
            const HiresTex *tl = reinterpret_cast<const HiresTex *>(_gsnap.at(hp->texs));
            for (uint32_t i = 0; i < hp->tex_count; ++i)
                if (tl[i].teximage == want) {
                    if (FILE *f = std::fopen(path, "wb")) {
                        std::fprintf(f, "%u %u\n", tl[i].w, tl[i].h);
                        std::fwrite(game_memory(&g_game) + tl[i].rgba, 4, (size_t)tl[i].w * tl[i].h, f);
                        std::fclose(f);
                    }
                    break;
                }
        }
    }
    if (std::getenv("SM64DS_VIEW_DUMP")) {   // debugging: the view matrix and some eye-space vertices
        const HiresTri *st = reinterpret_cast<const HiresTri *>(_gsnap.at(hp->tris));
        std::fprintf(stderr, "view %u:", hp->frame);
        for (int k = 0; k < 12; ++k) std::fprintf(stderr, " %.5f", hp->view[k]);
        std::fprintf(stderr, "\n");
        for (uint32_t i = 0; i < hp->tri_count && i < 4000; i += 97)
            std::fprintf(stderr, "tri %u %08x %.4f %.4f %.4f\n", i, st[i].tex, st[i].ex[0], st[i].ey[0], st[i].ez[0]);
    }
    if (std::getenv("SM64DS_SCENE_STATS")) {   // debugging: the eye-space scale of the scene
        const HiresTri *st = reinterpret_cast<const HiresTri *>(_gsnap.at(hp->tris));
        std::vector<float> zs, edge;
        for (uint32_t i = 0; i < hp->tri_count; ++i) {
            zs.push_back(-st[i].ez[0]);
            edge.push_back(std::hypot(st[i].ex[1] - st[i].ex[0], st[i].ey[1] - st[i].ey[0], st[i].ez[1] - st[i].ez[0]));
        }
        if (!zs.empty()) {
            std::sort(zs.begin(), zs.end());
            std::sort(edge.begin(), edge.end());
            std::fprintf(stderr, "scene: %u tris, depth p10 %.3f p50 %.3f p90 %.3f, edge p50 %.4f; light0 %.2f %.2f %.2f\n",
                         hp->tri_count, zs[zs.size() / 10], zs[zs.size() / 2], zs[zs.size() * 9 / 10], edge[edge.size() / 2],
                         hp->lights[0][0], hp->lights[0][1], hp->lights[0][2]);
        }
    }
}

// SM64DS_NEARMISS_TRACE (debugging): corners of different triangles almost but not exactly in one
// place on the screen (within 0.75 of a DS pixel, more than 0.002 apart) -- a crack's makings,
// whatever made them -- each picture, with the two triangles
- (void)traceNearMisses:(const FrameUpload &)pic {
    static const bool nm = std::getenv("SM64DS_NEARMISS_TRACE") != nullptr;
    if (!nm) return;
    const HiresPresent *hp = pic.hp;
    const HiresTri *t = pic.t;
    const uint32_t tri_count = pic.tri_count;
    const std::vector<uint64_t> &keys = pic.keys;
    std::unordered_map<uint64_t, std::vector<std::pair<uint32_t, int>>> cells;
    auto ck = [](float x, float y) { return (uint64_t)(uint32_t)(int32_t)std::floor(x) << 32 | (uint32_t)(int32_t)std::floor(y); };
    auto solid = [](const HiresTri &q) { return ((q.polyattr >> 16) & 31) == 31 && ((q.polyattr >> 4) & 3) != 3 && q.w[0] > 0 && q.w[1] > 0 && q.w[2] > 0; };
    for (uint32_t i = 0; i < tri_count; ++i)
        if (solid(t[i])) for (int k = 0; k < 3; ++k) if (t[i].x[k] > -50 && t[i].x[k] < DS_W + 50 && t[i].y[k] > -50 && t[i].y[k] < DS_H + 50) cells[ck(t[i].x[k], t[i].y[k])].push_back({i, k});
    size_t miss = 0;
    float worst = 0;
    int shown = 0;
    for (const auto &[c, v] : cells) {
        const int cx = (int)(int32_t)(uint32_t)(c >> 32), cy = (int)(int32_t)(uint32_t)c;
        for (const auto &[i, k] : v)
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy) {
                    auto it = cells.find((uint64_t)(uint32_t)(cx + dx) << 32 | (uint32_t)(cy + dy));
                    if (it == cells.end()) continue;
                    for (const auto &[j, l] : it->second) {
                        if (j <= i) continue;
                        const float d = fhyp(t[i].x[k] - t[j].x[l], t[i].y[k] - t[j].y[l]);
                        if (d <= 0.002f || d > 0.75f) continue;
                        // (the same point in the eye, within a hair: not two corners that merely look close)
                        if (fhyp(t[i].ex[k] - t[j].ex[l], fhyp(t[i].ey[k] - t[j].ey[l], t[i].ez[k] - t[j].ez[l])) > 0.05f) continue;
                        ++miss; worst = std::max(worst, d);
                        if (shown++ < 4)
                            std::fprintf(stderr, "  nearmiss: %.3f px (eye %.4f) at %.1f,%.1f; tex %016llx part %u ident %08x w %.2f vs tex %016llx part %u ident %08x w %.2f\n", d, fhyp(t[i].ex[k] - t[j].ex[l], fhyp(t[i].ey[k] - t[j].ey[l], t[i].ez[k] - t[j].ez[l])), t[i].x[k], t[i].y[k],
                                         t[i].tex < hp->tex_count ? (unsigned long long)keys[t[i].tex] : 0ull, t[i].part, t[i].ident, t[i].w[k],
                                         t[j].tex < hp->tex_count ? (unsigned long long)keys[t[j].tex] : 0ull, t[j].part, t[j].ident, t[j].w[l]);
                    }
                }
    }
    std::fprintf(stderr, "nearmiss %u (k %d/%d%s): %zu corner pairs almost together, worst %.3f DS px\n", hp->frame, pic.step_share, pic.native_n, pic.exact_mixed ? " mixed" : "", miss, worst);
}

// SM64DS_CRACK_RING=1 (debugging): the last 60 pictures' triangles kept as drawn; the J key writes
// them (the frame, its share of the DS step, the wide scale, then the HiresTri array) to
// SM64DS_CRACK_RING_DIR (default /tmp/sm64ds_crack) -- for finding a crack seen in play offline
- (void)keepCrackRing:(const FrameUpload &)pic {
    static const bool cr = std::getenv("SM64DS_CRACK_RING") != nullptr;
    if (!cr) return;
    const HiresPresent *hp = pic.hp;
    struct Pic { uint32_t frame, k, n; float xscale; std::vector<HiresTri> tris; };
    static std::deque<Pic> ring;
    ring.push_back(Pic{hp->frame, (uint32_t)pic.step_share, (uint32_t)pic.native_n, _xscale, std::vector<HiresTri>(pic.t, pic.t + pic.tri_count)});
    if (ring.size() > 60) ring.pop_front();
    if (static const long spot_at = std::getenv("SM64DS_SPOT_AT") ? std::atol(std::getenv("SM64DS_SPOT_AT")) : -1; spot_at >= 0 && (long)hp->frame >= spot_at && hp->play) {
        static bool noted = false;   // (the first drawn frame in play from then: a test run draws only its shots)
        if (!noted) { noted = true; [self noteSpot]; }
    }   // (debugging: the freeze's spot note, unattended)
    // (SM64DS_CRACK_AT=frame: written at that frame too, unattended -- a batch run's)
    static const long crack_at = std::getenv("SM64DS_CRACK_AT") ? std::atol(std::getenv("SM64DS_CRACK_AT")) : -1;
    static bool crack_done = false;
    if (crack_at >= 0 && !crack_done && (long)hp->frame >= crack_at) { crack_done = true; g_crack_dump = true; }
    if (g_crack_dump.exchange(false)) {
        const char *dir = std::getenv("SM64DS_CRACK_RING_DIR") ? std::getenv("SM64DS_CRACK_RING_DIR") : "/tmp/sm64ds_crack";
        ::mkdir(dir, 0755);
        static int dump_no = 0;
        ++dump_no;
        int i = 0;
        for (const Pic &pc : ring) {
            char path[1024];
            std::snprintf(path, sizeof path, "%s/d%02d_%02d_f%u.bin", dir, dump_no, i++, pc.frame);
            if (FILE *f = std::fopen(path, "wb")) {
                const uint32_t hdr[4] = {pc.frame, pc.k, pc.n, (uint32_t)pc.tris.size()};
                std::fwrite(hdr, 4, 4, f);
                std::fwrite(&pc.xscale, 4, 1, f);
                std::fwrite(pc.tris.data(), sizeof(HiresTri), pc.tris.size(), f);
                std::fclose(f);
            }
        }
        std::fprintf(stderr, "crack ring: %zu pictures written to %s (dump %d)\n", ring.size(), dir, dump_no);
    }
}

@end

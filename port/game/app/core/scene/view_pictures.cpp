// textures/view_pictures.json: a view out of a room shown as one whole picture (view_pictures.h)
#include "core/scene/view_pictures.h"

#include <cstdlib>
#include <mutex>

#include "core/pack/addons.h"
#include "core/util/json.h"

namespace scene {

const std::vector<ViewPicture> &view_pictures() {
    static std::vector<ViewPicture> all;
    static std::once_flag once;
    std::call_once(once, [] {
        const std::string dir = addon_textures_dir();
        json::Value root;
        if (!json::parse_file(dir + "/view_pictures.json", root) || !root.is_array()) return;
        for (size_t i = 0; i < root.size(); ++i) {
            const json::Value &e = root[i];
            ViewPicture p;
            p.plain = e["key"].str == "none";
            if (!p.plain) p.key = std::strtoull(e["key"].str.c_str(), nullptr, 16);
            const json::Value &b = e["box"];
            if (b.is_array() && b.size() == 6) {
                p.has_box = true;
                for (size_t j = 0; j < 6; ++j) p.box[j] = (float)b[j].as_double();
            }
            p.sublevel = (uint32_t)e["sublevel"].as_double();
            p.png = dir + "/" + e["png"].str;
            p.axis = e["axis"].str == "x" ? 0 : 2;
            p.a0 = (float)e["a0"].as_double(); p.a1 = (float)e["a1"].as_double();
            p.b0 = (float)e["b0"].as_double(); p.b1 = (float)e["b1"].as_double();
            if ((p.key || p.plain) && p.a1 != p.a0 && p.b1 != p.b0) all.push_back(p);
        }
    });
    return all;
}

// corner k of tr in the world (game units): eye -> world, as SM64DS_TEX_WHERE's
static void world_of(const HiresTri &tr, int k, const float *V, float *w) {
    const float d[3] = {tr.ex[k] - V[9], tr.ey[k] - V[10], tr.ez[k] - V[11]};
    for (int r = 0; r < 3; ++r) w[r] = 8 * (d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2]);
}

const ViewPicture *view_picture_for(const HiresTri &q, uint64_t key, bool plain, uint32_t sublevel, const float *V) {
    float mid[3] = {0, 0, 0};
    bool mid_done = false;
    for (const ViewPicture &p : view_pictures()) {
        if (p.sublevel != sublevel || p.plain != plain || (!plain && p.key != key)) continue;
        if (p.has_box) {
            if (!mid_done) {
                for (int k = 0; k < 3; ++k) {
                    float w[3];
                    world_of(q, k, V, w);
                    for (int r = 0; r < 3; ++r) mid[r] += w[r] / 3;
                }
                mid_done = true;
            }
            if (mid[0] < p.box[0] || mid[0] > p.box[1] || mid[1] < p.box[2] || mid[1] > p.box[3] || mid[2] < p.box[4] || mid[2] > p.box[5]) continue;
        }
        return &p;
    }
    return nullptr;
}

void view_picture_map(const ViewPicture &p, HiresTri &tr, const float *V, float tw, float th) {
    for (int k = 0; k < 3; ++k) {
        float w[3];
        world_of(tr, k, V, w);
        const float a = p.axis == 2 ? w[0] : w[2];
        tr.u[k] = (a - p.a0) / (p.a1 - p.a0) * tw;
        tr.v[k] = (w[1] - p.b0) / (p.b1 - p.b0) * th;
    }
    tr.teximage &= ~(0xFu << 16);   // (clamped both ways, no mirror)
    if (p.plain) tr.teximage = (tr.teximage & ~(7u << 26)) | (7u << 26);   // (a plain wall: now a direct-colour picture)
    for (int k = 0; k < 3; ++k) tr.color[k] |= 0x00FFFFFFu;
    tr.polyattr &= ~0xFu;           // (unlit: the picture is the look of the place)
}

}  // namespace scene

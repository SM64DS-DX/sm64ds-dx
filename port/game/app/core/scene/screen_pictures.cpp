// textures/screen_pictures.json: pictures laid on the screen in place of a texture sliver stretched over it (screen_pictures.h)
#include "core/scene/screen_pictures.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>

#include "core/pack/addons.h"
#include "core/util/json.h"

namespace scene {

const std::vector<ScreenPicture> &screen_pictures() {
    static std::vector<ScreenPicture> all;
    static std::once_flag once;
    std::call_once(once, [] {
        const std::string dir = addon_textures_dir();
        json::Value root;
        if (!json::parse_file(dir + "/screen_pictures.json", root) || !root.is_array()) return;
        for (size_t i = 0; i < root.size(); ++i) {
            const json::Value &e = root[i];
            ScreenPicture p;
            p.key = std::strtoull(e["key"].str.c_str(), nullptr, 16);
            p.scene = (uint32_t)std::strtoul(e["scene"].str.c_str(), nullptr, 16);
            p.png = dir + "/" + e["png"].str;
            if (!e["x0"].is_null()) p.x0 = (float)e["x0"].as_double();
            if (!e["x1"].is_null()) p.x1 = (float)e["x1"].as_double();
            if (!e["y0"].is_null()) p.y0 = (float)e["y0"].as_double();
            if (!e["y1"].is_null()) p.y1 = (float)e["y1"].as_double();
            if (p.key && p.x1 > p.x0 && p.y1 > p.y0) all.push_back(p);
        }
    });
    return all;
}

const ScreenPicture *screen_picture_for(uint64_t key, uint32_t scene) {
    for (const ScreenPicture &p : screen_pictures())
        if (p.key == key && p.scene == scene) return &p;
    return nullptr;
}

bool screen_picture_sliver(const HiresTri &tr) {
    const float du = std::max({tr.u[0], tr.u[1], tr.u[2]}) - std::min({tr.u[0], tr.u[1], tr.u[2]});
    const float dv = std::max({tr.v[0], tr.v[1], tr.v[2]}) - std::min({tr.v[0], tr.v[1], tr.v[2]});
    const float dx = std::max({tr.x[0], tr.x[1], tr.x[2]}) - std::min({tr.x[0], tr.x[1], tr.x[2]});
    const float dy = std::max({tr.y[0], tr.y[1], tr.y[2]}) - std::min({tr.y[0], tr.y[1], tr.y[2]});
    return du < 1.0f && dv < 1.0f && std::max(dx, dy) > 32.0f;
}

void screen_picture_map(const ScreenPicture &p, HiresTri &tr, float tw, float th) {
    for (int k = 0; k < 3; ++k) {
        tr.u[k] = (tr.x[k] - p.x0) / (p.x1 - p.x0) * tw;
        tr.v[k] = (tr.y[k] - p.y0) / (p.y1 - p.y0) * th;
    }
    tr.teximage &= ~(0xFu << 16);   // (clamped both ways, no mirror)
    // shown as painted: the picture is the look on the screen (the DS's own light and tint of the sliver -- Roulette's
    // 0.875 -- in it already): unlit, white
    for (int k = 0; k < 3; ++k) tr.color[k] |= 0x00FFFFFFu;
    tr.polyattr &= ~0xFu;
}

}  // namespace scene

// The screens' boxes in the window (layout.h).
#include "core/layout/layout.h"

#include <algorithm>
#include <cmath>

#include "core/app/options.h"
#include "core/settings/settings.h"

bool g_in_play;
float g_aspect[2] = {(float)DS_W / DS_H, (float)DS_W / DS_H};
uint32_t g_view_tall;
uint32_t g_view_part;
int g_window_w, g_window_h;
bool touchless();   // (core/app/session.cpp)

float wide_shape(float a) {
    const float ds = (float)DS_W / DS_H;
    return g_set.widescreen == 2 && g_opt.split == 0 && a > ds - 0.02f && a < WIDE - 0.02f ? std::max(a, ds) : WIDE;
}

bool main_whole(Layout l) { return touchless() || l == SINGLE || l == MAP || l == FOCUS; }   // (Focus: the other over its corner)

int hud_side() {
    const float a = g_window_h > 0 && main_whole((Layout)g_set.layout) ? wide_shape((float)g_window_w / g_window_h) : WIDE;
    return a < WIDE ? std::max(0, (int)std::ceil((DS_H * a - DS_W) / 2 - 0.02f)) : -1;
}

// The largest box of that shape inside (x, y, w, h), centred; with
// "2D scaling: Whole pixels", a whole multiple of the DS's 192 lines.
Box fit(float x, float y, float w, float h, float aspect) {
    Box b;
    float s = std::min(w / (DS_H * aspect), h / DS_H);
    if (g_set.integer2d && s >= 1.0f) s = std::floor(s);
    b.h = DS_H * s;
    b.w = b.h * aspect;
    b.x = x + (w - b.w) * 0.5f;
    b.y = y + (h - b.h) * 0.5f;
    b.on = true;
    return b;
}

Placement place(Layout layout, float W, float H, bool main_is_top, int corner, int rows) {
    Placement p;
    Box &mainb = main_is_top ? p.top : p.bottom;
    Box &other = main_is_top ? p.bottom : p.top;
    const float am = g_aspect[main_is_top ? 0 : 1], ao = g_aspect[main_is_top ? 1 : 0];
    const float gap = std::max(4.0f, std::min(W, H) * 0.01f);
    switch (layout) {
    case FOCUS: {
        // a wide window has room beside the main screen: the other goes there,
        // whole, instead of over the picture (melonDS's "hybrid")
        const float side_w = (W - gap) / (1.0f + 1.0f / 3.0f) / 3.0f;   // main : side = 3 : 1
        if (W / H >= am * 1.2f && side_w / ao <= H) {
            const float main_w = std::min(W - side_w - gap, H * am);
            const float total = main_w + gap + side_w, x0 = (W - total) * 0.5f;
            mainb = fit(x0, 0, main_w, H, am);
            other = fit(x0 + main_w + gap, 0, side_w, H, ao);
            // the side screen sits at the corner's edge (top or bottom)
            other.y = (corner & 2) ? mainb.y + mainb.h - other.h : mainb.y;
            break;
        }
        mainb = fit(0, 0, W, H, am);
        const float iw = std::min(mainb.w, mainb.h * (float)DS_W / DS_H) * 0.3f, ih = iw / ao, m = gap * 2;
        other.w = iw;
        other.h = ih;
        other.x = (corner & 1) ? mainb.x + mainb.w - iw - m : mainb.x + m;
        other.y = (corner & 2) ? mainb.y + mainb.h - ih - m : mainb.y + m;
        other.on = true;
        p.has_inset = true;
        p.inset_is_top = !main_is_top;
        break;
    }
    case STACKED:   // the DS's order regardless of which is main
        if (rows > 0) {   // (the DS's own space between them, at their scale: rt/mg_gap.cpp)
            const float all = 2 * DS_H + rows, wide = std::max(g_aspect[0], g_aspect[1]);
            float s = std::min(H / all, W / (DS_H * wide));
            if (g_set.integer2d && s >= 1.0f) s = std::floor(s);
            const float y = (H - all * s) * 0.5f;
            for (int i = 0; i < 2; ++i) {
                Box &b = i ? p.bottom : p.top;
                b.h = DS_H * s; b.w = b.h * g_aspect[i];
                b.x = (W - b.w) * 0.5f; b.y = y + i * (DS_H + rows) * s;
                b.on = true;
            }
            p.gap = (float)rows;
            break;
        }
        p.top = fit(0, 0, W, (H - gap) * 0.5f, g_aspect[0]);
        p.bottom = fit(0, (H + gap) * 0.5f, W, (H - gap) * 0.5f, g_aspect[1]);
        break;
    case SIDE:
        mainb = fit(0, 0, (W - gap) * 0.5f, H, am);
        other = fit((W + gap) * 0.5f, 0, (W - gap) * 0.5f, H, ao);
        break;
    case SINGLE:
        mainb = fit(0, 0, W, H, am);
        break;
    case MAP: {
        // in play: the main screen alone, the other a corner map over it (see-through,
        // g_set.map_opacity); anywhere else -- menus, pauses, prompts -- the other
        // grows in the same corner, solid and framed, big enough to read and pick from
        mainb = fit(0, 0, W, H, am);
        static const float sizes[3] = {0.25f, 0.32f, 0.4f};
        const float share = g_in_play ? sizes[std::clamp(g_set.map_size, 0, 2)] : 0.55f;
        const float ih = mainb.h * share, iw = ih * ao, m = gap * 2;
        other.w = iw;
        other.h = ih;
        other.x = (corner & 1) ? mainb.x + mainb.w - iw - m : mainb.x + m;
        other.y = (corner & 2) ? mainb.y + mainb.h - ih - m : mainb.y + m;
        other.on = true;
        p.has_inset = true;
        p.inset_is_top = !main_is_top;
        p.overlay = g_in_play;
        break;
    }
    }
    return p;
}

// A screen's DS picture inside its box: the middle 3/4 of a widescreen one.
Box ds_area(const Box &b, int screen) {
    Box r = b;
    const float ds_w = b.h * DS_W / DS_H;
    if (g_aspect[screen] > (float)DS_W / DS_H + 0.01f) { r.x += (b.w - ds_w) * 0.5f; r.w = ds_w; }
    else if (g_aspect[screen] < (float)DS_W / DS_H - 0.01f) r.h = b.w * DS_H / DS_W;   // tall: a band at the top
    return r;
}

const char *layout_name(Layout l) {
    switch (l) {
    case FOCUS: return "focus";
    case STACKED: return "stacked";
    case SIDE: return "side by side";
    case SINGLE: return "single";
    case MAP: return "single + map";
    }
    return "?";
}

// Split screen: each player's part of the window -- side by side for two, quarters for three and four
// The parts' arrangement for n players in a W x H window (a super widescreen monitor): columns x rows,
// the one whose parts come nearest 16:9 -- a part taller than 16:9 still fills (the view opened up and down:
// g_view_tall), one wider shows 16:9 with bars, so wide costs most; three players in four parts leave one empty, a
// little cost. A 16:9 or 4:3 window: two side by side, three and four in quarters (as before); 21:9: three in a
// row, four in quarters; 32:9: three or four in a row; a portrait window: rows.
extern int g_coop_n;   // (core/app/session.cpp: the co-op team, 0/1 none)
extern int g_hud_win_w, g_hud_win_h;   // (core/app/session.cpp: the split picture's size)
// (two players above and below -- the choice -- except filling an ultra-wide window, 21:9 and wider: there each half would
// be a thin strip, side by side gives two near 16:9 pictures; "Yes, automatically")
bool split2_rows() {
    if ((g_coop_n > 1 ? g_set.coop_split2 : g_set.vs_split2) != 1) return false;
    return !(g_hud_win_w > 0 && g_hud_win_h > 0 && g_hud_win_w > 2.1f * g_hud_win_h);
}
int split_width(int W, int H) {
    if (g_set.widescreen == 2 || W <= (16.0f / 9.0f + 0.02f) * H) return W;
    return std::min(W, ((int)std::lround(H * 16.0 / 9.0) + 1) / 2 * 2 - (W & 1));   // (as odd or even as the window: whole pixels each side)
}
void split_layout(int n, int W, int H, int *cols, int *rows) {
    if (n == 2 && split2_rows()) { *cols = 1; *rows = 2; return; }   // (Multiplayer -> 2 players: above and below)
    const float ws = 16.0f / 9.0f;
    float best = 1e9f;
    *cols = 2; *rows = n == 2 ? 1 : 2;
    for (int c = 1; c <= n; ++c)
        for (int r = 1; r <= n; ++r) {
            if (c * r < n || (c - 1) * r >= n || c * (r - 1) >= n) continue;   // (no empty row or column)
            const float a = ((float)W / c) / ((float)H / r), q = 4.0f / 3.0f;
            // wider than 16:9: bars (dear); 4:3..16:9: fills, nearly free; narrower: the view tall and thin, costing
            // more as it goes (two side by side on a 4:3 window, 0.67, is fine); narrower than 1:2 a lot
            float cost = a > ws ? 2.0f * std::log(a / ws) : a >= q ? 0.2f * std::log(ws / a) : 0.2f * std::log(ws / q) + 0.8f * std::log(q / a);
            if (a < 0.5f) cost += 3.0f * std::log(0.5f / a);
            if (c * r > n) cost += 0.3f;
            if (cost < best - 1e-4f) { best = cost; *cols = c; *rows = r; }
        }
}
// The parts meet; a black line between them is drawn over them after (split_lines),
// broken where the shared corner map sits over it (the pictures carry on under the
// see-through map, no black stripe through it)
void split_rects(int n, int W, int H, int r[4][4]) {
    int cols = 2, rows = 1;
    split_layout(std::clamp(n, 2, 4), W, H, &cols, &rows);
    for (int i = 0; i < 4; ++i) {
        const int c = i % cols, rw = i / cols;
        const int x0 = W * c / cols, x1 = W * (c + 1) / cols, y0 = H * rw / rows, y1 = H * (rw + 1) / rows;
        r[i][0] = x0; r[i][1] = y0; r[i][2] = x1 - x0; r[i][3] = y1 - y0;
        if (i >= cols * rows) r[i][2] = r[i][3] = 0;
    }
}

bool coop_msg_shade(uint32_t bldcnt, uint32_t bldy, float rgba[4]) {
    const uint32_t eff = (bldcnt >> 6) & 3;   // (2 brighten: toward white; 3 darken: toward black -- by evy / 16)
    const float k = std::min(bldy & 31u, 16u) / 16.0f;
    if ((eff != 2 && eff != 3) || k <= 0) return false;
    const float c = eff == 2 ? 1.0f : 0.0f;
    rgba[0] = rgba[1] = rgba[2] = c;
    rgba[3] = k;
    return true;
}

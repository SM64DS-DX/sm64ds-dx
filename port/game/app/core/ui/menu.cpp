// The in-game menu: Escape or the controller's Home button opens it over the game (which pauses), as in the Switch
// ports. Tabs of rows, each row an option from settings.h; changes apply at once and are saved. keyboard: Up/Down row,
// Left/Right value, Q/E or Tab tab, Return next value, Escape close controller: D-pad / left stick likewise, L/R tab, A
// next value, B or Home close The panel is drawn through plat::Canvas into pixels when it changes; the renderer uploads
// them and lays them over the window (renderer/metal/menu_texture.mm).
#include "core/ui/menu.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "core/input/remap.h"
#include "core/settings/settings.h"
#include "core/ui/i18n.h"
#include "platform/platform.h"

namespace {
bool g_open, g_dirty = true;
int g_tab, g_row, g_top;   // g_top: the first row shown (the list scrolls to keep g_row in view)
std::unique_ptr<plat::Canvas> g_canvas;
const std::vector<uint32_t> *g_px;   // the panel as last drawn
constexpr int kW = 1100, kH = 800;   // the panel, in texture pixels

int row_min(const SettingRow &r) { return r.values.empty() ? r.lo : r.lo; }
int row_max(const SettingRow &r) { return r.values.empty() ? r.hi : r.lo + (int)(r.order.empty() ? r.values.size() : r.order.size()) - 1; }
std::string row_text(const SettingRow &r) {
    const int v = *r.value;
    if (r.values.empty()) return std::to_string(v);
    return v >= 0 && v < (int)r.values.size() ? i18n::tr(r.values[v]) : "?";   // (the game's language: i18n)
}

void change(int delta, bool wrap) {
    SettingRow &r = settings_tabs()[g_tab].rows[g_row];
    const int lo = row_min(r), hi = row_max(r);
    // stepping by place in the menu's order (r.order: the values' order on screen, when not their numbers')
    auto at = [&](int p) { return r.order.empty() ? p : r.order[p - lo]; };
    int p = *r.value;
    if (!r.order.empty()) {   // (a value not in the order -- Preset's Custom, Ray tracing's Mixed -- steps to the next one
        //  by number that is: right the first above it (else the first), left the last below it (else the last))
        p = -1;
        for (int i = 0; i < (int)r.order.size(); ++i) if (r.order[i] == *r.value) p = lo + i;
        if (p < 0) {
            p = delta > 0 ? lo - 1 : hi + 1;
            if (delta > 0) { for (int i = (int)r.order.size() - 1; i >= 0; --i) if (r.order[i] > *r.value) p = lo + i - 1; }
            else for (int i = 0; i < (int)r.order.size(); ++i) if (r.order[i] < *r.value) p = lo + i + 1;
        }
    }
    int v = *r.value;
    for (int tries = hi - lo + 1; tries > 0; --tries) {   // stepping past what this computer cannot do (setting_note)
        p += delta;
        if (p > hi) p = wrap ? lo : hi;
        if (p < lo) p = wrap ? hi : lo;
        v = at(p);
        bool blocked = false;
        setting_note(r, v, &blocked);
        if (!blocked) break;
        if (!wrap && (p == hi || p == lo)) { v = *r.value; break; }
    }
    { bool blocked = false; setting_note(r, v, &blocked); if (blocked) v = *r.value; }
    if (v == *r.value) return;
    *r.value = v;
    settings_changed(r.key);   // (saved; Quality carried into its rows, or turned to Custom)
    g_dirty = true;
}

using plat::gray;
using plat::gray22;
using plat::rgb;
using plat::white;

void draw_text(const std::string &s, double x, double y, double size, plat::Rgba c, bool bold = false, bool right = false) {
    double w, h;
    g_canvas->text_size(s, size, bold, w, h);
    g_canvas->text(s, right ? x - w : x, kH - y - h, size, c, bold);
}

// a wrapped text's size, made smaller (to 14) while it would not fit its box -- the longer languages' help (i18n)
double fit_size(const std::string &s, double bw, double bh, double size) {
    for (; size > 14; size -= 1) {
        double w, h;
        g_canvas->text_size(s, size, false, w, h);
        const double lines = std::ceil(w * 1.1 / bw);   // (a margin for the breaks between words)
        if (lines * h <= bh) break;
    }
    return size;
}


// ---- the pages under Controls: Change buttons, Sticks (core/input/remap.h) ----------------------------------------
enum Page { kNoPage, kButtons, kSticks };
Page g_page = kNoPage;
int g_prow;                        // the page's selected row
struct PagePad { plat::Pad pad; std::string name; remap::Setup *setup; uint32_t held; };   // held: its movable buttons down (bits)
std::vector<PagePad> g_pads;       // the controllers connected
plat::Pad g_menu_pad;              // the menu's own, in hand (0 none)
plat::Pad g_setup_pad;             // the one being set up (0: the keyboard; on Sticks none)
int g_capture = -1;                // the DS button waiting for a press (-1 none)
double g_capture_at;
float g_sticks[4];                 // the sticks of the one being set up, as they are (the tester)
std::string g_page_note;           // a line for the page (a press from another controller...)
const PagePad *setup_pad() {
    for (const PagePad &p : g_pads) if (p.pad == g_setup_pad) return &p;
    return nullptr;
}
remap::Setup *setup() { const PagePad *p = setup_pad(); return p ? p->setup : nullptr; }
bool letters_row() { return setup() && remap::has_letters(setup()->kind); }   // Change buttons: a "Face buttons" row

struct PageRow { std::string label, value, help; };
PageRow pad_row() {   // both pages' first row: which controller
    const PagePad *p = setup_pad();
    const char *help = !p ? g_page == kButtons ? "The controller or keyboard to set up." : "Connect a controller to set up its sticks."
                     : p->setup->own() ? "The controller to set up. It keeps its own buttons and sticks, whoever plays with it."
                                       : "The controller to set up. It can't be told apart from others of its kind, so they share one set-up.";
    return {i18n::tr("Controller"), p ? p->name : i18n::tr(g_page == kButtons ? "Keyboard" : "No controller"), i18n::tr(help)};
}
void next_pad(int delta) {   // the pads, then (Change buttons) the keyboard, round
    std::vector<plat::Pad> v;
    for (const PagePad &p : g_pads) v.push_back(p.pad);
    if (g_page == kButtons || v.empty()) v.push_back(0);
    const int n = (int)v.size(), at = (int)(std::find(v.begin(), v.end(), g_setup_pad) - v.begin());
    g_setup_pad = v[((at < n ? at : 0) + delta + n) % n];
}
std::vector<PageRow> page_rows() {
    std::vector<PageRow> v;
    auto pct = [](int n) { return std::to_string(n) + "%"; };
    if (g_page == kButtons) {
        const remap::Setup *s = setup();
        v.push_back(pad_row());
        if (letters_row())
            v.push_back({i18n::tr("Face buttons"), i18n::tr(remap::face_by_letters(*s) ? "By their letters" : "As on the DS"),
                         i18n::tr("As on the DS: the right button is A, the bottom one B, as on a DS. By their letters: the button marked A is A.")});
        for (int a = 0; a < remap::kActions; ++a) {
            std::string val;
            if (!s) val = i18n::tr(remap::key_of(a).name.c_str());
            else val = i18n::tr(remap::pad_button_label(s->kind, remap::pad_button_of(*s, a)));
            if (g_capture == a) val = i18n::tr(!s ? "Press a key..." : "Press a button...");
            v.push_back({i18n::tr(remap::action_label(a)), val,
                         i18n::tr(!s ? "Press A or Return, then the key for this DS button. Escape cancels."
                                                              : "Press A, then the button for this DS button. Wait 5 seconds to cancel.")});
        }
        v.push_back({i18n::tr("Reset to default"), i18n::tr("Reset"), i18n::tr(s ? "This controller's buttons as they were at the start." : "The keyboard's keys as they were at the start.")});
    } else if (g_page == kSticks) {
        v.push_back(pad_row());
        for (int i = 0; setup() && i < 2; ++i) {
            const remap::Stick s = setup()->stick[i];
            const char *side = i ? "Right stick" : "Left stick";
            v.push_back({std::string(i18n::tr(side)) + ": " + i18n::tr("dead zone"), pct(s.dead),
                         i18n::tr("How far the stick moves before anything happens. Raise it if the character or camera drifts on its own.")});
            v.push_back({std::string(i18n::tr(side)) + ": " + i18n::tr("full speed at"), pct(s.full),
                         i18n::tr("How far you push for full speed. Lower it if a worn stick never reaches the edge.")});
            v.push_back({std::string(i18n::tr(side)) + ": " + i18n::tr("response"), i18n::tr(s.curve ? "Precise" : "Linear"),
                         i18n::tr("Linear: speed follows the stick. Precise: finer control near the middle, for careful steps; full speed is the same.")});
        }
        if (setup()) v.push_back({i18n::tr("Reset to default"), i18n::tr("Reset"), i18n::tr("Both sticks as they were at the start.")});
    }
    return v;
}
int page_action_row(int row) {   // Change buttons: the DS button on this row (-1 none)
    const int first = letters_row() ? 2 : 1;
    return g_page == kButtons && row >= first && row < first + remap::kActions ? row - first : -1;
}
void page_change(int delta, bool next) {
    const int n = (int)page_rows().size();
    if (g_page == kButtons) {
        const int a = page_action_row(g_prow);
        if (g_prow == 0) {
            next_pad(delta);
            g_page_note.clear();
        } else if (g_prow == 1 && letters_row()) {
            remap::set_face_by_letters(*setup(), !remap::face_by_letters(*setup()));
        } else if (a >= 0 && next) {
            g_capture = a;
            g_capture_at = plat::now();
            g_page_note.clear();
        } else if (g_prow == n - 1 && next) {
            if (setup()) remap::reset_buttons(*setup());
            else remap::reset_keys();
        }
    } else if (g_page == kSticks) {
        if (g_prow == 0) { next_pad(delta); return; }
        if (!setup()) return;
        if (g_prow == n - 1) { if (next) for (int i = 0; i < 2; ++i) remap::set_stick(*setup(), i, remap::stick_default(i)); return; }
        const int i = (g_prow - 1) / 3, part = (g_prow - 1) % 3;
        remap::Stick s = setup()->stick[i];
        if (part == 0) s.dead = std::clamp(s.dead + delta, 0, 30);
        if (part == 1) s.full = std::clamp(s.full + delta, 50, 100);
        if (part == 2) s.curve = !s.curve;
        remap::set_stick(*setup(), i, s);
    }
}
void draw_disc(double cx, double cy_top, double r, plat::Rgba c) {
    g_canvas->fill_round_rect(cx - r, kH - cy_top - r, 2 * r, 2 * r, r, c);
}
void draw_tester() {
    constexpr double R = 92, cy = 318;
    for (int i = 0; i < 2; ++i) {
        const double cx = i ? 968 : 758;
        const remap::Stick s = setup() ? setup()->stick[i] : remap::stick_default(i);
        const float x = g_sticks[i * 2], y = g_sticks[i * 2 + 1], r = std::min(1.0f, std::hypot(x, y));
        draw_text(i18n::tr(i ? "Right stick" : "Left stick"), cx - R, cy - R - 40, 19, gray22(0.85), true);
        draw_disc(cx, cy, R, rgb(0.33, 0.27, 0.10, 1));                       // past full speed
        draw_disc(cx, cy, R * s.full / 100.0, rgb(0.12, 0.20, 0.16, 1));     // between: the speed follows the stick
        if (s.dead) draw_disc(cx, cy, R * s.dead / 100.0, rgb(0.32, 0.12, 0.12, 1));   // the dead zone
        g_canvas->fill_round_rect(cx - R, kH - cy - 0.5, 2 * R, 1, 0, gray(1, 0.14));
        g_canvas->fill_round_rect(cx - 0.5, kH - cy - R, 1, 2 * R, 0, gray(1, 0.14));
        if (setup()) draw_disc(cx + x * R, cy - y * R, 8, white());
        const int out = (int)std::lround(remap::stick_out(s, r) * 100);
        draw_text(setup() ? std::string(i18n::tr("Output")) + " " + std::to_string(out) + "%" : i18n::tr("No controller"), cx - R, cy + R + 12, 18,
                  out >= 100 ? rgb(1, 0.82, 0.3, 1) : gray22(0.75));
    }
    // the key
    double ky = 500;
    const std::pair<plat::Rgba, const char *> key[3] = {{rgb(0.32, 0.12, 0.12, 1), "Dead zone"},
                                                       {rgb(0.12, 0.20, 0.16, 1), "Speed follows the stick"},
                                                       {rgb(0.33, 0.27, 0.10, 1), "Full speed"}};
    for (const auto &[c, name] : key) {
        g_canvas->fill_round_rect(676, kH - ky - 16, 16, 16, 4, c);
        draw_text(i18n::tr(name), 702, ky - 3, 17, gray22(0.7));
        ky += 30;
    }
}
void draw_page() {
    const char *title = g_page == kButtons ? "Change buttons" : "Sticks";
    draw_text(std::string(i18n::tr("Controls")) + "  ›  " + i18n::tr(title), 44, 94, 22, white(), true);
    const auto rows = page_rows();
    const double right = g_page == kSticks ? 640 : kW - 52;
    constexpr int kHelpTop = 128;
    const int fit = (kH - kHelpTop - 160) / 45;
    if (g_prow < g_top) g_top = g_prow;
    if (g_prow >= g_top + fit) g_top = g_prow - fit + 1;
    g_top = std::max(0, std::min(g_top, std::max(0, (int)rows.size() - fit)));
    double y = 160;
    for (int i = g_top; i < std::min((int)rows.size(), g_top + fit); ++i) {
        const bool sel = i == g_prow;
        if (sel) g_canvas->fill_round_rect(28, kH - y - 46, right + 24 - 28, 44, 12, gray(1, 0.10));
        draw_text(rows[i].label, 52, y + 8, 21, sel ? white() : gray22(0.82));
        std::string v = rows[i].value;
        if (sel && g_capture < 0) v = "‹  " + v + "  ›";
        draw_text(v, right, y + 8, 21, sel ? rgb(1, 0.82, 0.3, 1) : gray22(0.75), sel, true);
        y += 45;
    }
    if (g_page == kSticks) draw_tester();
    g_canvas->fill_rect_copy(28, kHelpTop - 2, kW - 56, 1, gray(1, 0.08));
    const std::string help = g_prow < (int)rows.size() ? rows[g_prow].help : "";
    g_canvas->text_box(help, 44, g_page_note.empty() ? 40 : 78, kW - 88, g_page_note.empty() ? 80 : 46,
                       fit_size(help, kW - 88, g_page_note.empty() ? 80 : 46, 18), gray22(0.72));
    if (!g_page_note.empty()) g_canvas->text_box(g_page_note, 44, 34, kW - 88, 44, fit_size(g_page_note, kW - 88, 44, 17), rgb(1, 0.75, 0.35, 1));
    draw_text(i18n::tr("↑↓ choose   ←→ change   A select   B back"), 44, kH - 30, 15, gray22(0.5));
}

void redraw() {
    if (!g_canvas) g_canvas = plat::make_canvas();
    g_canvas->begin(kW, kH);

    // the panel
    g_canvas->fill_round_rect(0, 0, kW, kH, 28, rgb(0.07, 0.08, 0.11, 0.94));
    draw_text("SM64DS DX", 44, 34, 30, white(), true);
    draw_text(i18n::tr("Settings"), kW - 44, 40, 22, gray22(0.6), false, true);

    if (g_page != kNoPage) {
        draw_page();
        g_px = &g_canvas->end();
        g_dirty = false;
        return;
    }

    // tabs
    // (eight tabs: the padding, then the type, narrowed until the row fits the panel)
    auto &tabs = settings_tabs();
    double fs = 22, pad = 36, gap = 10;
    auto name_w = [&](const char *name) { double w, h; g_canvas->text_size(i18n::tr(name), fs, true, w, h); return w; };
    auto row_w = [&] {
        double t = 0;
        for (const SettingTab &tb : tabs) t += name_w(tb.name) + pad + gap;
        return t - gap;
    };
    while (row_w() > kW - 88 && pad > 24) { pad -= 2; gap = std::max<double>(4, gap - 1); }
    while (row_w() > kW - 88 && fs > 16) fs -= 1;
    double tx = 44;
    for (int i = 0; i < (int)tabs.size(); ++i) {
        const double w = name_w(tabs[i].name) + pad;
        if (i == g_tab) g_canvas->fill_round_rect(tx, kH - 132, w, 44, 22, rgb(0.95, 0.26, 0.21, 1));
        draw_text(i18n::tr(tabs[i].name), tx + pad / 2, 94 + (22 - fs) / 2, fs, i == g_tab ? white() : gray22(0.7), true);
        tx += w + gap;
    }

    // rows: as many as fit above the help (Display and Graphics have more -- the list scrolls)
    const auto &rows = tabs[g_tab].rows;
    constexpr int kHelpTop = 128;                 // the help area: from the panel's foot to here
    const int fit = (kH - kHelpTop - 160) / 45;
    if (g_row < g_top) g_top = g_row;
    if (g_row >= g_top + fit) g_top = g_row - fit + 1;
    g_top = std::max(0, std::min(g_top, std::max(0, (int)rows.size() - fit)));
    const plat::Rgba more = gray22(0.55);
    if (g_top > 0) draw_text("\u25B2", kW / 2 - 8, 136, 16, more);
    if (g_top + fit < (int)rows.size()) draw_text("\u25BC", kW / 2 - 8, 160 + fit * 45 - 2, 16, more);
    double y = 160;
    for (int i = g_top; i < std::min((int)rows.size(), g_top + fit); ++i) {
        const bool sel = i == g_row;
        if (sel) g_canvas->fill_round_rect(28, kH - y - 46, kW - 56, 44, 12, gray(1, 0.10));
        bool none = rows[i].values.size() > 1 && std::string(rows[i].values[0]).rfind("Off", 0) == 0;   // every value but off greyed out here: the row is dim (Shadows' DS blobs stay a choice)
        for (int k = 1; k < (int)rows[i].values.size() && none; ++k) { bool b = false; setting_note(rows[i], k, &b); none = b; }
        draw_text(i18n::tr(rows[i].label), 52, y + 8, 21, none ? gray22(0.45) : sel ? white() : gray22(0.82));
        std::string v = none ? i18n::tr("Not supported") : row_text(rows[i]);
        if (sel) v = "\u2039  " + v + "  \u203A";
        draw_text(v, kW - 52, y + 8, 21, sel ? rgb(1, 0.82, 0.3, 1) : gray22(0.75), sel, true);
        y += 45;
    }

    // help for the selected row, and the keys
    g_canvas->fill_rect_copy(28, kHelpTop - 2, kW - 56, 1, gray(1, 0.08));
    // what this Mac cannot do (or does slowly) with the row: the first value with a note, from the chosen one
    const char *note = setting_note(rows[g_row], *rows[g_row].value);
    for (int k = 1; !note && k < (int)rows[g_row].values.size(); ++k) note = setting_note(rows[g_row], k);
    // (the help's two lines over the note's, in amber -- the keys' line below both)
    const std::string help = i18n::tr(rows[g_row].help);
    g_canvas->text_box(help, 44, note ? 78 : 40, kW - 88, note ? 46 : 80, fit_size(help, kW - 88, note ? 46 : 80, 18), gray22(0.72));
    if (note) g_canvas->text_box(i18n::tr(note), 44, 34, kW - 88, 44, fit_size(i18n::tr(note), kW - 88, 44, 17), rgb(1, 0.75, 0.35, 1));
    draw_text(i18n::tr("\u2191\u2193 choose   \u2190\u2192 change   Q/E or L/R tab   Esc / Home / B close"), 44, kH - 30, 15, gray22(0.5));

    g_px = &g_canvas->end();
    g_dirty = false;
}
}  // namespace

bool menu_open() { return g_open; }
void menu_toggle() { g_open = !g_open; g_capture = -1; g_dirty = true; }

const uint32_t *menu_pixels(bool *changed) {
    if (changed) *changed = false;
    if (!g_open) return nullptr;
    if (g_dirty || !g_px) {
        redraw();
        if (changed) *changed = true;
    }
    return g_px->data();
}
int menu_width() { return kW; }
int menu_height() { return kH; }

void menu_action(MenuAction a) {
    if (g_page != kNoPage) {
        g_dirty = true;
        if (g_capture >= 0) {   // waiting for a press: B, Escape or Home only cancel (menu_capture_cancel)
            if (a == MenuAction::Close) g_capture = -1;
            return;
        }
        const int n = (int)page_rows().size();
        switch (a) {
        case MenuAction::Up: g_prow = (g_prow + n - 1) % n; break;
        case MenuAction::Down: g_prow = (g_prow + 1) % n; break;
        case MenuAction::Left: page_change(-1, false); break;
        case MenuAction::Right: page_change(+1, false); break;
        case MenuAction::Next: page_change(+1, true); break;
        case MenuAction::Close: case MenuAction::TabPrev: case MenuAction::TabNext:
            g_page = kNoPage; g_top = 0; g_page_note.clear(); break;   // (back to Controls)
        }
        g_prow = std::min(g_prow, (int)page_rows().size() - 1);
        return;
    }
    auto &tabs = settings_tabs();
    {   // Controls' two pages open from their rows
        const std::string key = tabs[g_tab].rows[g_row].key;
        if ((key == "ctl_buttons" || key == "ctl_sticks") && (a == MenuAction::Next || a == MenuAction::Left || a == MenuAction::Right)) {
            g_page = key == "ctl_buttons" ? kButtons : kSticks;
            g_prow = 0; g_top = 0; g_capture = -1; g_page_note.clear();
            g_setup_pad = g_menu_pad;   // (the one in hand)
            g_dirty = true;
            return;
        }
    }
    switch (a) {
    case MenuAction::Up: g_row = (g_row + (int)tabs[g_tab].rows.size() - 1) % (int)tabs[g_tab].rows.size(); break;
    case MenuAction::Down: g_row = (g_row + 1) % (int)tabs[g_tab].rows.size(); break;
    case MenuAction::Left: change(-1, false); break;
    case MenuAction::Right: change(+1, false); break;
    case MenuAction::Next: change(+1, true); break;
    case MenuAction::TabPrev: g_tab = (g_tab + (int)tabs.size() - 1) % (int)tabs.size(); g_row = 0; break;
    case MenuAction::TabNext: g_tab = (g_tab + 1) % (int)tabs.size(); g_row = 0; break;
    case MenuAction::Close: g_open = false; break;
    }
    g_dirty = true;
}

bool menu_pad(plat::Pad in_hand) {
    const bool capturing = menu_capturing_pad();
    // the controllers connected; two of a name numbered
    const std::vector<PagePad> was = std::move(g_pads);
    g_pads.clear();
    for (plat::Pad p : plat::pads()) g_pads.push_back({p, plat::pad_vendor(p, ""), &remap::setup_of(p), 0});
    std::vector<std::string> names;
    for (PagePad &p : g_pads) {
        if (p.name.empty()) p.name = i18n::tr(remap::kind_label(p.setup->kind));
        names.push_back(p.name);
    }
    for (size_t i = 0; i < names.size(); ++i)
        if (std::count(names.begin(), names.end(), names[i]) > 1)
            g_pads[i].name += " " + std::to_string(std::count(names.begin(), names.begin() + (long)i + 1, names[i]));
    bool changed = g_pads.size() != was.size();
    for (size_t i = 0; !changed && i < was.size(); ++i) changed = g_pads[i].pad != was[i].pad;
    // the page goes to a controller picked up, and leaves one unplugged
    if (in_hand != g_menu_pad) {
        g_menu_pad = in_hand;
        if (in_hand && !capturing) { g_setup_pad = in_hand; changed = true; }
    }
    if (g_setup_pad && !setup_pad()) { g_setup_pad = in_hand; g_capture = -1; changed = true; }
    if (!g_setup_pad && g_page == kSticks && in_hand) { g_setup_pad = in_hand; changed = true; }   // (Sticks: the first one connected)
    if (changed && g_page != kNoPage) {
        g_prow = std::min(g_prow, (int)page_rows().size() - 1);
        g_page_note.clear();
        g_dirty = true;
    }
    float st[4] = {};
    for (PagePad &p : g_pads) {
        plat::PadState s;
        if (!plat::pad_state(p.pad, s)) continue;
        for (int b = 0; b < plat::pb_count; ++b) if (s.pressed[b] && remap::pad_movable(b)) p.held |= 1u << b;
        if (p.pad == g_setup_pad) { st[0] = s.lx; st[1] = s.ly; st[2] = s.rx; st[3] = s.ry; }
        if (g_capture < 0 || !capturing) continue;
        // Change buttons: the next button pressed on it is the one (a press: not held the time before)
        uint32_t before = ~0u;
        for (const PagePad &w : was) if (w.pad == p.pad) before = w.held;
        const uint32_t fresh = p.held & ~before;
        if (!fresh || (p.pad != g_setup_pad && p.pad != in_hand)) continue;
        if (p.pad == g_setup_pad) remap::set_pad_button(*p.setup, g_capture, __builtin_ctz(fresh));
        else g_page_note = i18n::tr("That was a different controller. Change \"Controller\" above to set up that one.");
        g_capture = -1;
        g_dirty = true;
    }
    bool moved = false;
    for (int i = 0; i < 4; ++i) moved |= std::fabs(st[i] - g_sticks[i]) > 0.003f;
    std::copy(st, st + 4, g_sticks);
    if (g_open && g_page == kSticks && moved) g_dirty = true;
    if (g_capture >= 0 && plat::now() - g_capture_at > 5.0) { g_capture = -1; g_dirty = true; }   // (nothing pressed: cancelled)
    return capturing;
}
bool menu_capturing_pad() { return g_open && g_page == kButtons && g_capture >= 0 && g_setup_pad; }
bool menu_capturing_key() { return g_open && g_page == kButtons && g_capture >= 0 && !g_setup_pad; }
void menu_capture_cancel() { g_capture = -1; g_dirty = true; }
void menu_key_captured(int code, uint32_t ch, const char *name) {
    if (!menu_capturing_key()) return;
    remap::Key k;
    const bool typed = ch == 13 || ch == 127 || ch == 8 || ch == 9 || ch == 32 || (ch > 32 && ch < 0xF700) || (ch >= 0xF704 && ch <= 0xF70F);
    if (typed) k.ch = ch == 8 ? 127 : ch;
    else { k.code = code; k.name = name ? name : ""; }
    remap::set_key(g_capture, k);
    g_capture = -1;
    g_dirty = true;
}

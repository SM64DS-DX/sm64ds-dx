// The 2D composed layer by layer (c2d_*.slang, #included): each screen's layers -- BG0-3 and the sprites over each
// pixel, as ntr::TileRefs has them (tiles2d's layer maps) -- drawn one over another in the DS's order into two pictures
// the size of the screen's box in the window, by the GPU's blending: `lo`, what lies beneath the 3D (the backdrop, the
// layers of lower priority than it), and `hi`, premultiplied, what lies over it. quad_fs lays hi over the high-res 3D
// over lo. Each layer is its upscaled art with its own transparency, or where it has none its DS colours; each with
// what the game does to it, at full precision, over everything drawn beneath (twod_common's layer_fx).
#include "../../shader_types.h"
import samplers;

ConstantBuffer<C2DParams> c : register(b0);
struct Affine { float4 v[40]; };   // (each affine layer's matrix: TileRefs::affine)
ConstantBuffer<Affine> aff : register(b1);
Texture2D<float4> tex : register(t0);                // the DS's picture (ntr's fb: alpha 0 where the 3D is on top)
Texture2D<float4> big : register(t1);                // ... at 4x (scale4x_kernel; Smooth)
Texture2D<uint16_t4> map : register(t2);             // the summary (tiles2d: z 0x200 art, 0x900 256-colour art the pack lacks)
Texture2D<uint16_t4> zone : register(t3);            // TileRefs::zone (the HUD's counters drawn out; the corner map's backdrop)
Texture2D<float4> atlas : register(t4);
Texture2D<float4> patlas : register(t5);
Texture2D<uint16_t4> paltex : register(t6);
Texture2DArray<uint16_t4> lmap : register(t7);       // each layer's tiles resolved, a slice a slot (8: the whole-sprite replacements)
Texture2DArray<uint> llay : register(t8);            // each layer's TileRefs::lay
Texture2D<uint> lpix : register(t9);                 // TileRefs::pix (tiles2d's bit 14: art here)
Texture2D<float4> wpx : register(t10);               // the margins' own pixels (ntr::WideMargins::px)
Texture2D<float4> sky : register(t11);               // the picture layer's smooth sky per DS pixel (c2d_sky_fs)
Texture2D<float4> skyart : register(t12);            // the change to its art smoothing the sky's dither, 4 x (c2d_skyart_fs)
Texture2D<float4> skyres : register(t13);            // its art at 4 x round the sky (c2d_skyres_fs), for c2d_skyart_fs
Texture2D<uint16_t4> objt : register(t14);           // the turned sprites drawn whole (tiles2d's obj_px; twod_common's obj_art)
Texture2D<float4> fig : register(t15);               // a minigame figure's picture (renderer/metal/figure.mm; at c.fig)
Texture2D<float4> atlas8 : register(t17);            // the 8x art (ui_scoped.json's png8: 64x64 cells; twod_common's art8)

#define TWOD_TILES
#define TWOD_FIG   // (layer_art: the figure, from fig at c.fig)
#include "twod_common.slang"

#define kLX int(c.opt.w)   // (the layer maps' column of the screen's x 0: the margins' columns before it)

#ifndef C2D_FX
struct C2DOut { float4 lo : SV_Target0; float4 hi : SV_Target1; };
#else
// The 2D effects' builds (c2d_base_fx_fs, c2d_layer_fx_fs; core/scene/fx2d.h): the same passes, each layer's art in its
// effects' look, and two more pictures -- em, the shared emissive buffer (premultiplied: a marked layer's light, which a
// layer over it hides as it hides the layer), and keep (r: the share of the pixel that is a kept layer's: the bloom's
// halo and the scene's looks stay off it)
#include "fx2d_common.slang"
struct C2DOut { float4 lo : SV_Target0; float4 hi : SV_Target1; float4 em : SV_Target2; float4 keep : SV_Target3; };
ConstantBuffer<Fx2DParams> fx2 : register(b3);
Texture2DArray<uint> lfx : register(t16);   // (flags 1) each pixel's local group in each slot (9: the DS's own picture)
// The groups that apply to one layer slot at a layer-map pixel, in their order: the scene's, the layer's, the pixel's
// own (a region's or a sprite's) -- a group with override leaves out those before it; a kept one (layer's or pixel's)
// the scene's. Each grades (linear light) on top of the one before; their emissions add; keep if any keeps.
struct Fx2Use { uint gs, gl, gk; };
Fx2Use fx2_use(uint slot, int2 px) {
    Fx2Use u;
    u.gs = fx2.layer[10];
    u.gl = fx2.layer[slot];
    u.gk = (fx2.flags & 1) != 0 ? lfx.Load(int4(px, int(slot), 0)) & 15 : 0;
    if (u.gk != 0 && (fx2.g[u.gk].flags & 2) != 0) { u.gs = 0; u.gl = 0; }
    if (u.gl != 0 && (fx2.g[u.gl].flags & 2) != 0) u.gs = 0;
    if (((u.gk != 0 ? fx2.g[u.gk].flags : 0) | (u.gl != 0 ? fx2.g[u.gl].flags : 0)) & 4) u.gs = 0;
    return u;
}
bool fx2_none(Fx2Use u) { return u.gs == 0 && u.gl == 0 && u.gk == 0; }
// a straight colour graded by the groups (unchanged when none grades)
float3 fx2_grade(float3 c, Fx2Use u) {
    if (((fx2.g[u.gs].flags | fx2.g[u.gl].flags | fx2.g[u.gk].flags) & 1) == 0) return c;
    float3 l = fx2_lin(c);
    if ((fx2.g[u.gs].flags & 1) != 0) l = fx2_look(l, fx2.g[u.gs].grade, fx2.g[u.gs].sat);
    if ((fx2.g[u.gl].flags & 1) != 0) l = fx2_look(l, fx2.g[u.gl].grade, fx2.g[u.gl].sat);
    if ((fx2.g[u.gk].flags & 1) != 0) l = fx2_look(l, fx2.g[u.gk].grade, fx2.g[u.gk].sat);
    return fx2_srgb(l);
}
float4 fx2_grade_pm(float4 t, Fx2Use u) {   // premultiplied
    if (t.a < 1e-4) return t;
    return float4(fx2_grade(t.rgb / t.a, u) * t.a, t.a);
}
// what the drawn pixel o (premultiplied, as laid on) gives the emissive buffer and the keep mask: its linear light by
// the groups' emissions, its coverage (a layer over a marked one hides it there, as it hides its colour). The keep
// mask: r keep, g the drop shadow it casts (opacity x coverage: blurred and offset, the shadow), b a caster's coverage
// (no shadow on the caster itself)
void fx2_out(float4 o, Fx2Use u, inout C2DOut r) {
    const float3 w = fx2.g[u.gs].emit.rgb + fx2.g[u.gl].emit.rgb + fx2.g[u.gk].emit.rgb;
    const float keep = ((fx2.g[u.gl].flags | fx2.g[u.gk].flags) & 4) != 0 ? 1.0 : 0.0;
    const float shade = saturate(max(fx2.g[u.gs].shade, max(fx2.g[u.gl].shade, fx2.g[u.gk].shade)));
    float3 e = float3(0);
    if (o.a > 1e-4 && any(w > float3(0))) e = fx2_lin(o.rgb / o.a) * w * o.a;
    r.em = float4(e, o.a);
    r.keep = float4(keep * o.a, shade * o.a, shade > 0.0 ? o.a : 0.0, o.a);
}
#endif

// this picture pixel's place on the DS's screen (DS pixels; the margins' x -kLX..-1 and 256..255 + kLX), and its quad uv
float2 c2d_uv2(float4 pos) {
    const float2 o = c.org.xy + pos.xy * c.org.z;   // (the window's pixel)
    const float2 uv = (o - c.box.xy) / c.box.zw;
    return float2((uv.x - 0.5) / c.opt.x + 0.5, uv.y / c.opt.y);
}
// the point drawn at dp: on the screen, or a margin whose layers are drawn -- the picture's edge pixels (the box aligned
// to the window's, a part of a pixel past the DS's edge) take the edge's own, as the screen's own picture is read
// clamped (clear there, the corner map's first row came out dark)
float2 c2d_clamp(float2 dp) {
    const float x0 = (c.flags & 1) != 0 ? -c.opt.w : 0.0;
    return float2(clamp(dp.x, x0, 255.999 - x0), clamp(dp.y, 0.0, 191.999));
}
int2 c2d_lim() { return int2(int(c.size.x) - 1, 191); }
// the smooth sky at the layer maps' point p (alpha 0: none here) -- filtered between its pixels, its colour the sky's own
// where it meets pixels with none (those are clear, black: filtered as they are, the colour there half dark, and the
// art turned to it drew a dark line round every patch that is not sky -- Pinball's baize, round its pegs)
float4 c2d_sky(float2 p) {
    if ((c.flags & 8) == 0) return float4(0);
    const float4 s = sky.SampleLevel(s_linear, p / c.size.xy, 0);
    return s.a > 1e-3 ? float4(s.rgb / s.a, s.a) : float4(0);
}

// The room between a minigame's two screens (renderer/metal/mg_gap.mm), where the game has no scenery of its own: each
// screen's, carried on past its edge -- folded back on itself, so it joins there -- and one eased into the other down it.
// world: x the room's DS rows, y / z how many rows of the top / bottom screen are carried on (folded again past them),
// w half a texel in DS rows; edge: x, y where the top one starts and ends giving way, as shares of the way down; z 1:
// Pinball's board -- what its rows are made of is in the picture (rt mg_gap_games.cpp board_rows); 2: Trampoline's city (city); 3: the wipe.
import samplers;
#include "../shader_types.h"
struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
ConstantBuffer<QuadParams> q : register(b0);
Texture2D<float4> screens : register(t0);   // (both screens' scenery alone, the top one over the bottom)

float fold(float x, float d) { const float m = fmod(x, 2 * d); return m > d ? 2 * d - m : m; }

// how far p is outside a star like the board's (point up, its tips r from the middle), in DS pixels: negative inside
float star(float2 p, float r) {
    const float2 k1 = float2(0.809016994, -0.587785252), k2 = float2(-k1.x, k1.y);   // (iq's five-pointed star)
    p.x = abs(p.x);
    p.y = -p.y;
    p -= 2 * max(dot(k1, p), 0) * k1;
    p -= 2 * max(dot(k2, p), 0) * k2;
    p.x = abs(p.x);
    p.y -= r;
    const float2 ba = 0.5 * float2(-k1.y, k1.x) - float2(0, 1);
    const float h = clamp(dot(p, ba) / dot(ba, ba), 0, r);
    return length(p - ba * h) * sign(p.y * ba.x - p.x * ba.y);
}

// the picture at a DS column and row, kept inside the 8 rows from y0 (well in: a tile's art meets the next one's there, and
// these rows' neighbours are not the board's -- a thin light line at each)
float3 at(float x, float y0, float y, float half_px) {
    half_px = max(half_px, 0.35);
    return screens.SampleLevel(s_linear, float2(x / 256, (y0 + clamp(y, half_px, 8 - half_px)) / 384), 0).rgb;
}

// Pinball's board: the two screens' edge rows, clear, each on and on (folded: no step), the top one easing into the bottom
// one. Its own colour (read where it is bare, x 56.5) made to run evenly from one to the other; on it what the cut goes
// through, and stars
float3 board(float x, float down, float half_px) {
    const float TOP = 168, TOP_AS_IS = 184, LOW_AS_IS = 192, LOW = 192 + 16, STAR = 192 + 32, BARE = 56.5;
    const float t = down / 48, up = fmod(down, 16), y = up > 8 ? 16 - up : up;   // (0 at both ends)
    const float3 even = lerp(at(BARE, TOP, 8, half_px), at(BARE, LOW, 0, half_px), t);
    float3 c = lerp(at(x, TOP, 8 - y, half_px) - at(BARE, TOP, 8 - y, half_px), at(x, LOW, y, half_px) - at(BARE, LOW, y, half_px), t) + even;
    if (down < 8) c += at(x, LOW_AS_IS, down, half_px) - at(x, LOW, down, half_px);
    if (down > 40) c += at(x, TOP_AS_IS, down - 40, half_px) - at(x, TOP, down - 40, half_px);
    const float2 p = float2(x, down);
    const float d = min(min(star(p - float2(60, 27), 10.5), star(p - float2(146, 17), 6.6)), star(p - float2(192, 31), 7.5));
    const float3 dark = even + at(164, STAR, 4, half_px) - at(BARE, LOW, 4, half_px);
    return lerp(c, dark, clamp(0.5 - d / (2 * half_px), 0, 1));
}

// Trampoline's city: the 16 rows the DS leaves out, the last of the top screen's picture here, and on a row of bare girders
// and wall in them (edge.w: rt sm64ds_gap_city) as many again as the space is wider
float3 city(float x, float down, float half_px) {
    const bool up = fmod(q.edge.w, 32) >= 16;   // (from the row's end)
    const float at = fmod(q.edge.w, 16), more = q.world.x - 16, u = down - at;
    const bool longer = u >= 0 && u < more;
    float y = 176 + (u < 0 ? down : down - more);
    if (longer) {
        if (!up) {   // (from its middle, down and up about it and on: never its edges, the girders' lines)
            const float quarter = more / (4 * max(ceil(more / 11), 1)), t = fmod(u, 4 * quarter);
            y = 176 + at + (t < quarter ? t : t < 3 * quarter ? 2 * quarter - t : t - 4 * quarter);
        } else {               // (up from its end and down again)
            const float HI = 6, mid = more - 2 * HI, turns = max(ceil(mid / 8), 1);
            y = 176 + at - (mid <= 0 ? min(u, more - u) : u < HI ? u : more - u < HI ? more - u : HI - fold(u - HI, mid / (2 * turns)));
        }
    }
    float col = x * 256;
    if (!up && q.edge.w < 64 && u > -4 && u < more + 4) {   // (its lit windows left out, the wall beside them there: they came again and again)
        if (col >= 48 && col < 56) col -= 8;
        else if (col >= 72 && col < 80) col += 8;
    } else if (fmod(q.edge.w, 64) >= 32 && y < 184) {   // (as the game starts, the dark girder: the DS has it stop short of the red posts, sky between)
        if (col > 15.5 && col < 17.6) col = 15.5;
        else if (col > 239.8 && col < 241.5) col = 241.5;
    }
    return screens.SampleLevel(s_linear, float2(col / 256, clamp(y, half_px, 192 - half_px) / 384), 0).rgb;
}
// ... its last rows easing into the touch screen's first: the same wall and sky are a shade apart there (not where the two
// are different things; the shade about a place, not its grain). As the game starts (32) all of it under the dark girder
// is wall and sky, and the touch screen's first rows are carried up instead -- but for the building whose roof is the
// first of them: the sky beside it there
float3 city_eased(float x, float down, float half_px) {
    if (fmod(q.edge.w, 64) >= 32 && down > 7.2) {
        float col = x * 256;
        const float LEFT = 159.6, RIGHT = 209.2, POST = 192.2, POST_END = 201.2;
        if (col > LEFT && col < POST) col = 2 * LEFT - col;
        else if (col > POST_END && col < RIGHT) col = 2 * RIGHT - col;
        const float y = clamp(fold(q.world.x - down, 7.5), half_px, 8);
        return screens.SampleLevel(s_linear, float2(col / 256, 0.5 + y / 384), 0).rgb;
    }
    float3 step = 0;
    float n = 0.001;
    for (int k = -4; k <= 4; ++k) {
        const float tx = x + k * 1.5 / 256;
        const float3 d = screens.SampleLevel(s_linear, float2(tx, 0.5 + 1.0 / 384), 0).rgb - city(tx, q.world.x - half_px, half_px);
        const float same = 1 - smoothstep(0.08, 0.16, length(d));
        step += d * same;
        n += 1;
    }
    return city(x, down, half_px) + step / n * smoothstep(q.world.x - 20, q.world.x, down);
}

[shader("fragment")]
float4 mg_gap_fs(VOut i) : SV_Target {
    const float down = i.uv.y * q.world.x, half_px = q.world.w;   // (half a texel, in DS rows: never the other screen's)
    if (q.edge.z > 2) {   // (the window wipe, over it all: open from one screen's width at the edge to the other's)
        const float2 open = lerp(q.wipe.xy, q.wipe.zw, i.uv.y);
        if (i.uv.x * 256 >= open.x && i.uv.x * 256 < open.y) discard;
        return q.color;
    }
    if (q.edge.z > 1) return float4(city_eased(i.uv.x, down, half_px), 1);
    if (q.edge.z > 0) return float4(board(i.uv.x * 256, down, half_px), 1);
    const float a = clamp(192 - fold(down, q.world.y), half_px, 192 - half_px);
    const float b = clamp(fold(q.world.x - down, q.world.z), half_px, 192 - half_px);
    const float3 top = screens.SampleLevel(s_linear, float2(i.uv.x, a / 384), 0).rgb;
    const float3 bottom = screens.SampleLevel(s_linear, float2(i.uv.x, 0.5 + b / 384), 0).rgb;
    return float4(lerp(top, bottom, smoothstep(q.edge.x, q.edge.y, i.uv.y)), 1);
}

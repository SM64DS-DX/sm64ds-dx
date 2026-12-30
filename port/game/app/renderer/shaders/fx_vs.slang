// ---- weather and ambience: snow, blowing sand, lava embers ... (was weather_fx.metal) -------------------------------
// Particles in the world (the game's view matrix places them), drawn in the 3D pass so scenery hides them.
// eye = world.x r0 + world.y r1 + world.z r2 + t. (world_fx.mm draws them: p.kind says which.)
#include "../shader_types.h"   // the structs the C++ reads too (FxP)
import weather_common;
ConstantBuffer<FxP> p : register(b0);
StructuredBuffer<float4> cells : register(t1);

[shader("vertex")]
FxOut fx_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    const float t = p.cam.w;
    const float2 corner = float2(vid & 1, vid >> 1) * 2 - 1;
    float3 w;
    float fade = 1, sz = p.size, style = 0;
    float4 col = p.color;
    if (p.kind == 7) {   // lava bubbles: two per lava cell, each rising as a crusted dome, swelling, popping
        const float4 c = cells[iid / 2];
        const uint seed = asuint(c.w) * 2u + (iid & 1u) + 7777u;
        const float3 r = hash3(seed), r2 = hash3(seed + 31337u);
        const float period = 3.5 + r.z * 4.0, life = frac(t / period + r2.x);
        const float3 at = c.xyz + float3((r.x - 0.5) * 20, 0, (r.y - 0.5) * 20);   // near the cell's centre (on the lava)
        // under the lava for the first part of its cycle; then a dome rises, swells and pops
        const float grow = smoothstep(0.45, 0.85, life), pop = smoothstep(0.88, 0.95, life);
        w = at + float3(0, lava_swell(at.x, at.z, t) - 0.2, 0);
        sz *= (0.25 + 0.95 * grow) * (1 + 0.6 * pop) * (0.7 + 0.6 * r2.y);
        fade = (life < 0.45 ? 0.0 : life < 0.88 ? smoothstep(0.45, 0.5, life) : 1 - pop) * step(0.45, r2.z);   // some bubble, some rest
        col.rgb = float3(r.x * 6.2832, 0, 0);   // the crust's pattern, its own (fx_fs: its colour is its own)
        style = 1;
    } else if (p.kind == 8) {   // eruptions: now and then a lava cell throws up a spurt of glowing blobs
        const float4 c = cells[iid / 16];
        const uint cs = asuint(c.w) + 99991u, b = iid % 16u;
        const float3 rc = hash3(cs), rb = hash3(cs * 12u + b);
        const float period = 9.0 + rc.x * 14.0, ph = frac(t / period + rc.y), age = ph * period;   // seconds since this cell's last spurt
        const float3 at = c.xyz + float3((rc.z - 0.5) * 20, 0, (hash1(cs + 5u) - 0.5) * 20);
        const float tau = age * 1.25;
        const float on = p.pad0 != 0 ? 1.0 : step(0.72, hash1(cs + 17u));
        if (b == 0) {   // the first: a flash where it breaks the surface
            w = at + float3(0, lava_swell(at.x, at.z, t) + 1.5, 0);
            fade = on * smoothstep(0.0, 0.04, tau) * (1 - smoothstep(0.1, 0.5, tau));
            sz *= 4.5 * (0.6 + tau);
            col.rgb *= float3(1.3, 1.1, 0.8);
        } else {        // the rest: blobs thrown up in a sheaf, falling back
            const float ang = rb.x * 6.2832, sp = 2 + 9 * rb.y * rb.y, up = 32 + 24 * rb.z;
            w = at + float3(cos(ang) * sp * tau, lava_swell(at.x, at.z, t) + up * tau - 0.5 * 34 * tau * tau, sin(ang) * sp * tau);
            const float air = up * 2 / 34;   // when it is back in the lava
            fade = on * smoothstep(0.0, 0.05, tau) * (1 - smoothstep(air * 0.85, air, tau));
            sz *= (0.8 + 0.9 * hash1(cs * 31u + b)) * (1 - 0.35 * saturate(tau / air));
            col.rgb *= lerp(float3(1.3, 1.15, 1.0), float3(0.9, 0.38, 0.16), saturate(tau / air));
        }
    } else if (p.kind == 15) {   // sand trickling down the pyramid: grains running from a top step to the foot
        const uint st = iid / 96u, g = iid % 96u;
        const float4 a = cells[st * 2], b2 = cells[st * 2 + 1];   // a: centre x, z, the face's outward x, z; b2: along x, z, where along, top y
        const float3 r = hash3(iid * 97u + 5u);
        const float u = frac(t * (0.07 + 0.02 * hash1(st)) + float(g) / 96.0 + r.x * 0.01);
        // down the steps: a run along each tread, a drop down each riser (18 steps)
        const float steps = 18.0, k = u * steps, f = frac(k);
        const float stepped = (floor(k) + smoothstep(0.55, 1.0, f)) / steps;
        const float y = b2.w * (1.0 - stepped);
        const float half_w = (1835.0 - 1.11 * y * 8.0) / 8.0 + 1.2;   // the faces' profile (game units / 8), just outside
        const float2 out2 = a.zw, along = b2.xy;
        const float2 xz = a.xy + out2 * half_w + along * (b2.z * half_w);
        w = float3(xz.x, y, xz.y) + float3((r.y - 0.5) * 1.6, 0.4 + r.z * 0.5, (r.z - 0.5) * 1.6);
        fade = smoothstep(0.0, 0.05, u) * (1.0 - smoothstep(0.85, 1.0, u)) * (0.6 + 0.4 * sin(t * 0.3 + float(st)));
        sz *= 0.6 + 0.6 * r.y;
    } else if (p.kind == 19) {   // a lightning bolt's segment: a band between two points, its width across the view
        const float4 a = cells[iid * 2], b = cells[iid * 2 + 1];   // ends; w: the width (world units)
        const float3 e0 = a.x * p.r0.xyz + a.y * p.r1.xyz + a.z * p.r2.xyz + p.t.xyz;
        const float3 e1 = b.x * p.r0.xyz + b.y * p.r1.xyz + b.z * p.r2.xyz + p.t.xyz;
        float2 dir = e1.xy / min(e1.z, -1.0) - e0.xy / min(e0.z, -1.0);
        dir = length(dir) > 1e-6 ? normalize(dir) : float2(0, 1);
        const float2 across = float2(-dir.y, dir.x);
        const float wdt = corner.y < 0 ? a.w : b.w;
        const float3 e = select(corner.y < 0, e0, e1) + float3(across * corner.x * wdt * sz, 0);
        const float4 cc = mul(float4(e, 1), p.proj);   // (Metal's p.proj * v)
        FxOut o;
        o.pos = float4(cc.x * p.xscale, cc.y, (cc.z + cc.w) * 0.5, cc.w);
        o.q = float2(corner.x, 0.0);
        o.color = col;
        o.style = 0;
        return o;
    } else if (p.kind == 17) {   // rain: streaks in a box round the camera, falling and driven by the wind
        const float3 h = hash3(iid), h2 = hash3(iid + 7919u);
        const float3 v = float3(14.0, -120.0, 5.0) * (0.85 + 0.3 * h2.x);
        const float3 pos = h * p.box + v * t;
        w = p.cam.xyz + (frac((pos - p.cam.xyz) / p.box + 0.5) - 0.5) * p.box;
        fade = 1 - smoothstep(0.55, 0.95, length(w - p.cam.xyz) / (p.box * 0.5));
        {   // under a roof (the highest solid surface over it; cells[0] its grid: x0, z0, cell, n): not drawn
            const float4 g = cells[0];
            const int n = int(g.w), i = int(floor((w.x - g.x) / g.z)), j = int(floor((w.z - g.y) / g.z));
            if (n > 0 && i >= 0 && i < n && j >= 0 && j < n) {
                const int k = j * n + i;
                const float roof = cells[1 + k / 4][k % 4];
                fade *= smoothstep(roof - 0.5, roof + 1.5, w.y - v.y * 0.025);   // its tail too, above it
            }
        }
        // the streak: from w back along its fall (its length the distance fallen in 1/40 s)
        const float3 tail = w - v * 0.025;
        const float3 e0 = w.x * p.r0.xyz + w.y * p.r1.xyz + w.z * p.r2.xyz + p.t.xyz;
        const float3 e1 = tail.x * p.r0.xyz + tail.y * p.r1.xyz + tail.z * p.r2.xyz + p.t.xyz;
        float2 dir = e1.xy / min(e1.z, -1.0) - e0.xy / min(e0.z, -1.0);
        dir = length(dir) > 1e-6 ? normalize(dir) : float2(0, 1);
        const float2 across = float2(-dir.y, dir.x);
        const float3 e = select(corner.y < 0, e0, e1) + float3(across * corner.x * sz, 0);
        fade *= smoothstep(2.0, 8.0, -e.z);
        const float4 cc = mul(float4(e, 1), p.proj);   // (Metal's p.proj * v)
        FxOut o;
        o.pos = float4(cc.x * p.xscale, cc.y, (cc.z + cc.w) * 0.5, cc.w);
        o.q = float2(corner.x, 0.0);
        o.color = float4(col.rgb, col.a * fade * (0.6 + 0.4 * h2.y));
        o.style = 0;
        return o;
    } else if (p.kind == 18) {   // rain's splashes: on the ground's cells, a drop jumping up where one lands
        const float4 c = cells[iid / 6];
        const uint sd = asuint(c.w) * 6u + iid % 6u;
        const float3 r = hash3(sd), r2 = hash3(sd + 4243u);
        const float period = 0.45 + 0.5 * r.z, age = frac(t / period + r2.x) * period;
        const float3 at = c.xyz + float3((r.x - 0.5) * 46, 0, (r.y - 0.5) * 46);
        w = at + float3(0, 0.3 + age * 9.0 - 45.0 * age * age, 0);
        fade = step(age, 0.2) * (1.0 - age / 0.2);
        sz *= 0.6 + 0.6 * r2.y;
    } else if (p.kind == 16) {   // ice dust: ten specks per path point, thrown up and out, more with speed
        const float4 c = cells[iid / 16];
        const float speed = floor(c.w / 1000.0), age = c.w - speed * 1000.0;
        const float k = saturate((speed - 25.0) / 70.0);   // 0 just fast .. 1 flat out
        const float3 r = hash3(iid * 53u + uint(c.x * 5.0) * 17u + uint(c.z * 3.0));
        const float ang = r.x * 6.2832;
        const float up = (4.0 + 10.0 * k) * (0.5 + r.y);
        w = c.xyz + float3(cos(ang) * (2.0 + 6.0 * k) * age * (0.5 + r.z), 0.8 + up * age - 18.0 * age * age, sin(ang) * (2.0 + 6.0 * k) * age * (0.5 + r.z));
        fade = step(r.z, 0.35 + 0.65 * k) * smoothstep(0.0, 0.08, age) * (1.0 - smoothstep(0.4, 1.0, age));
        sz *= 0.6 + 0.8 * r.y + k * 0.5;
    } else if (p.kind == 14) {   // silt: six motes per path point, spreading and settling as the point ages
        const float4 c = cells[iid / 6];
        const float thin = floor(c.w / 4.0) / 1000.0, age = c.w - 4000.0 * thin;   // (drawWeather: how much of itself it shows)
        const float3 r = hash3(iid * 31u + uint(c.x * 7.0) * 131u + uint(c.z * 3.0));
        const float spread = 1.5 + 5.0 * sqrt(age);
        w = c.xyz + float3((r.x - 0.5) * spread, -1.0 + (r.y - 0.3) * 2.5 - age * 0.8, (r.z - 0.5) * spread);
        fade = smoothstep(0.0, 0.25, age) * (1.0 - smoothstep(1.0, 2.2, age)) * thin;
        sz *= 0.7 + 0.8 * r.y + age * 0.6;
    } else if (p.kind == 10) {   // dust in a light shaft: specks drifting about points on its sheets, glinting
        const float4 c = cells[iid / 10];
        const uint seed = asuint(c.w) * 10u + iid % 10u;
        const float3 r = hash3(seed), r2 = hash3(seed + 5051u);
        w = c.xyz + (r - 0.5) * 14 + float3(sin(t * 0.31 + r2.x * 6.28), sin(t * 0.23 + r2.y * 6.28) * 0.7, cos(t * 0.27 + r2.z * 6.28)) * 3.5;
        fade = (0.35 + 0.65 * pow(saturate(sin(t * (0.5 + r2.z) + r.x * 6.28)), 3.0));
        sz *= 0.6 + 0.8 * r2.y;
    } else if (p.kind == 11) {   // low mist: big soft drifts over the floor, slowly rolling
        const float4 c = cells[iid / 2];
        const uint seed = asuint(c.w) * 2u + iid % 2u;
        const float3 r = hash3(seed), r2 = hash3(seed + 911u);
        const float3 drift = float3(sin(t * 0.05 + r.x * 6.28), 0, cos(t * 0.04 + r.y * 6.28)) * 14;
        w = c.xyz + float3((r.x - 0.5) * 40, 4 + 6 * r.z, (r.y - 0.5) * 40) + drift;
        fade = 0.6 + 0.4 * sin(t * 0.2 + r2.x * 6.28);
        sz *= 0.7 + 0.6 * r2.y;
    } else if (p.kind == 12) {   // drips: a drop falls from the ceiling; where it lands, a few splashes
        const float4 c = cells[(iid / 5) * 2], fl = cells[(iid / 5) * 2 + 1];
        const uint cs = asuint(c.w) + 333u, b = iid % 5u;
        const float3 rc = hash3(cs);
        const float period = 2.5 + rc.x * 4.5, age = frac(t / period + rc.y) * period;
        const float drop = c.y - fl.x, fall_t = sqrt(2 * drop / 60.0);   // falling at 60 units/s^2
        const float3 at = float3(c.x + (rc.z - 0.5) * 40, 0, c.z + (hash1(cs + 7u) - 0.5) * 40);
        const float on = step(0.55, hash1(cs + 11u));
        if (b == 0) {   // the drop: hanging a moment, then falling
            const float hang = 0.5, tf = max(age - hang, 0.0);
            w = float3(at.x, c.y - 1.0 - 30 * tf * tf, at.z);
            fade = on * step(tf, fall_t) * smoothstep(0.0, 0.3, age);
            sz *= 0.55;
        } else {        // a splash: four droplets thrown out where it lands
            const float ts = age - 0.5 - fall_t;
            const float ang = float(b) * 1.5708 + rc.z * 6.28;
            w = float3(at.x + cos(ang) * ts * 14, fl.x + 0.5 + ts * 10 - 30 * ts * ts, at.z + sin(ang) * ts * 14);
            fade = on * step(0.0, ts) * (1 - smoothstep(0.15, 0.35, ts));
            sz *= 0.35;
        }
    } else if (p.kind == 13) {   // dust devils: a few, each a column of sand spiralling up as it wanders, now and then
        const uint devil = iid / 160u, k = iid % 160u;
        const float4 c = cells[devil];   // its anchor (drawWeather: sand ahead of the camera, kept while it is near)
        const uint ds = asuint(c.w) + devil * 7919u;
        const float3 rd = hash3(ds);
        const float period = 18.0 + rd.x * 14.0, life = frac(t / period + rd.y);
        const float on = p.pad1 != 0 ? 1.0 : smoothstep(0.0, 0.12, life) * (1 - smoothstep(0.55, 0.7, life));
        const float3 home = c.xyz + float3(sin(t * 0.13 + rd.z * 6.28) * 50, 0, cos(t * 0.11 + rd.x * 6.28) * 50);   // wandering
        const float3 rk = hash3(ds * 160u + k);
        const float hgt = frac(rk.x + t * (0.25 + 0.15 * rk.y)) * 38;                   // rising, round and round
        const float ang = rk.z * 6.2832 + t * (3.2 + rk.y) - hgt * 0.08;
        const float rad = 1.5 + hgt * 0.32 + rk.y * 2.0;
        w = home + float3(cos(ang) * rad, hgt, sin(ang) * rad);
        fade = on * (1 - smoothstep(26.0, 38.0, hgt)) * smoothstep(0.0, 3.0, hgt);
        sz *= 0.8 + 1.4 * rk.y * (hgt / 38.0);
    } else if (p.kind == 9) {   // blown powder: now and then a gust lifts a skein of it off the ground, downwind
        const float4 c = cells[iid / 14];
        const uint cs = asuint(c.w) + 4241u, b = iid % 14u;
        const float3 rc = hash3(cs), rb = hash3(cs * 14u + b);
        const float period = 5.0 + rc.x * 7.0, life = frac(t / period + rc.y), dur = 2.6 / period;   // a gust, then quiet
        const float k = life / dur;                                  // 0..1 through the gust
        const float3 at = c.xyz + float3((rc.z - 0.5) * 40, 0.3, (hash1(cs + 9u) - 0.5) * 40);
        const float3 wind = normalize(float3(1.0, 0.0, 0.35));
        const float lag = rb.x * 0.35;                               // the skein strung out along the wind
        const float kk = saturate((k - lag) / (1 - lag));
        w = at + wind * (kk * (26 + 16 * rb.y)) + float3(0, kk * (2.5 + 5 * rb.z) * (1.4 - kk), 0)
              + cross(wind, float3(0, 1, 0)) * (rb.z - 0.5) * 6 * kk;
        fade = step(k, 1.0) * smoothstep(0.0, 0.15, kk) * (1 - smoothstep(0.6, 1.0, kk)) * step(0.5, hash1(cs + 3u)) * step(lag, k);
        sz *= 0.6 + 0.9 * rb.y;
    } else if (p.kind == 22) {  // co-op: over a bubble, left / right arrows -- L / R pick another character (cells: centre)
        const float4 c = cells[iid];
        w = c.xyz + float3(0, sin(t * 2.3 + float(iid)) * 0.6 + 0.4 * sin(t * 4.0), 0);
        style = 3;
        col.r = t;
    } else if (p.kind == 23) {  // VS: the Super Star's glow (cells: centre, radius), pulsing
        const float4 c = cells[iid];
        w = c.xyz;
        sz = c.w * (1 + 0.12 * sin(t * 6.0));
        style = 4;
        col.r = t;
    } else if (p.kind == 24) {  // VS Battle: a player just back in -- a gold ring of light round them, pulsing (cells: centre, radius)
        const float4 c = cells[iid];
        w = c.xyz;
        sz = c.w * (1 + 0.06 * sin(t * 7.0 + float(iid)));
        style = 5;
        col.r = t;
    } else if (p.kind == 27) {  // a shadow lying on the water (cells: centre on the surface, half width; negative: a box's, square)
        const float4 c = cells[iid];
        w = c.xyz;
        sz = abs(c.w);
        style = 8;
        col = float4(c.w < 0 ? 1.0 : 0.0, 0, 0, 0.42);
    } else if (p.kind == 26) {  // VS Battle: an ammo pickup's card (cells: centre, half height), bobbing; facing the camera
        const float4 c = cells[iid];
        w = c.xyz + float3(0, sin(t * 2.4) * 1.0, 0);
        sz = c.w;
        style = 7;
        col = float4(p.color.g, 0, 0, 1);   // (r: the card's width over its height)
    } else if (p.kind == 28) {  // collection and impact effects: sixteen pieces a burst (cells: x, y, z, start; kind, size, seed)
        const float4 c0 = cells[(iid / 16) * 2], c1 = cells[(iid / 16) * 2 + 1];
        const uint b = iid % 16u, seed = uint(c1.z) * 16u + b;
        const float3 r = hash3(seed), r2 = hash3(seed + 4243u);
        const int kind = int(c1.x + 0.5);
        const float age = t - c0.w, sc = c1.y;
        const bool dust = kind >= 5 && kind != 11;   // (11: a cannon flight's spark on a wall -- glints)
        float life = 0.5;
        w = c0.xyz;
        // (each in its own pass: sparkles added, dust over -- a cannon's blast: its flash, the last piece, added)
        const bool added = !dust || (kind == 8 && b == 15u);
        fade = (added ? 0.0 : 1.0) == float(p.pad0) ? 1.0 : 0.0;
        if (kind == 8 && b == 15u) {   // the cannon's blast: a flash at the mouth, a glint of warm light, at once gone
            const uint q = uint(c1.w + 0.5);
            if (q > 0u) {   // (out at the mouth, along the way)
                const float yaw = float(((q - 1u) >> 11) & 4095u) / 4096.0 * 6.2832, pitch = (float((q - 1u) & 2047u) / 2046.0 - 0.5) * 3.1416;
                w += float3(sin(yaw) * cos(pitch), sin(pitch), cos(yaw) * cos(pitch)) * 6.0;
            }
            w += float3(0, 1.5, 0);
            sz = 11.0 * (0.7 + 0.6 * smoothstep(0.0, 0.08, age));
            fade *= step(0.0, age) * (1 - smoothstep(0.02, 0.2, age)) * 0.9;
            col.rgb = float3(1.0, 0.9, 0.7);
            style = 9;
        } else if (kind == 8) {   // ... its smoke: soft puffs thrown out of the mouth the way he flies (c1.w: game_rt's way,
                                  // 0 none -- then round it), swelling, drifting up, thinning
            life = 1.1;
            const float u = saturate(age / life);
            const float th = r.x * 6.2832, up = -0.3 + 1.2 * r.y;
            const float3 dir = normalize(float3(cos(th), up, sin(th)));
            const uint q = uint(c1.w + 0.5);
            float3 fwd = float3(0);
            if (q > 0u) {
                const float yaw = float(((q - 1u) >> 11) & 4095u) / 4096.0 * 6.2832, pitch = (float((q - 1u) & 2047u) / 2046.0 - 0.5) * 3.1416;
                fwd = float3(sin(yaw) * cos(pitch), sin(pitch), cos(yaw) * cos(pitch));
            }
            // (a ring round the way he goes, out from the mouth: the camera, close behind him, flies out through it and
            //  the puffs sweep past the picture's edges -- straight along the way they would hide behind him; none known:
            //  a ball round the mouth)
            const float3 side = normalize(abs(fwd.y) > 0.9 ? cross(fwd, float3(1, 0, 0)) : cross(fwd, float3(0, 1, 0)));
            const float3 side2 = cross(fwd, side);
            const float ang = (float(b) + 0.7 * r.x) / 14.0 * 6.2832 * 2.0;   // (two turns along it)
            const float grow = 1 - pow(1 - u, 3.0);
            const float along = (q > 0u ? 4.0 + 46.0 * (float(b) + r.y) / 14.0 : 0.0) * (0.8 + 0.25 * grow);
            const float rad = q > 0u ? (6.0 + 5.0 * r.z) * (0.6 + 0.6 * grow) : (3.0 + 6.0 * r.z) * grow;
            w += fwd * along + (q > 0u ? side * cos(ang) + side2 * sin(ang) : dir) * rad + float3(0, 1.5 + 3.0 * u, 0);
            sz = (3.0 + 6.0 * u) * (0.75 + 0.5 * r2.x) * (q > 0u ? 1.4 : 1.0);
            fade *= step(float(b), 13.5) * smoothstep(0.0, 0.04, u) * (1 - smoothstep(0.25, 1.0, u)) * 0.55 * step(0.0, age) * step(age, life);
            col.rgb = float3(0.88, 0.87, 0.85) * (0.9 + 0.15 * r2.y);
        } else if (!dust) {   // sparkles: four-pointed glints flying out and up, slowing, twinkling out
            const bool star = kind == 4;
            life = star ? 1.1 : 0.55 + 0.1 * sc;
            const uint n = star ? 16u : kind == 1 ? 9u : kind == 11 ? 10u : 12u;
            const float u = saturate(age / life);
            if (star && b == 0) {   // the star's flash: a soft gold halo with rays, quickly gone
                w += float3(0, 2.5, 0);
                sz = 15 * (0.6 + 0.8 * smoothstep(0.0, 0.3, age));
                fade *= (1 - smoothstep(0.05, 0.45, age)) * 0.85;
                col.r = t;
                style = 4;
            } else {
                const float th = r.x * 6.2832, up = star ? 0.15 + 0.9 * r.y : 0.35 + 0.9 * r.y;
                const float3 dir = normalize(float3(cos(th), up, sin(th)));
                const float reach = (star ? 9 + 9 * r.z : 6.5 + 4.5 * r.z) * sc;
                w += float3(0, star ? 2.5 : 2.5 * sc, 0) + dir * reach * (1 - pow(1 - u, 3.0)) - float3(0, (star ? 4.0 : 2.0) * u * u, 0);
                sz = (star ? 1.6 : 1.5) * sc * (0.7 + 0.6 * r2.x) * (1 - 0.5 * u);
                fade *= step(float(b), float(n) - 0.5) * (1 - smoothstep(0.55, 1.0, u)) * (0.75 + 0.25 * sin(age * 40 + r2.y * 6.28));
                col.rgb = lerp(select(kind == 2, float3(1.0, 0.45, 0.35), select(kind == 3, float3(0.45, 0.65, 1.0), float3(1.0, 0.82, 0.35))),
                              float3(1.0, 0.97, 0.88), (kind == 11 ? 0.6 : 0.35) + 0.4 * r2.z) * (star ? 1.15 : 1.0);
                style = 9;
            }
            fade *= step(0.0, age) * step(age, life);
        } else {       // dust: puffs pushed out in a ring along the ground, swelling, rising a little, thinning out
            life = kind == 9 ? 1.0 : 0.8;   // (9: a cannon flight's landing -- a bigger burst, sc 1.5)
            const uint n = 14u;
            const float u = saturate(age / life);
            const float th = (float(b) + r.x * 0.6) / float(n) * 6.2832;
            const float rad = (3.0 + 10.0 * (1 - pow(1 - u, 2.5)) * (0.8 + 0.4 * r.y)) * sc;
            w += float3(cos(th) * rad, (2.2 + 2.0 * u * r.z) * sc, sin(th) * rad);   // (its foot clear of the grass blades)
            sz = (3.0 + 4.5 * u) * sc * (0.75 + 0.5 * r2.x);
            fade *= step(float(b), float(n) - 0.5) * smoothstep(0.0, 0.05, u) * (1 - smoothstep(0.3, 1.0, u)) * 0.6 * step(0.0, age) * step(age, life);
            col.rgb = float3(0.80, 0.76, 0.69) * (0.92 + 0.16 * r2.y);
        }
        if (fade <= 0.0) sz = 0;
    } else if (p.kind == 25) {  // VS Battle: the slide's portal (cells: centre, radius), breathing a little
        const float4 c = cells[iid];
        w = c.xyz;
        sz = c.w * (1 + 0.025 * sin(t * 2.6));
        style = 6;
        col.r = t;
    } else if (p.kind == 21) {  // co-op: a player floating back in, in a soap bubble (cells: centre, radius)
        const float4 c = cells[iid];
        w = c.xyz + float3(0, sin(t * 2.3 + float(iid)) * 0.6, 0);
        sz = c.w * (1 + 0.035 * sin(t * 5.1 + float(iid) * 1.7));   // (wobbling a little)
        style = 2;
        col.r = t;   // (fx_fs: the film's colours drift)
    } else if (p.kind == 3) {   // embers: eight per lava cell, rising and fading on a loop
        const float4 c = cells[iid / 8];
        const uint seed = asuint(c.w) * 8u + (iid & 7u);
        const float3 r = hash3(seed), r2 = hash3(seed + 104729u);
        const float life = frac(t / (2.2 + r.z * 1.6) + r2.x);
        w = c.xyz + float3((r.x - 0.5) * 44, life * (24 + 30 * r2.y), (r.y - 0.5) * 44) +
            float3(sin(t * 1.7 + r2.z * 6.28), 0, cos(t * 1.3 + r.x * 6.28)) * 3 * life;
        fade = smoothstep(0.0, 0.12, life) * (1 - smoothstep(0.55, 1.0, life));
        sz *= (0.6 + 0.6 * r2.z) * (1 - 0.5 * life);
        col.rgb *= lerp(float3(1), float3(1, 0.45, 0.25), life) * (0.75 + 0.25 * sin(t * 13 + r.x * 40));
    } else {             // the rest: a box of them around the camera, wrapped as it moves
        const float3 h = hash3(iid), h2 = hash3(iid + 7919u);
        const float3 sway = float3(sin(t * 0.9 + h2.x * 6.28), sin(t * 1.1 + h.z * 6.28), cos(t * 0.7 + h2.y * 6.28));
        float3 v, wob;
        switch (p.kind) {
        case 1: v = float3(2.0 + 1.5 * (h2.x - 0.5), -(9 + 7 * h2.y), h2.z - 0.5); wob = float3(2.5, 0, 2.5); break;     // snow
        case 2: v = float3(48 + 30 * h2.x, 2.5 * (h2.y - 0.5), 14 * (h2.z - 0.5)); wob = float3(0, 3, 0); break;        // sand
        case 4: v = (h2 - 0.5) * 2.0; wob = float3(1.5, 1.2, 1.5); break;                                            // dust
        case 5: v = float3(4 + 2 * h2.x, 0.6 * (h2.y - 0.3), 1.5 + h2.z); wob = float3(2, 1.5, 2); break;            // pollen
        case 20: v = (h2 - 0.5) * 1.6 + float3(0, 0.35, 0); wob = float3(2.2, 1.6, 2.2); break;                    // specks in the water
        default: v = (h2 - 0.5) * 1.5; wob = float3(1, 1, 1); break;                                                 // sparkles
        }
        float3 pos = h * p.box + v * t * p.speed + sway * wob;
        w = p.cam.xyz + (frac((pos - p.cam.xyz) / p.box + 0.5) - 0.5) * p.box;
        fade = 1 - smoothstep(0.55, 0.95, length(w - p.cam.xyz) / (p.box * 0.5));
        sz *= 0.6 + 0.8 * h2.z;
        if (p.kind == 6) fade *= pow(saturate(sin(t * (1.5 + 2.5 * h.x) + h2.y * 6.28)), 6.0);   // twinkle
        if (p.kind == 4) fade *= 0.5 + 0.5 * sin(t * 0.8 + h.y * 6.28);                           // drift in and out of the light
        if (p.kind == 20 && p.pad0 == 0) fade *= 0.25 + 0.75 * pow(saturate(sin(t * (0.6 + 0.9 * h.x) + h2.y * 6.28)), 4.0);   // turning in the light
    }
    if (style > 7.5 && style < 8.5) w += float3(corner.x * sz, 0, corner.y * sz);   // (lying flat on the water, not facing the camera)
    const float3 eye = w.x * p.r0.xyz + w.y * p.r1.xyz + w.z * p.r2.xyz + p.t.xyz;
    fade *= smoothstep(2.0, 8.0, -eye.z);   // none in the camera's face
    // (ternaries, as the Metal had: select() here made the compiler reassociate the sums differently -- a few pixels a
    // hair off)
    const float4 c = mul(float4(eye + (style > 7.5 && style < 8.5 ? float3(0) : float3(corner * sz * (style > 2.5 && style < 3.5 ? float2(6.0, 1.0) : style > 6.5 ? float2(col.r, 1.0) : float2(1.0)), 0)), 1), p.proj);   // (Metal's p.proj * v)
    FxOut o;
    o.pos = float4(c.x * p.xscale, c.y, (c.z + c.w) * 0.5, c.w);
    o.q = corner;
    o.color = float4(col.rgb, col.a * fade);
    o.style = style;
    return o;
}

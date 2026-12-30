// Post-processing for the high-res 3D layer (renderer/metal/post/*.mm; their private side: post_fx.h).
#pragma once

#import <Metal/Metal.h>

#include <cstdint>

int pass_repeat(const char *name);   // SM64DS_REPEAT (measuring): how many times to run that pass (post_fx.mm)

struct PostInput {
    id<MTLTexture> color, pos, nrm;   // the 3D pass's G-buffer
    id<MTLTexture> cover;             // ... how much see-through (particles, glass) is drawn over pos/nrm's surface (R8; nil: none)
    const float *rt_verts;            // solid triangles, the world (view units, y up), 9 floats each
    float view[12];                   // the drawn camera's view (_fx_view): eye -> world for the rays
    uint32_t rt_tris;
    const uint32_t *rt_cols;          // each triangle's colour (0xRRGGBB): what a reflection shows where the picture cannot
    float proj[16];                   // the game's projection (rows: clip = eye x M)
    float light[3];                   // toward the sun, eye space
    bool light_on;
    float lamps[4][4];                // indoors: the nearest lamps, eye xyz and reach -- their shadows
    int lamp_n;
    float drop[32][6];                // the "?" blocks, stars, coins, 1-ups and keys (rt_cols bit 24): each one's box in the world (min xyz, max xyz), nearest the player first -- its shadow straight down
    bool drop_round[32];
    float air[4][4];                  // the players' feet in the world (w 1: there) -- off the ground, a round patch straight under each              // ... all but a block's: round, the size of its spin
    int drop_n;
    bool overhead;                    // indoors: what stands over a floor shades it (no sun there; the DS's blobs' place)
    float sky[4];                     // a reflection's colour where it leaves the screen
    bool sky_out;                     // outdoors: a screen-space reflection rising off the screen shows the sky's colour
    bool shadows, outlines;
    int reflections;                  // 0 off, 1 ray traced, 2 screen space
    int ao;   // 0 off, 1 ray traced, 2 screen space
    int bloom;                        // 0 off, 1 subtle, 2 strong
    int out_w, out_h;                 // bigger than the input: MetalFX upscales to it
    float xscale;                     // clip x as drawn (0.75 when widescreen)
    int haze;                         // heat haze: 0 off, 1 over lava, 2 also the far distance (desert)
    float lava_w;                     // the G-buffer's position w for lava (1 + its material class)
    float time;                       // seconds, for the shimmer
    float sun_uv[2];                  // the sky's sun on the 3D image (0..1), and
    float sun_on;                     // how strongly its light shafts show (0 none: off screen, none drawn)
    float sun_glare;                  // looking into it: the veil and lens ghosts (0 off, 1 on)
    float player[4];                  // player one, eye space (w 1: there) -- the water's reflection kept off him
    float water[4];                   // the camera under water: x 1 if so, y seconds since it went under, z light shafts'
                                      // strength, w the surface's world y (view units; -1e9 none known)
    float water_tint[4];              // the water's colour, and how far until half hazed (view units)
    float water_abs[4];               // its absorption per view unit (rgb: red goes first), w the shallows' brightening
    // MetalFX temporal upscaling: the frame drawn shifted by jitter (pixels, the 3D pass's viewport origin);
    // the scaler gets depth and motion from pos (this view against the last) and models marked reactive
    bool temporal;
    bool spatial;   // below the window's size: MetalFX's spatial upscaler (else left small: the composite's filtering -- Upscaling's Simple)
    float jitter[2];
    bool cut;                         // a new place or a jump of the camera: the history is let go
    bool void_fill;                   // indoors, the room's edge in view (void measure): nothing-drawn painted over
    float dof[4];                     // depth of field: the focus (eye distance, view units), how far past it the blur rises
                                      // to full, its strength (0 off), - (from the player's distance)
    float grade[12];                  // the level's colour look (Graphics -> Colour grading): saturation, contrast, lift, -;
                                      // the shadows' tint rgb, -; the highlights' tint rgb, - (level_grade, scaled)
    bool grade_on;
    id<MTLTexture> player_z;          // the silhouette through walls: the players' nearest eye z (0 none there; sil_vs)
    bool silhouette;
    float stand[4][4];                // ... where each stands, eye space, w 1 if there: whose pixels are whose (sil_share_kernel)
    bool mg_glow;                     // the Bounce games: a glow round the Mario A bounces (player_z his depth; after_kernel)
    bool glow_gold;                   // ... the menus' gold stars instead: a wider, fainter gold haze (Display -> Menu star glow)
    id<MTLTexture> glow_out;          // (and the glow alone, premultiplied, the size of color: for the frame after)
    bool shadow_map;                  // Shadows: Shadow mapped -- the sun's shadows from depth maps (outdoors, the sun on)
    float waves[4][8];                // the ground pounds' shockwaves (Graphics -> Ground-pound shockwave; wave_kernel): each its
                                      // landing (eye xyz), its age (s); its place on the picture (pixels), - -
    int wave_n;
    float up[4];                      // ... world up, in eye space
    float mblur;                      // motion blur for fast moments (Graphics -> Motion blur; mblur_kernel): the shutter over
                                      // the time since the last picture, times how fast the moment is (0 none)
    bool mblur_track;                 // ... on: this picture's camera kept for the next
    float flight[8];                  // a cannon flight (Graphics -> Cannon flight; flight_kernel): x, y the point he heads for
                                      // (pixels), z how strongly (0 none), w time (s); x the shot's flash, y 1 if player_z, z the trail's segments
    float trail[48][4];               // ... the trail: each segment three rows (flight_kernel's seg)
    float shafts;                     // light shafts indoors (Graphics -> Light shafts; shafts_kernel): strength, 0 off
    float win[6][5][4];               // ... the windows' beams (core/scene/shafts.h: each 5 rows -- see shafts_kernel), and how many
    int win_n;
    float adapt[4];                   // eye adaptation (Graphics -> Eye adaptation; adapt_kernel): x strength (0 off), y game
                                      // seconds since the last picture, z 1 to start again (a new place), -
};
// in.cover, or (nil) a texel of none: the shadow passes' ease for see-through things in front (shadow_map.mm)
id<MTLTexture> post_cover(id<MTLDevice> dev, const PostInput &in);


@interface PostFX : NSObject
- (instancetype)initWithDevice:(id<MTLDevice>)dev;
- (bool)raytracing;
@end
@interface PostFX (Chain)   // renderer/metal/post/chain.mm
// The processed 3D layer (one of its own textures, or the input untouched).
- (id<MTLTexture>)process:(id<MTLCommandBuffer>)cb input:(const PostInput &)in;
@end

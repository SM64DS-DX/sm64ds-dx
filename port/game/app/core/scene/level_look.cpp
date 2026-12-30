// The stages' looks (level_look.h).
#include "core/scene/level_look.h"

#include <cmath>

namespace scene {

// Weather by stage (gCurrentSublevel): 1 snow, 2 blowing sand. Embers and heat
// haze need no table: they rise from whatever lava (material class 5) is drawn.
// lava's swell (world units, up from its surface, >= 0.25): fx_vs's lava_swell, the same
float lava_swell(float x, float z, float t) {
    t *= 0.33f;   // slow: molten rock, not water
    const float a = std::sin(x * 0.045f + t * 0.9f) * std::cos(z * 0.038f - t * 0.7f);
    const float b = std::sin((x + z) * 0.071f + t * 1.4f) * std::sin((x - z) * 0.053f - t * 0.6f);
    return 0.25f + 1.6f * (0.5f + 0.5f * (0.6f * a + 0.4f * b));
}
// The water over a point (kelp): of the stage's water surfaces whose box holds it, the one nearest
// it in height -- if that is above it, else none (NAN). A surface has air over it: the ground just
// above a cave pool's surface, inside the bay's much bigger box, is dry (kelp grew out of the pool
// there, its water taken for the bay's, 500 units higher)
float water_over(const std::map<int, std::array<float, 5>> &boxes, float x, float y, float z) {
    float best = NAN, bd = 1e30f;
    for (const auto &[k, bx] : boxes)
        if (x > bx[0] && x < bx[2] && z > bx[1] && z < bx[3] && std::fabs(bx[4] - y) < bd) { bd = std::fabs(bx[4] - y); best = bx[4]; }
    return best > y ? best : NAN;
}
int stage_weather(int stage) {
    switch (stage) {
    case 10: case 19: return 1;   // Snow Mt (Cool, Cool Mountain), Snow Land (Snowman's Land)
    case 16: return 2;            // Desert Land (Shifting Sand Land)
    // (dust motes and pollen -- kinds 4 and 5 -- were dropped: drifting white
    // specks in the castle and on the grassy courses read as snow)
    case 28: case 31: case 34: return 6;   // sparkles: Rainbow Cruise, the wing cap's sky, over the rainbow
    default: return 0;
    }
}
// Under water (the camera below the surface; water_kernel): the water's colour, how far
// until scenery is half lost in it (view units), how fast each of red, green and blue is absorbed,
// the light shafts' strength and the shallows' brightening -- each stage its own feel
WaterLook stage_water(int stage) {
    switch (stage) {
    case 8:  return {{0.20f, 0.62f, 0.70f}, 600, {0.0026f, 0.0009f, 0.0006f}, 1.0f, 0.12f};    // Jolly Roger Bay: bright turquoise shallows
    case 9:  return {{0.06f, 0.24f, 0.32f}, 380, {0.0036f, 0.0014f, 0.0009f}, 0.0f, 0.0f};     // its sunken ship: closed in, no sky over it
    case 18: return {{0.30f, 0.52f, 0.68f}, 560, {0.0022f, 0.0010f, 0.0006f}, 0.55f, 0.04f};   // Dire, Dire Docks: colder, hazier
    case 13: return {{0.17f, 0.22f, 0.15f}, 220, {0.0030f, 0.0026f, 0.0034f}, 0.2f, 0.0f};     // Hazy Maze Cave: murky pools
    default: return {{0.16f, 0.52f, 0.64f}, 520, {0.0028f, 0.0010f, 0.0007f}, 0.8f, 0.08f};    // the moat, fountains, the aquarium ...
    }
}
// Heat haze: 1 over lava (wherever drawn), 2 also the desert's shimmering distance
int stage_haze(int stage) { return stage == 16 ? 2 : 1; }
// Cave ambience: low mist over the floors (bit 1), drips from the ceilings (bit 2), clumps of
// mushrooms on the floors (bit 4)
int stage_cave(int stage) {
    switch (stage) {
    case 12: return 1;            // Teresa House (Big Boo's Haunt): mist
    case 13: case 32: return 7;   // Cave (Hazy Maze), Horisoko: mist, drips and mushrooms
    case 33: return 6;            // the Metal Switch's cave: drips and mushrooms
    case 4: return 2;             // the castle's basement: drips
    default: return 0;
    }
}

// The levels' colour looks (Graphics -> Colour grading)
LevelGrade level_grade(int stage) {
    switch (stage) {
    case 1: case 51:                    return {1.08f, 1.04f, 0.00f, {1.00f, 0.99f, 1.03f}, {1.04f, 1.02f, 0.96f}};   // castle grounds: a sunny day
    case 2: case 4: case 5: case 50:    return {1.03f, 1.03f, 0.01f, {1.02f, 0.99f, 0.97f}, {1.04f, 1.01f, 0.94f}};   // the castle inside: warm, lamplit
    case 3:                             return {1.05f, 1.02f, 0.01f, {0.99f, 1.02f, 1.00f}, {1.03f, 1.02f, 0.96f}};   // the courtyard: soft, green
    case 6:                             return {1.12f, 1.05f, 0.00f, {0.99f, 1.00f, 1.04f}, {1.05f, 1.02f, 0.94f}};   // Bob-omb Battlefield: bright and sunny
    case 7: case 42:                    return {1.06f, 1.07f, 0.00f, {0.97f, 0.99f, 1.05f}, {1.03f, 1.02f, 0.97f}};   // Whomp's Fortress: crisp stone, cool shade
    case 8: case 9: case 30:            return {1.06f, 1.03f, 0.01f, {0.94f, 1.02f, 1.05f}, {1.00f, 1.02f, 1.00f}};   // Jolly Roger Bay, the aquarium: sea green
    case 10: case 11: case 19: case 20: case 48: case 49:
                                        return {0.95f, 1.03f, 0.02f, {0.95f, 0.99f, 1.07f}, {0.98f, 1.00f, 1.04f}};   // the snow: cool, bright, a little paler
    case 12: case 46: case 47:          return {0.84f, 1.08f, 0.00f, {1.02f, 0.94f, 1.08f}, {0.98f, 1.00f, 1.03f}};   // Big Boo's Haunt: cold, grey, a violet dark
    case 13: case 33:                   return {0.94f, 1.06f, 0.00f, {1.05f, 0.99f, 0.93f}, {1.02f, 1.00f, 0.96f}};   // Hazy Maze Cave, the metal cap's cavern: earthy
    case 14: case 15: case 37: case 38: return {1.10f, 1.08f, 0.00f, {1.10f, 0.95f, 0.88f}, {1.04f, 0.99f, 0.92f}};   // Lethal Lava Land, the Fire Sea: hot
    case 16: case 17:                   return {1.04f, 1.03f, 0.02f, {1.05f, 1.00f, 0.92f}, {1.05f, 1.02f, 0.90f}};   // Shifting Sand Land: golden haze
    case 18:                            return {0.96f, 1.04f, 0.00f, {0.92f, 0.98f, 1.08f}, {0.99f, 1.01f, 1.02f}};   // Dire, Dire Docks: deep blue
    case 21:                            return {1.05f, 1.03f, 0.01f, {0.96f, 1.01f, 1.05f}, {0.99f, 1.02f, 1.02f}};   // Wet-Dry World: clean, cyan
    case 22: case 23:                   return {1.08f, 1.04f, 0.00f, {0.98f, 1.02f, 1.02f}, {1.02f, 1.03f, 0.95f}};   // Tall, Tall Mountain: fresh green
    case 24: case 25: case 26: case 43: return {1.13f, 1.05f, 0.00f, {0.97f, 1.01f, 1.05f}, {1.05f, 1.02f, 0.93f}};   // Tiny-Huge Island, the VS island: tropical
    case 27:                            return {1.02f, 1.06f, 0.00f, {1.04f, 0.99f, 0.94f}, {1.05f, 1.01f, 0.90f}};   // Tick Tock Clock: brass and amber
    case 28: case 34:                   return {1.05f, 0.98f, 0.03f, {0.98f, 0.98f, 1.05f}, {1.03f, 1.01f, 0.98f}};   // Rainbow Ride, over the rainbow: airy, pastel
    case 35: case 36: case 39: case 40: return {0.94f, 1.10f, 0.00f, {1.06f, 0.94f, 1.08f}, {1.03f, 0.99f, 0.96f}};   // Bowser's: dramatic, a red-violet dark
    default:                            return {1.0f, 1.0f, 0.0f, {1, 1, 1}, {1, 1, 1}};
    }
}

}  // namespace scene

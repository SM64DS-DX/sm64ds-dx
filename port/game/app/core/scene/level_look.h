// The stages' looks: weather, water under the surface, heat haze, caves, lava's swell, where water lies (kelp).
// Portable C++.
#pragma once

#include <array>
#include <map>

namespace scene {

// Weather by stage (gCurrentSublevel): 1 snow, 2 blowing sand, 6 sparkles. Embers and heat
// haze need no table: they rise from whatever lava (material class 5) is drawn.
int stage_weather(int stage);
// lava's swell (world units, up from its surface, >= 0.25): fx_vs's lava_swell, the same
float lava_swell(float x, float z, float t);
// The water over a point (kelp): of the stage's water surfaces (by height: min x, min z, max x, max z, y) whose box
// holds it, the one nearest it in height -- if that is above it, else none (NAN)
float water_over(const std::map<int, std::array<float, 5>> &boxes, float x, float y, float z);
constexpr float kKelpRange = 1.6f;   // the kelp's range, times the grass's (grass_vs has it too)
// Under water (the camera below the surface; water_kernel): the water's colour, how far
// until scenery is half lost in it (view units), how fast each of red, green and blue is absorbed,
// the light shafts' strength and the shallows' brightening -- each stage its own feel
struct WaterLook { float tint[3]; float half; float absorb[3]; float shafts; float shallow; };
WaterLook stage_water(int stage);
int stage_haze(int stage);   // heat haze: 1 over lava (wherever drawn), 2 also the desert's shimmering distance
int stage_cave(int stage);   // cave ambience: low mist (bit 1), drips (bit 2), mushrooms (bit 4)
// Colour grading (Graphics -> Colour grading; the pick from modern Mario games): each level's look, as Odyssey's
// kingdoms -- saturation, contrast, a lift of the shadows, a tint into the shadows and one into the highlights. "Full"
// is these; "Subtle" (the default) 60% of the way from none. By sublevel (Debug -> Go to level's numbers)
struct LevelGrade { float sat, con, lift, sh[3], hi[3]; };
LevelGrade level_grade(int stage);

}  // namespace scene

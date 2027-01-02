// The 3D scene's build (frame_scene.h): this frame's triangles made into the 3D pass's vertices and batches, the ray
// tracer's lists, the grass, hedges and fences, lights and the effects' cells. The steps are SceneBuild's (scene_build.h
// says which file has which).
#include "core/scene/scene_build.h"

namespace scene {

void FrameScene::build(const BuildIn &in) {
    SceneBuild b(*this, in);
    b.trace_slivers();

    // the triangles themselves, as they stand this frame
    b.settle_players();
    b.lay_flat();
    b.trace_view();

    // what the frame is: its stage, players, shadows and ground
    b.find_indoor_area();   // (from the last picture's solid triangles: before the lists are emptied)
    b.start_lists();
    b.read_stage();
    b.fade_blockers();
    b.gather_silhouette();
    b.gather_windows();
    b.choose_shadows();
    b.find_shaft_edges();
    b.choose_growth();
    b.start_ground();

    // what is known of all the triangles before each is gone through
    in.up_timer.mark("before-build");
    b.build_t0 = plat::now();
    b.find_own_view();
    b.weld_all_corners();
    b.shape_all_curved();
    in.up_timer.mark("corners");
    b.trace_scenery_normal();
    b.read_textures();
    b.find_shadow_ids();
    b.find_winding_sign();
    b.find_players_to_hide();
    b.start_rt_trace();
    b.cut_all_curved();
    b.take_cut_triangles();
    b.find_wide_reach();
    b.hand_on_sound_world();

    // each triangle
    b.take_triangles();
    b.finish_silhouette();
    b.finish_fences();
    const double done = plat::now();
    in.up_timer.mark("tris");
    b.trace_build(done);

    // what grows and shines on what was found
    b.grow_ground();
    b.find_water();
    b.find_lights();
    b.trace_grass();
    b.place_lava();
    b.find_roofs();
    b.place_cave_effects();
    b.grow_mushrooms();
    b.place_fence_vertices();
    b.set_ambient_sound();
    b.trace_effects();
    b.place_drift();
}

}  // namespace scene

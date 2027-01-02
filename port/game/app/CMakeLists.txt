# The game as a native macOS app: the whole-game guest (game_guest.wasm, from
# the port/ wasm32 build) recompiled to C with wasm2c, behind an AppKit + Metal
# host that shows both DS screens.
#
# Build with port/game/app/build.sh, which runs both halves in order.
cmake_minimum_required(VERSION 3.20)
# The oldest macOS the app runs on: 15, the shaders' Metal 3.2 (SM64DS_METAL_MIN_OS below). Without it the build
# takes the SDK's own version and the app opens only on the build Mac's macOS. Keep Info.plist's
# LSMinimumSystemVersion and README-dist.txt the same. Newer APIs go behind @available: an unguarded one fails the build.
if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)  # (an older build folder caches it empty)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "15.0" CACHE STRING "the oldest macOS the app runs on" FORCE)
endif()
project(sm64ds-game C CXX OBJCXX)
add_compile_options("$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-Werror=unguarded-availability-new>")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_OBJCXX_STANDARD 17)

set(SM64DS_GAME_WASM "" CACHE FILEPATH "game_guest.wasm from the port/ wasm32 build")
if(NOT EXISTS "${SM64DS_GAME_WASM}")
    message(FATAL_ERROR "set SM64DS_GAME_WASM to the built game_guest.wasm")
endif()

find_program(WASM2C wasm2c REQUIRED)
get_filename_component(WABT_PREFIX "${WASM2C}" DIRECTORY)
get_filename_component(WABT_PREFIX "${WABT_PREFIX}" DIRECTORY)
set(WASM2C_RT "${WABT_PREFIX}/share/wabt/wasm2c")
set(WASM2C_INC "${WABT_PREFIX}/include")

# Static recompilation, split so the ~120 MB of C compiles in parallel.
set(GEN "${CMAKE_BINARY_DIR}/gen")
set(PARTS 24)
set(GEN_C)
math(EXPR LAST "${PARTS} - 1")
foreach(i RANGE ${LAST})
    list(APPEND GEN_C "${GEN}/game_guest_${i}.c")
endforeach()
add_custom_command(
    OUTPUT ${GEN_C} "${GEN}/game_guest.h"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${GEN}"
    COMMAND ${WASM2C} "${SM64DS_GAME_WASM}" -n game --num-outputs ${PARTS} -o "${GEN}/game_guest.c"
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/ds_div.py" "${GEN}"   # the DS's division: no traps
    DEPENDS "${SM64DS_GAME_WASM}" "${CMAKE_CURRENT_SOURCE_DIR}/ds_div.py"
    COMMENT "wasm2c: recompiling the game to C")

add_library(game_native STATIC
    ${GEN_C}
    "${WASM2C_RT}/wasm-rt-impl.c"
    "${WASM2C_RT}/wasm-rt-mem-impl.c"
    "${WASM2C_RT}/wasm-rt-exceptions-impl.c"
    core/game/game_calls.c
    core/game/wasi_shim.cpp
    core/game/ppu_host.cpp core/game/gx_host.cpp)
target_include_directories(game_native PUBLIC "${GEN}" "${WASM2C_INC}" "${WASM2C_RT}" "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(game_native PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../ntr/include")   # core/game/ppu_host.cpp (the 2D engines)
set_source_files_properties(core/game/ppu_host.cpp PROPERTIES COMPILE_OPTIONS "-O2")
set_source_files_properties(core/game/gx_host.cpp PROPERTIES COMPILE_OPTIONS "-O3;-ffp-contract=off")   # (every pixel as the guest's: ntr/gx_raster.h)
target_compile_options(game_native PUBLIC
    "SHELL:-include \"${CMAKE_CURRENT_SOURCE_DIR}/wasm_rt_macos_fix.h\"")
set_source_files_properties(${GEN_C} PROPERTIES COMPILE_OPTIONS "-O2;-w")

# The host's modules: files move into these folders a step at a time,
# each step checked byte-identical with port/tests/golden.sh
set(SM64DS_CORE_SOURCES        # core/: portable C++ (no Apple headers)
    core/app/options.cpp core/input/replay.cpp core/layout/layout.cpp core/audio/wav.cpp
    core/audio/audio.cpp core/game/guest.cpp core/util/json.cpp
    core/pack/materials.cpp core/pack/texels.cpp core/pack/packs.cpp core/pack/dumps.cpp core/pack/addons.cpp
    core/util/sha256.cpp core/settings/settings.cpp core/ui/menu.cpp core/ui/vs_board.cpp core/ui/rom_pictures.cpp core/ui/i18n.cpp
    core/input/mapper.cpp core/input/menu_keys.cpp core/input/remap.cpp core/app/session.cpp core/game/step.cpp
    core/app/run_batch.cpp core/scene/hires.cpp core/scene/weld.cpp core/scene/tiles2d.cpp core/scene/tiles_lookup.cpp core/scene/tiles_text.cpp core/scene/tiles_screen.cpp core/scene/tiles_turned.cpp core/scene/tiles_figures.cpp core/scene/tiles_debug.cpp core/scene/fx2d.cpp core/scene/flight.cpp core/scene/screen_pictures.cpp core/scene/moving_pictures.cpp core/scene/view_pictures.cpp core/scene/round_models.cpp core/scene/round_stars.cpp core/scene/wide_walls.cpp core/scene/models.cpp core/scene/model_picture.cpp core/scene/mg_figures.cpp core/scene/mg_particles.cpp core/scene/interp.cpp core/scene/lead.cpp core/scene/grass.cpp core/scene/level_look.cpp core/scene/shafts.cpp core/scene/drops.cpp core/scene/fences.cpp core/scene/prints.cpp core/scene/build.cpp core/scene/build_setup.cpp core/scene/build_models.cpp core/scene/build_solids.cpp core/scene/build_tris.cpp core/scene/build_ground.cpp core/scene/build_effects.cpp core/scene/build_debug.cpp core/scene/hedges.cpp core/scene/reflect_env.cpp core/scene/void_count.cpp core/scene/nearest_w.cpp
    core/session/vs_flow.cpp core/session/team.cpp core/session/input.cpp core/session/clock.cpp core/session/spots.cpp core/app/pacing.cpp
    core/app/split_pace.cpp
    core/session/netlink.cpp core/audio/voice_mix.cpp core/audio/acoustics.cpp)
set(SM64DS_RENDERER_SOURCES   # renderer/: the Metal renderer and its shaders (renderer/metal: GameRenderer's categories)
    renderer/metal/menu_texture.mm renderer/metal/shader_lib.mm renderer/metal/samplers.mm renderer/metal/session_host.mm renderer/metal/metal_renderer.mm renderer/metal/shared.mm
    renderer/metal/pipelines.mm renderer/metal/upload.mm renderer/metal/upload_view.mm renderer/metal/upload_textures.mm renderer/metal/upload_triangles.mm renderer/metal/upload_debug.mm renderer/metal/pass3d.mm renderer/metal/pass3d_void.mm renderer/metal/pass3d_frame.mm renderer/metal/pass3d_draw.mm renderer/metal/pass3d_post.mm renderer/metal/pass3d_motion.mm renderer/metal/world_fx.mm
    renderer/metal/compose.mm renderer/metal/figure.mm renderer/metal/mg3d.mm renderer/metal/mg_gap.mm renderer/metal/ui.mm renderer/metal/split.mm renderer/metal/coop_msg.mm renderer/metal/coop_hud.mm renderer/metal/frame.mm renderer/metal/readback.mm
    renderer/metal/post/post_fx.mm renderer/metal/post/shadow_map.mm renderer/metal/post/rt_accel.mm renderer/metal/post/chain.mm
    renderer/metal/vs_pictures.mm)
set(SM64DS_PLATFORM_SOURCES   # platform/: the interfaces (platform.h) and what picks among them; platform/apple/: the Mac's side
    platform/clock.cpp platform/tasks.cpp platform/test_pads.cpp platform/nintendo_reports.cpp platform/apple/clock.mm platform/apple/tasks.mm
    platform/apple/audio_out.mm platform/apple/files.mm platform/apple/fft.mm platform/apple/images.mm
    platform/apple/caps.mm platform/apple/canvas.mm platform/apple/input_gc.mm
    platform/apple/mac_main.mm platform/apple/mac_app.mm platform/apple/addons_prompt.mm platform/apple/rumble.mm)
# The shader libraries, compiled at build time into gen/shaders_{scene,post,post1}.metallib, which the link puts in
# the binary (sections __TEXT,__sh_scene, __sh_post, __sh_post1); renderer/metal/shader_lib.mm loads them. Each is the
# Slang files (renderer/shaders/) and one Metal file (renderer/metal/shaders/README.md: the two
# kernels that stay Metal), compiled with xcrun metal, Metal language SM64DS_METAL_STD
find_program(XCRUN xcrun REQUIRED)
get_filename_component(SM64DS_REPO_ROOT_EARLY "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(SM64DS_METAL_STD "metal3.2" CACHE STRING "the shaders' Metal language version (metal3.2: macOS 15; they use lambdas)")
set(SM64DS_METAL_MIN_OS "15.0" CACHE STRING "the oldest macOS the shader libraries load on")
set(SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/renderer/metal/shaders")
set(SM64DS_METAL_SCENE pn_patch.metal)
set(SM64DS_METAL_POST post_rt.metal)
set(SHADER_GEN "${CMAKE_CURRENT_BINARY_DIR}/gen")
# The Slang shaders (renderer/shaders/, one entry point a file): each to Metal (slangc, pinned:
# SM64DS_SLANG_VERSION) and to .air, linked into its library with its Metal file
set(SM64DS_SLANG_VERSION "2026.22.1")
find_program(SLANGC slangc HINTS "${SM64DS_REPO_ROOT_EARLY}/build/tools/slang-${SM64DS_SLANG_VERSION}/bin" NO_DEFAULT_PATH)
if(NOT SLANGC)
    message(FATAL_ERROR "slangc ${SM64DS_SLANG_VERSION} not found: unpack the release (github.com/shader-slang/slang, "
                        "slang-${SM64DS_SLANG_VERSION}-macos-aarch64.tar.gz) into build/tools/slang-${SM64DS_SLANG_VERSION}, "
                        "or -DSLANGC=<path to slangc>")
endif()
execute_process(COMMAND "${SLANGC}" -version OUTPUT_VARIABLE slang_ver ERROR_VARIABLE slang_ver OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_STRIP_TRAILING_WHITESPACE)
if(NOT slang_ver STREQUAL SM64DS_SLANG_VERSION)
    message(FATAL_ERROR "slangc is ${slang_ver}, the shaders are checked with ${SM64DS_SLANG_VERSION} (a new version: its own step, golden-checked)")
endif()
set(SLANG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/renderer/shaders")
set(SM64DS_SLANG_SCENE scale4x_kernel quad_vs quad_fs mg_gap_fs c2d_vs c2d_base_fs c2d_layer_fs c2d_pick_fs halo_seed_kernel halo_jfa_kernel halo_shade_kernel c2d_base_fx_fs c2d_layer_fx_fs c2d_sky_fs c2d_skyres_fs c2d_skyart_fs m2d_bright_kernel split_vs split_fs split_fs_k split_fs_shadow line_vs line_fs figure_vs figure_fs
    grass_vs flower_vs grass_fs flower_fs flutter_vs flutter_fs butterfly_vs butterfly_fs fx_vs fx_fs sil_vs sil_pn_vs sil_fs card_fs
    tri_vs tri_fs tri_water_fs tri_eq_fs tri_fig_fs tri_fig_eq_fs)
set(SM64DS_SLANG_POST dof_down_kernel after_kernel sil_share_kernel haze_kernel water_kernel ssao_prep_kernel ssao_kernel ssao_resolve_kernel
    ssr_prep_kernel ssr_hiz_kernel ssr_q_kernel ssr_kernel outline_kernel
    voidfill_kernel rays_kernel sunvis_kernel adapt_kernel shafts_kernel mblur_kernel wave_kernel flight_kernel sun_kernel bright_kernel add_kernel alpha_kernel tmv_vertex tmv_fragment
    smap_vs smap_skip_vs smap_kernel ov_vs ov_peel_fs ov_first_fs lamp_vs ov_recv_kernel ov_spread_kernel ov_floor_kernel ism_kernel)
file(GLOB SLANG_LIB_FILES "${SLANG_DIR}/lib/*.slang")
foreach(kind SCENE POST)
    set(SLANG_AIR_${kind})
    foreach(name IN LISTS SM64DS_SLANG_${kind})
        set(also "")   # (a build of another entry file: the minigame figures' tri_fig_fs includes tri_fs.slang)
        if(name MATCHES "^tri_fig_(.*)$")
            set(also "${SLANG_DIR}/tri_${CMAKE_MATCH_1}.slang")
        endif()
        if(name MATCHES "^c2d_(.*)_fx_fs$")   # (the 2D effects' builds of the compose: c2d_layer_fx_fs includes c2d_layer_fs)
            set(also "${SLANG_DIR}/c2d_${CMAKE_MATCH_1}_fs.slang")
        endif()
        add_custom_command(OUTPUT "${SHADER_GEN}/slang/${name}.air"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_GEN}/slang"
            COMMAND ${CMAKE_COMMAND} "-DSLANGC=${SLANGC}" "-DIN=${SLANG_DIR}/${name}.slang" "-DOUT=${SHADER_GEN}/slang/${name}.metal"
                    "-DNAME=${name}" "-DINC=${SLANG_DIR}/lib" -P "${SLANG_DIR}/slang.cmake"
            COMMAND ${XCRUN} -sdk macosx metal -std=${SM64DS_METAL_STD} -mmacosx-version-min=${SM64DS_METAL_MIN_OS} -w
                    -c "${SHADER_GEN}/slang/${name}.metal" -o "${SHADER_GEN}/slang/${name}.air"
            DEPENDS "${SLANG_DIR}/${name}.slang" ${also} ${SLANG_LIB_FILES} "${SLANG_DIR}/slang.cmake"
                    "${CMAKE_CURRENT_SOURCE_DIR}/renderer/shader_types.h"
            COMMENT "Slang: ${name}"
            VERBATIM)
        list(APPEND SLANG_AIR_${kind} "${SHADER_GEN}/slang/${name}.air")
    endforeach()
endforeach()
set(SM64DS_SHADER_LIBS "")
# post1: the post shaders again with SM64DS_SEAM_RAYS 0 (SM64DS_NO_SEAM_RAYS, comparisons)
foreach(lib scene post post1)
    if(lib STREQUAL "scene")
        set(kind SCENE)
        set(defs "")
    else()
        set(kind POST)
        if(lib STREQUAL "post")
            set(defs -DSM64DS_SEAM_RAYS=1)
        else()
            set(defs -DSM64DS_SEAM_RAYS=0)
        endif()
    endif()
    set(src "${SHADER_DIR}/${SM64DS_METAL_${kind}}")
    add_custom_command(OUTPUT "${SHADER_GEN}/shaders_${lib}.metallib"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_GEN}"
        COMMAND ${XCRUN} -sdk macosx metal -std=${SM64DS_METAL_STD} -mmacosx-version-min=${SM64DS_METAL_MIN_OS} -w ${defs}
                -c "${src}" -o "${SHADER_GEN}/shaders_${lib}.air"
        COMMAND ${XCRUN} -sdk macosx metallib "${SHADER_GEN}/shaders_${lib}.air" ${SLANG_AIR_${kind}} -o "${SHADER_GEN}/shaders_${lib}.metallib"
        DEPENDS "${src}" "${CMAKE_CURRENT_SOURCE_DIR}/renderer/shader_types.h" ${SLANG_AIR_${kind}}
        COMMENT "Compiling the ${lib} shaders"
        VERBATIM)
    list(APPEND SM64DS_SHADER_LIBS "${SHADER_GEN}/shaders_${lib}.metallib")
endforeach()
add_custom_target(sm64ds_shaders DEPENDS ${SM64DS_SHADER_LIBS})
add_executable(sm64ds
    ${SM64DS_CORE_SOURCES} ${SM64DS_RENDERER_SOURCES} ${SM64DS_PLATFORM_SOURCES})
add_dependencies(sm64ds sm64ds_shaders)
target_link_options(sm64ds PRIVATE "LINKER:-sectcreate,__TEXT,__sh_scene,${SHADER_GEN}/shaders_scene.metallib"
    "LINKER:-sectcreate,__TEXT,__sh_post,${SHADER_GEN}/shaders_post.metallib"
    "LINKER:-sectcreate,__TEXT,__sh_post1,${SHADER_GEN}/shaders_post1.metallib"
    "LINKER:-sectcreate,__TEXT,__logo,${CMAKE_CURRENT_SOURCE_DIR}/platform/apple/loading_logo.png")   # (the loading window's)
set_property(TARGET sm64ds APPEND PROPERTY LINK_DEPENDS ${SM64DS_SHADER_LIBS} "${CMAKE_CURRENT_SOURCE_DIR}/platform/apple/loading_logo.png")
target_include_directories(sm64ds PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")   # (snd7.h: the driver's MixFrame)
set_source_files_properties(core/audio/voice_mix.cpp core/audio/acoustics.cpp PROPERTIES COMPILE_OPTIONS "-O2")
# the app's identity and its headphone-motion usage string, inside the binary
target_link_options(sm64ds PRIVATE "LINKER:-sectcreate,__TEXT,__info_plist,${CMAKE_CURRENT_SOURCE_DIR}/Info.plist")
target_link_libraries(sm64ds PRIVATE game_native
    "-framework AppKit" "-framework Metal" "-framework MetalKit" "-framework QuartzCore"
    "-framework ImageIO" "-framework CoreServices" "-framework UniformTypeIdentifiers"
    "-framework GameController" "-framework CoreHaptics" "-framework AVFoundation" "-framework CoreMotion" "-framework AudioToolbox"
    "-framework MetalFX" "-framework MetalPerformanceShaders" "-framework Accelerate" "-framework IOKit")
target_compile_options(sm64ds PRIVATE -fobjc-arc)
get_filename_component(SM64DS_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
# SM64DS_SHARE (package.sh): a build to share carries no path of this Mac's -- the project's
# textures/ and sounds/ fallbacks and the last run's input recording then simply find nothing
option(SM64DS_SHARE "a build to share: no project paths compiled in" OFF)
if(SM64DS_SHARE)
    set(SM64DS_REPO_ROOT "")
endif()
target_compile_definitions(sm64ds PRIVATE SM64DS_REPO_ROOT="${SM64DS_REPO_ROOT}")

# The whole game for the wasm32 sandbox: every src/ TU, built for the host.
#
# The slices (gates, the actor runtime) each pull in the closure of one seam.
# This is the other direction: all of src/ -- 1,500-odd TUs -- in the form
# the host builds them (port/tools/game_sources.py picks src/ as is, or the
# hostgen copy where a literal MMIO access was rewritten), minus
#   * the hand-written ARM asm TUs, which hal/ reimplements (asm-shims.txt),
#   * port/game/exclude.txt, each entry with its reason.
# Included from port/CMakeLists.txt under SM64DS_WASM.

set(GAME_HOST_SRC "${CMAKE_BINARY_DIR}/host-src-all")
set(GAME_SOURCES_TXT "${CMAKE_BINARY_DIR}/game_sources.txt")

# Configure-time: the hostgen copies and the source list (hostgen --all
# takes under a second). Re-run when src/ or the exclusions change.
execute_process(
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/hostgen.py"
            --decomp "${PORT_REPO_ROOT_ABS}" --all --out "${GAME_HOST_SRC}"
    RESULT_VARIABLE hostgen_result OUTPUT_QUIET ERROR_QUIET)
if(NOT hostgen_result EQUAL 0)
    message(FATAL_ERROR "hostgen --all failed")
endif()
execute_process(
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/game_sources.py"
            "${GAME_HOST_SRC}" "${GAME_SOURCES_TXT}"
    RESULT_VARIABLE sources_result)
if(NOT sources_result EQUAL 0)
    message(FATAL_ERROR "game_sources.py failed")
endif()
# hostgen's copies are made at configure time, so any src/ or include/ edit
# must re-run it -- otherwise a change to a file built from its copy (guards,
# host fixes) silently does not build
file(GLOB_RECURSE GAME_SRC_INPUTS CONFIGURE_DEPENDS
    "${PORT_REPO_ROOT_ABS}/src/*.c" "${PORT_REPO_ROOT_ABS}/src/*.cpp" "${PORT_REPO_ROOT_ABS}/include/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/game/native/*.c" "${CMAKE_CURRENT_SOURCE_DIR}/game/native/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/game/native/*.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GAME_SRC_INPUTS})
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/game/exclude.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/game/hostfix.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/game/hostfix_manual.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/game_sources.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/hostgen.py")
file(STRINGS "${GAME_SOURCES_TXT}" GAME_SOURCES)
sm64ds_honor_cpp_markers(GAME_SOURCES)

# The game's own C library (MSL: cstd4.cpp, cstd6.cpp) keeps its string,
# memory and rand routines, but its process-level entry points would collide
# with the host libc's; inside those two TUs they are renamed, so the MSL's
# internal calls follow and everything else gets the host's.
foreach(src IN LISTS GAME_SOURCES)
    # the SDK's FS_StartOverlay would call the ARM addresses in an overlay's
    # initializer table; the host's is port/game/overlay.cpp
    if(src MATCHES "/src/engine/fs/FS_Overlay\\.cpp$")
        set_source_files_properties("${src}" PROPERTIES COMPILE_DEFINITIONS "FS_StartOverlay=FS_StartOverlay_sdk")
    endif()
    if(src MATCHES "/src/cstd[46]\\.cpp$")
        set_source_files_properties("${src}" PROPERTIES COMPILE_DEFINITIONS
            "exit=msl_exit;abort=msl_abort;raise=msl_raise;__stdio_exit=msl___stdio_exit")
    endif()
endforeach()

add_library(game_objs OBJECT ${GAME_SOURCES})
target_include_directories(game_objs PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../include"
    "${CMAKE_CURRENT_SOURCE_DIR}/ntr/include")
# SM64DS_WHOLE_GAME opens the src/ host guards that only kept code out of the
# slices (the fades, G3X setup, a few destructors); guards whose code the HAL
# replaces (SharedFilePtr's entry points, interrupts, global new) stay shut.
# (a build to share, SM64DS_NO_ROM_BYTES: no path of the builder's Mac compiled in -- the app sets
# the save's place, Application Support, through SM64DS_SAVE)
if(SM64DS_NO_ROM_BYTES)
    set(GAME_PATH_ROOT "")
else()
    set(GAME_PATH_ROOT "${PORT_REPO_ROOT_ABS}")
endif()
target_compile_definitions(game_objs PRIVATE SM64DS_PLATFORM_PC SM64DS_WHOLE_GAME
    SM64DS_PORT_GATE4B SM64DS_PORT_GATE8 PORT_REPO_ROOT="${GAME_PATH_ROOT}")
# mwccarm-era C++: gotos past initialised locals (accepted under
# -fms-compatibility); the decomp's sources are warning-heavy by design.
# A non-void function that ends without `return` (the decomp keeps the ROM's
# tail calls that leave the callee's r0 as the result) is undefined in C++, and
# clang ends it with `unreachable`; -fno-strict-return returns an unspecified
# value instead, which is what the ARM did.
target_compile_options(game_objs PRIVATE -w -Wno-error=return-mismatch
    $<$<COMPILE_LANGUAGE:CXX>:-fms-compatibility -Wno-microsoft-goto -fno-strict-return>)

# The HAL bridges: what src/ leaves to the host behind SM64DS_HOST guards
# (heap globals and vtables, the file seam, ABI bridges for constructors and
# member pointers), the asm TUs' callable entries (hal/game_runtime.cpp) and
# the runtime -- SDK threads on fibers, interrupts, the frame entry
# (game/game_rt.cpp). actor_stubs.cpp is NOT here: the player, sound and
# particles it stands in for are real code in the whole game.
add_library(game_hal OBJECT
    game/game_main.cpp game/game_rt.cpp game/rt/movement.cpp game/rt/swim.cpp game/rt/text.cpp game/rt/rumble_fx.cpp game/rt/minigames.cpp game/rt/mg_gap.cpp game/mg_gap_games.cpp game/rt/vs_course.cpp game/rt/link_ext.cpp game/rt/view.cpp game/rt/audio.cpp game/rt/native.cpp game/rt/hud.cpp game/rt/touchless.cpp game/rt/vs_colours.cpp game/rt/vs_play.cpp game/rt/vs_flow.cpp game/rt/battle_music.cpp game/rt/battle_medley.cpp game/rt/battle.cpp game/rt/split_cam.cpp game/rt/split_view.cpp game/rt/camera.cpp game/rt/coop.cpp game/rt/present.cpp game/link.cpp game/arm7.cpp game/snd7.cpp game/card_rom.cpp game/rom_patch.cpp game/overlay.cpp game/rom_fill.cpp game/mg_pick.cpp game/skin.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp
    hal/model_host.cpp hal/gx_upload_bridge.cpp hal/ctor_bridge.cpp
    hal/anim_bridge.cpp hal/anim_ctor_bridge.cpp hal/clsn_vtable.cpp hal/bg_ctor_bridge.cpp
    hal/actor_itanium.cpp hal/game_runtime.cpp hal/game_classes.cpp)
target_include_directories(game_hal PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../include"
    "${CMAKE_CURRENT_SOURCE_DIR}/ntr/include")
target_compile_definitions(game_hal PRIVATE SM64DS_PLATFORM_PC SM64DS_PORT_GATE4B SM64DS_PORT_GATE8
    SM64DS_WHOLE_GAME PORT_REPO_ROOT="${GAME_PATH_ROOT}")
target_compile_options(game_hal PRIVATE -Wno-error=return-mismatch)

# Generated from the compiled objects (port/tools/wasm_sigs.py reads every
# function's exact wasm signature, defined and called):
#   game_aliases.c  forwarders for the manifests' file-holder aliases
#   game_layout.s   the ROM data and BSS the sources reference, from the
#                   user's ROM, in its own memory layout (not in git:
#                   Nintendo's bytes)
set(GAME_SIGS "${CMAKE_BINARY_DIR}/game_sigs.json")
set(GAME_ALIASES_C "${CMAKE_BINARY_DIR}/game_aliases.c")
add_custom_command(OUTPUT "${GAME_SIGS}"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/wasm_sigs.py" "${GAME_SIGS}"
            "${CMAKE_BINARY_DIR}/CMakeFiles/game_objs.dir" "${CMAKE_BINARY_DIR}/CMakeFiles/game_hal.dir"
            "${CMAKE_BINARY_DIR}/CMakeFiles/ntr.dir"
    DEPENDS $<TARGET_OBJECTS:game_objs> $<TARGET_OBJECTS:game_hal> ntr
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/wasm_sigs.py"
    COMMENT "wasm_sigs: the game's exact function signatures" VERBATIM)
add_custom_command(OUTPUT "${GAME_ALIASES_C}"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/game_aliases.py" "${GAME_SIGS}" "${GAME_ALIASES_C}"
    DEPENDS "${GAME_SIGS}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/game_aliases.py"
    COMMENT "game_aliases: file-holder forwarders" VERBATIM)
# The ROM's data and BSS in the ROM's own layout (port/tools/rom_layout.py):
# each needed module's region as one block, every symbols.txt name a weak
# label at its offset, pointers delinked to host symbols and functions.
set(GAME_LAYOUT_S "${CMAKE_BINARY_DIR}/game_layout.s")
# SM64DS_NO_ROM_BYTES: a build to share -- the ROM's own bytes left out (zeros), filled from the
# player's dump at start (game/rom_fill.cpp); the layout itself still comes from the builder's ROM
option(SM64DS_NO_ROM_BYTES "leave the ROM's own bytes out of the game's data (filled at start)" OFF)
set(ROM_LAYOUT_FLAGS "")
if(SM64DS_NO_ROM_BYTES)
    set(ROM_LAYOUT_FLAGS --no-rom-bytes)
endif()
# the names the toolchain's own libraries define: no ROM label may take one
set(GAME_HOSTLIB_SYMS "${CMAKE_BINARY_DIR}/hostlib_syms.txt")
get_filename_component(SM64DS_LLVM_BIN "${CMAKE_C_COMPILER}" DIRECTORY)
file(GLOB SM64DS_SYSROOT_LIBS "${CMAKE_SYSROOT}/lib/wasm32-wasip1/*.a")
add_custom_command(OUTPUT "${GAME_HOSTLIB_SYMS}"
    COMMAND "${SM64DS_LLVM_BIN}/llvm-nm" --defined-only --format=just-symbols ${SM64DS_SYSROOT_LIBS}
            > "${GAME_HOSTLIB_SYMS}"
    DEPENDS ${SM64DS_SYSROOT_LIBS}
    COMMENT "the host libraries' symbols" VERBATIM)
add_custom_command(OUTPUT "${GAME_LAYOUT_S}"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/rom_layout.py" "${SM64DS_ROM}" "${GAME_LAYOUT_S}"
            ${ROM_LAYOUT_FLAGS} --sigs "${GAME_SIGS}" --raw gArctanTable --raw FX_SinCosTable_:0x4000 --raw FX_AtanTable_:0x104 --deny-file "${GAME_HOSTLIB_SYMS}"
    DEPENDS "${GAME_SIGS}" "${GAME_HOSTLIB_SYMS}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/rom_layout.py" "${SM64DS_ROM}"
    COMMENT "rom_layout: the game's ROM data, in the ROM's layout" VERBATIM)

# wasm assembly: the wasm-targeted C driver assembles it (by its extension)
set_source_files_properties("${GAME_LAYOUT_S}" PROPERTIES LANGUAGE C)

# The module.
add_executable(game_guest "${GAME_ALIASES_C}" "${GAME_LAYOUT_S}"
    $<TARGET_OBJECTS:game_objs> $<TARGET_OBJECTS:game_hal>)
target_link_libraries(game_guest PRIVATE ntr)
# No section GC: a function whose every caller declares it with the wrong
# signature is referenced only through wasm-ld's mismatch stub, and the GC
# would drop the real definition the adapter (tools/sigfix.py) has to call.
target_link_options(game_guest PRIVATE -mexec-model=reactor -Wl,--error-limit=0 -Wl,--no-gc-sections
    "-Wl,-Map=${CMAKE_BINARY_DIR}/game_guest.map")

# SDK threads run as Asyncify fibers (game/game_rt.cpp): binaryen rewrites the
# module after linking so a fiber's call chain can unwind to the scheduler
# loop and rewind into another. The loop and the frame entry stay
# uninstrumented -- they ARE the host side.
find_program(SM64DS_WASM_OPT wasm-opt REQUIRED)
# First, function-pointer cast emulation: the game calls through pointers whose
# type differs from the target's (a void(void) hook called as void(void *)),
# which ARM tolerates and wasm's call_indirect traps on. --fpcast-emu gives
# every table function one calling shape, padding missing arguments with 0
# and dropping extras -- what the ARM calling convention did.
# Then the direct calls: wasm-ld links a call made under the wrong signature
# to an `unreachable` stub; port/tools/sigfix.py makes each stub an adapter
# that calls the real function the way the ARM calling convention did.
add_custom_command(TARGET game_guest POST_BUILD
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/sigfix.py" $<TARGET_FILE:game_guest>
    COMMENT "sigfix game_guest (signature-mismatch stubs -> adapters)"
    VERBATIM)
add_custom_command(TARGET game_guest POST_BUILD
    COMMAND ${SM64DS_WASM_OPT} $<TARGET_FILE:game_guest> --fpcast-emu
            --pass-arg=max-func-params@24 -g -o $<TARGET_FILE:game_guest>
    COMMENT "fpcast-emu game_guest (ARM-style function pointer casts)"
    VERBATIM)
add_custom_command(TARGET game_guest POST_BUILD
    COMMAND ${SM64DS_WASM_OPT} $<TARGET_FILE:game_guest> --asyncify
            --pass-arg=asyncify-removelist@game_rt_host_loop,game_frame,game_run,game_debug_trap_launcher_save,game_debug_launcher_saves,game_shot,game_run_shot -g -O1
            -o $<TARGET_FILE:game_guest>
    COMMENT "asyncify game_guest (SDK threads on fibers)"
    VERBATIM)

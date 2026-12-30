cmake_minimum_required(VERSION 3.16)
project(sm64ds-port C CXX)
include(CTest)
if(MSVC)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} /MAP")
    add_compile_options(/Oy-)
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# wasm32 host (port/cmake/wasm32-wasi.cmake): the 32-bit DS ABI inside a
# sandboxed module that the 64-bit host runs natively.
if(CMAKE_SYSTEM_PROCESSOR STREQUAL "wasm32")
    set(SM64DS_WASM ON)
    set(CMAKE_EXECUTABLE_SUFFIX ".wasm")   # the Generic platform resets the toolchain's
endif()

# Gate 1: compile the manifest slice out of ../src plus the HAL, link the
# smoke runner. 32-bit host only -- platform.h enforces it at compile time.

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# The matching toolchain selects C++ by an exact first-line //cpp marker even
# when a source keeps its historical .c path. Teach the host build the same
# rule so a verified language-mode migration cannot silently break a slice.
function(sm64ds_honor_cpp_markers source_var)
    foreach(source IN LISTS ${source_var})
        if(source MATCHES "\\.c$")
            file(STRINGS "${source}" first_line LIMIT_COUNT 1)
            if(first_line STREQUAL "//cpp")
                set_source_files_properties("${source}" PROPERTIES LANGUAGE CXX)
            endif()
        endif()
    endforeach()
endfunction()

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/slice_gate1.txt" SLICE_LINES)
set(SLICE_SOURCES "")
foreach(line IN LISTS SLICE_LINES)
    string(STRIP "${line}" line)
    if(line MATCHES "^#" OR line STREQUAL "")
        continue()
    endif()
    list(APPEND SLICE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../${line}")
endforeach()
sm64ds_honor_cpp_markers(SLICE_SOURCES)

add_executable(smoke
    tests/smoke.cpp
    hal/cstd_div.c
    hal/os_time.cpp
    hal/shims.cpp
    ${SLICE_SOURCES})

target_include_directories(smoke PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")

target_compile_definitions(smoke PRIVATE SM64DS_PLATFORM_PC)
if(MSVC)
    # The decomp C uses guest idioms MSVC warns about; keep the build quiet
    # enough that a NEW warning is visible. /W3 stays on.
    target_compile_options(smoke PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 2: the allocator family + torture smoke, its own binary so gate 1
# stays a stable baseline.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/slice_gate2.txt" SLICE2_LINES)
set(SLICE2_SOURCES "")
foreach(line IN LISTS SLICE2_LINES)
    string(STRIP "${line}" line)
    if(line MATCHES "^#" OR line STREQUAL "")
        continue()
    endif()
    list(APPEND SLICE2_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../${line}")
endforeach()
sm64ds_honor_cpp_markers(SLICE2_SOURCES)

add_executable(smoke_heap tests/smoke_heap.cpp hal/heap_globals.cpp tests/vram_note_stub.cpp ${SLICE2_SOURCES})
target_include_directories(smoke_heap PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_compile_definitions(smoke_heap PRIVATE SM64DS_PLATFORM_PC)
if(MSVC)
    target_compile_options(smoke_heap PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 3a: root heap + Memory:: layer over the gate-2 allocator.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/slice_gate3a.txt" SLICE3A_LINES)
set(SLICE3A_SOURCES "")
foreach(line IN LISTS SLICE3A_LINES)
    string(STRIP "${line}" line)
    if(line MATCHES "^#" OR line STREQUAL "")
        continue()
    endif()
    list(APPEND SLICE3A_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../${line}")
endforeach()
sm64ds_honor_cpp_markers(SLICE3A_SOURCES)

add_executable(smoke_roots tests/smoke_roots.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp tests/vram_note_stub.cpp
    ${SLICE2_SOURCES} ${SLICE3A_SOURCES})
target_include_directories(smoke_roots PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_compile_definitions(smoke_roots PRIVATE SM64DS_PLATFORM_PC)
if(MSVC)
    target_compile_options(smoke_roots PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# The ntr platform layer: imported host DS hardware (see ntr/README.md).
# Compiled as its own lib so every gate binary can link the pieces it needs.
add_library(ntr STATIC
    ntr/io.cpp ntr/gx.cpp ntr/texture.cpp ntr/ppu.cpp ntr/ppu2.cpp ntr/lz77.cpp
    ntr/rt.cpp ntr/runtime.cpp ntr/irq.cpp ntr/vram.cpp ntr/fs.cpp ntr/bmd.cpp)
target_include_directories(ntr PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ntr/include")
if(MSVC)
    target_compile_options(ntr PRIVATE /wd4311 /wd4312)
endif()

# Gate 3b: SharedFilePtr over the host card seam; assets come from the
# repo's extracted/ tree + asset catalog, root baked in (env-overridable).
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/slice_gate3b.txt" SLICE3B_LINES)
set(SLICE3B_SOURCES "")
foreach(line IN LISTS SLICE3B_LINES)
    string(STRIP "${line}" line)
    if(line MATCHES "^#" OR line STREQUAL "")
        continue()
    endif()
    list(APPEND SLICE3B_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../${line}")
endforeach()
sm64ds_honor_cpp_markers(SLICE3B_SOURCES)

get_filename_component(PORT_REPO_ROOT_ABS "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# Resolve hostgen symbols through the decomp's production enrollment table.  A
# reconstructed translation unit can own several symbols under one source path, so
# src/<symbol>.c|.cpp probing is no longer a valid source lookup.  Dedupe by resolved
# path: two requested symbols in the same TU must compile that TU once, not twice.
function(sm64ds_hostgen_symbols out_var)
    set(generated "")
    # Seen sources span every call: one TU can hold symbols from two gates (the
    # G3 immediates live together in GX_g3imm), and a second custom rule for the
    # same output is a configure error. Every target that links a later gate's
    # list links the earlier gates' lists too, so the TU is still compiled.
    get_property(seen_sources GLOBAL PROPERTY SM64DS_HOSTGEN_SEEN)
    foreach(sym IN LISTS ARGN)
        execute_process(
            COMMAND ${Python3_EXECUTABLE} "${PORT_REPO_ROOT_ABS}/tools/srcpath.py" "${sym}"
            WORKING_DIRECTORY "${PORT_REPO_ROOT_ABS}"
            RESULT_VARIABLE resolve_result
            OUTPUT_VARIABLE sym_rel
            ERROR_VARIABLE resolve_error
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT resolve_result EQUAL 0 OR sym_rel MATCHES ": not in src/$")
            message(FATAL_ERROR
                "hostgen source resolution failed for ${sym}: ${sym_rel}${resolve_error}")
        endif()
        set(sym_src "${PORT_REPO_ROOT_ABS}/${sym_rel}")
        if(NOT EXISTS "${sym_src}")
            message(FATAL_ERROR "hostgen resolved ${sym} to missing ${sym_rel}")
        endif()
        list(FIND seen_sources "${sym_src}" seen_index)
        if(NOT seen_index EQUAL -1)
            continue()
        endif()
        list(APPEND seen_sources "${sym_src}")
        set_property(GLOBAL APPEND PROPERTY SM64DS_HOSTGEN_SEEN "${sym_src}")
        string(REGEX REPLACE "\\.(c|cpp)$" ".cpp" sym_out_rel "${sym_rel}")
        set(sym_out "${CMAKE_BINARY_DIR}/host-src/${sym_out_rel}")
        add_custom_command(OUTPUT "${sym_out}"
            COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/hostgen.py"
                    --out "${CMAKE_BINARY_DIR}/host-src" ${sym}
            DEPENDS "${sym_src}"
                    "${PORT_REPO_ROOT_ABS}/tools/srcpath.py"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/hostgen.py"
            COMMENT "hostgen ${sym_rel}")
        list(APPEND generated "${sym_out}")
    endforeach()
    set(${out_var} "${generated}" PARENT_SCOPE)
endfunction()

# Drop slice entries that a hostgen copy already provides. A TU is compiled
# raw OR via hostgen, never both: both links it twice (TU promotion keeps
# merging files that a slice lists into files hostgen emits).
function(sm64ds_drop_hostgen_dupes list_var)
    get_property(seen GLOBAL PROPERTY SM64DS_HOSTGEN_SEEN)
    set(kept "")
    foreach(src IN LISTS ${list_var})
        get_filename_component(abs "${src}" ABSOLUTE)
        list(FIND seen "${abs}" idx)
        if(idx EQUAL -1)
            list(APPEND kept "${src}")
        endif()
    endforeach()
    set(${list_var} "${kept}" PARENT_SCOPE)
endfunction()

# Gate 4a: the game's display-list submission machinery over the ntr GX.
# These src/ files touch MMIO textually, so they build from hostgen-emitted
# copies under the build tree -- src/ itself is never edited.
set(GATE4A_SYMS
    G3_MultTransMtx33 G3_MultMtx43 G3_LoadMtx43 G3X_ClearFifo
    MI_SendGXCommandAsync MIi_FIFOCallback MIi_DMACallback OSi_EnterDmaCallback MI_WaitDma)
sm64ds_hostgen_symbols(GATE4A_GEN ${GATE4A_SYMS})

add_executable(smoke_gx tests/smoke_gx.cpp ${GATE4A_GEN})
target_include_directories(smoke_gx PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(smoke_gx PRIVATE ntr)
target_compile_definitions(smoke_gx PRIVATE SM64DS_PLATFORM_PC
    PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
if(MSVC)
    target_compile_options(smoke_gx PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 4b: the whole dExtSimpleModel_c pipeline. Adds the material-bind and matrix
# feeders to the hostgen set and the dExtSimpleModel_c/render slice on top of everything.
set(GATE4B_SYMS _ZN15ModelComponents13func_02044b30Ei G3_MultMtx33
    G3_LoadTexMtxEnv _ZN15ModelComponents13func_02044534EiP9Matrix4x3P7Vector3
    _ZN15ModelComponents13func_0204488cEiP7Vector3 VEC_Normalize
    # GX.cpp's texture/palette upload brackets select VRAM banks through the
    # VRAMCNT registers: GX_VramCnt.cpp writes them textually, so hostgen.
    GX_SetBankForTex)
sm64ds_hostgen_symbols(GATE4B_GEN ${GATE4B_SYMS})

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/slice_gate4b.txt" SLICE4B_LINES)
set(SLICE4B_SOURCES "")
foreach(line IN LISTS SLICE4B_LINES)
    string(STRIP "${line}" line)
    if(line MATCHES "^#" OR line STREQUAL "")
        continue()
    endif()
    list(APPEND SLICE4B_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../${line}")
endforeach()
sm64ds_honor_cpp_markers(SLICE4B_SOURCES)

# ROM constants (sine table, default matrices): generated locally from the
# extracted arm9 image so Nintendo bytes never enter the repo.
set(ROMDATA_C "${CMAKE_BINARY_DIR}/host-src/romdata.c")
add_custom_command(OUTPUT "${ROMDATA_C}"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/romdata.py" "${ROMDATA_C}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/romdata.py"
    COMMENT "romdata from extracted/arm9_dec.bin")

add_executable(smoke_model tests/smoke_model.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp
    hal/model_host.cpp hal/gx_upload_bridge.cpp hal/ctor_bridge.cpp
    ${SLICE2_SOURCES} ${SLICE3A_SOURCES} ${SLICE3B_SOURCES} ${SLICE4B_SOURCES}
    ${GATE4A_GEN} ${GATE4B_GEN} "${ROMDATA_C}")
target_include_directories(smoke_model PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(smoke_model PRIVATE ntr)
target_compile_definitions(smoke_model PRIVATE SM64DS_PLATFORM_PC
    PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
if(MSVC)
    target_compile_options(smoke_model PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 5: the fiber frame loop -- game-shaped frames, host-rastered.
add_executable(smoke_frames tests/smoke_frames.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp
    hal/model_host.cpp hal/gx_upload_bridge.cpp hal/ctor_bridge.cpp
    ${SLICE2_SOURCES} ${SLICE3A_SOURCES} ${SLICE3B_SOURCES} ${SLICE4B_SOURCES}
    ${GATE4A_GEN} ${GATE4B_GEN} "${ROMDATA_C}")
target_include_directories(smoke_frames PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(smoke_frames PRIVATE ntr)
target_compile_definitions(smoke_frames PRIVATE SM64DS_PLATFORM_PC
    PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
if(MSVC)
    target_compile_options(smoke_frames PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 4d: the catalog soak -- every model through the game pipeline.
add_executable(smoke_soak tests/smoke_soak.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp
    hal/model_host.cpp hal/gx_upload_bridge.cpp hal/ctor_bridge.cpp
    ${SLICE2_SOURCES} ${SLICE3A_SOURCES} ${SLICE3B_SOURCES} ${SLICE4B_SOURCES}
    ${GATE4A_GEN} ${GATE4B_GEN} "${ROMDATA_C}")
target_include_directories(smoke_soak PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(smoke_soak PRIVATE ntr)
target_compile_definitions(smoke_soak PRIVATE SM64DS_PLATFORM_PC
    PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
if(MSVC)
    target_compile_options(smoke_soak PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 8: collision -- the octree walk over real KCL data. cstd::sqrt
# drives the hardware sqrt unit through literal MMIO -> hostgen. The hostgen
# copy of src/cstd.cpp also defines FX_Div, so these targets drop
# hal/cstd_div.c.
set(GATE8_SYMS _ZN4cstd4sqrtEy FX_GetDivResult FX_InvAsync
    Matrix4x3_ApplyInPlaceToScale)
sm64ds_hostgen_symbols(GATE8_GEN ${GATE8_SYMS})

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/slice_gate8.txt" SLICE8_LINES)
set(SLICE8_SOURCES "")
foreach(line IN LISTS SLICE8_LINES)
    string(STRIP "${line}" line)
    if(line MATCHES "^#" OR line STREQUAL "")
        continue()
    endif()
    list(APPEND SLICE8_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../${line}")
endforeach()
sm64ds_honor_cpp_markers(SLICE8_SOURCES)

add_executable(smoke_clsn tests/smoke_clsn.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp
    hal/model_host.cpp hal/gx_upload_bridge.cpp hal/ctor_bridge.cpp
    hal/clsn_vtable.cpp hal/bg_ctor_bridge.cpp
    ${SLICE2_SOURCES} ${SLICE3A_SOURCES} ${SLICE3B_SOURCES} ${SLICE4B_SOURCES}
    ${SLICE8_SOURCES} ${GATE4A_GEN} ${GATE4B_GEN} ${GATE8_GEN} "${ROMDATA_C}")
target_include_directories(smoke_clsn PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(smoke_clsn PRIVATE ntr)
target_compile_definitions(smoke_clsn PRIVATE SM64DS_PLATFORM_PC
    PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
if(MSVC)
    target_compile_options(smoke_clsn PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 7: dExtAnmModel_c -- the game owns frame progression.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/slice_gate7.txt" SLICE7_LINES)
set(SLICE7_SOURCES "")
foreach(line IN LISTS SLICE7_LINES)
    string(STRIP "${line}" line)
    if(line MATCHES "^#" OR line STREQUAL "")
        continue()
    endif()
    list(APPEND SLICE7_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../${line}")
endforeach()
sm64ds_honor_cpp_markers(SLICE7_SOURCES)

add_executable(smoke_modelanim tests/smoke_modelanim.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp
    hal/model_host.cpp hal/gx_upload_bridge.cpp hal/ctor_bridge.cpp hal/anim_bridge.cpp hal/anim_ctor_bridge.cpp
    ${SLICE2_SOURCES} ${SLICE3A_SOURCES} ${SLICE3B_SOURCES} ${SLICE4B_SOURCES}
    ${SLICE7_SOURCES} ${GATE4A_GEN} ${GATE4B_GEN} "${ROMDATA_C}")
target_include_directories(smoke_modelanim PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(smoke_modelanim PRIVATE ntr)
target_compile_definitions(smoke_modelanim PRIVATE SM64DS_PLATFORM_PC
    PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
if(MSVC)
    target_compile_options(smoke_modelanim PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 6: the 2D sprite engine's software side. OAM::Load reads POWCNT
# textually -> hostgen; the rest of the slice is plain.
set(GATE6_SYMS _ZN3OAM4LoadEv)
sm64ds_hostgen_symbols(GATE6_GEN ${GATE6_SYMS})

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/slice_gate6.txt" SLICE6_LINES)
set(SLICE6_SOURCES "")
foreach(line IN LISTS SLICE6_LINES)
    string(STRIP "${line}" line)
    if(line MATCHES "^#" OR line STREQUAL "")
        continue()
    endif()
    # A TU hostgen already emits (OAM.cpp: OAM::Load reads POWCNT) must not
    # also compile raw -- that links the whole TU twice. Matching on the TU's
    # resolved path keeps this right when TU promotion renames the file.
    get_filename_component(slice6_abs "${CMAKE_CURRENT_SOURCE_DIR}/../${line}" ABSOLUTE)
    get_property(slice6_seen GLOBAL PROPERTY SM64DS_HOSTGEN_SEEN)
    list(FIND slice6_seen "${slice6_abs}" slice6_hostgen)
    if(NOT slice6_hostgen EQUAL -1)
        continue()
    endif()
    list(APPEND SLICE6_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../${line}")
endforeach()
sm64ds_honor_cpp_markers(SLICE6_SOURCES)

add_executable(smoke_oam tests/smoke_oam.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp
    hal/model_host.cpp hal/gx_upload_bridge.cpp hal/ctor_bridge.cpp hal/oam_bridge.cpp
    ${SLICE2_SOURCES} ${SLICE3A_SOURCES} ${SLICE3B_SOURCES} ${SLICE4B_SOURCES}
    ${SLICE6_SOURCES} ${GATE4A_GEN} ${GATE4B_GEN} ${GATE6_GEN} "${ROMDATA_C}")
target_include_directories(smoke_oam PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(smoke_oam PRIVATE ntr)
target_compile_definitions(smoke_oam PRIVATE SM64DS_PLATFORM_PC
    PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
if(MSVC)
    target_compile_options(smoke_oam PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 5b: the animation soak -- every compatible model+BCA pair.
add_executable(smoke_soak_anim tests/smoke_soak_anim.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp
    hal/model_host.cpp hal/gx_upload_bridge.cpp hal/ctor_bridge.cpp
    ${SLICE2_SOURCES} ${SLICE3A_SOURCES} ${SLICE3B_SOURCES} ${SLICE4B_SOURCES}
    ${GATE4A_GEN} ${GATE4B_GEN} "${ROMDATA_C}")
target_include_directories(smoke_soak_anim PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(smoke_soak_anim PRIVATE ntr)
target_compile_definitions(smoke_soak_anim PRIVATE SM64DS_PLATFORM_PC
    PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
if(MSVC)
    target_compile_options(smoke_soak_anim PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 4c: animation -- same slice (the 4c files live in slice_gate4b.txt),
# different driver: the piano posed by its BCA through the game's walk.
add_executable(smoke_anim tests/smoke_anim.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp
    hal/model_host.cpp hal/gx_upload_bridge.cpp hal/ctor_bridge.cpp
    ${SLICE2_SOURCES} ${SLICE3A_SOURCES} ${SLICE3B_SOURCES} ${SLICE4B_SOURCES}
    ${GATE4A_GEN} ${GATE4B_GEN} "${ROMDATA_C}")
target_include_directories(smoke_anim PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(smoke_anim PRIVATE ntr)
target_compile_definitions(smoke_anim PRIVATE SM64DS_PLATFORM_PC
    PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
if(MSVC)
    target_compile_options(smoke_anim PRIVATE /wd4311 /wd4312 /wd4068)
endif()

add_executable(smoke_fs tests/smoke_fs.cpp
    hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp tests/vram_note_stub.cpp
    ${SLICE2_SOURCES} ${SLICE3A_SOURCES} ${SLICE3B_SOURCES})
target_include_directories(smoke_fs PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_compile_definitions(smoke_fs PRIVATE SM64DS_PLATFORM_PC
    PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
if(MSVC)
    target_compile_options(smoke_fs PRIVATE /wd4311 /wd4312 /wd4068)
endif()

# Gate 9: the actor framework -- ArrowSignRight's full lifecycle (its smoke_actor test is gone: the actor
# runtime below and the whole game, port/game, link this slice now).
# One .c file carries C++ syntax (mwccarm accepted it); hostgen's
# emit-as-cpp with extern "C" wrap makes it legal.
set(GATE9_SYMS _ZN7fBase_c21AfterCleanupResourcesEj)
sm64ds_hostgen_symbols(GATE9_GEN ${GATE9_SYMS})

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/slice_gate9.txt" SLICE9_LINES)
set(SLICE9_SOURCES "")
foreach(line IN LISTS SLICE9_LINES)
    string(STRIP "${line}" line)
    if(line MATCHES "^#" OR line STREQUAL "")
        continue()
    endif()
    list(APPEND SLICE9_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../${line}")
endforeach()
sm64ds_honor_cpp_markers(SLICE9_SOURCES)
sm64ds_drop_hostgen_dupes(SLICE9_SOURCES)

# src/SharedFilePtr.cpp (slice 3b) holds the X::LoadFile(SharedFilePtr&)
# members of dExtSimpleModel_c, dExtFrameCtrl_c and dBgW_Kc, which call UpdateFileOffsets
# members only the gate-4b and gate-8 slices carry. The file compiles them on
# the host only where these say the slice that resolves them is linked.
foreach(sfp_target IN ITEMS smoke_model smoke_frames smoke_soak smoke_clsn
        smoke_modelanim smoke_oam smoke_soak_anim smoke_anim)
    target_compile_definitions(${sfp_target} PRIVATE SM64DS_PORT_GATE4B)
endforeach()
target_compile_definitions(smoke_clsn PRIVATE SM64DS_PORT_GATE8)

# The actor slice: the hosted actors and their link closure, grown with
# port/tools/grow_slice.py. Heavy subsystems it calls into (player, stage
# scene, particles, sound) are stubbed in hal/actor_stubs.cpp instead.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/slice_actors.txt" SLICE_ACTORS_LINES)
set(SLICE_ACTORS_SOURCES "")
foreach(line IN LISTS SLICE_ACTORS_LINES)
    string(STRIP "${line}" line)
    if(line MATCHES "^#" OR line STREQUAL "")
        continue()
    endif()
    list(APPEND SLICE_ACTORS_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../${line}")
endforeach()
sm64ds_honor_cpp_markers(SLICE_ACTORS_SOURCES)
sm64ds_drop_hostgen_dupes(SLICE_ACTORS_SOURCES)
# Files port/tools/hostfix.py patches compile from a build-tree copy instead.
foreach(fixed IN ITEMS src/game/actors/d_a_coin.cpp)
    set(fixed_src "${CMAKE_CURRENT_SOURCE_DIR}/../${fixed}")
    set(fixed_out "${CMAKE_BINARY_DIR}/hostfix/${fixed}")
    list(FIND SLICE_ACTORS_SOURCES "${fixed_src}" fixed_idx)
    if(NOT fixed_idx EQUAL -1)
        add_custom_command(OUTPUT "${fixed_out}"
            COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/hostfix.py" "${fixed}" "${fixed_out}"
            WORKING_DIRECTORY "${PORT_REPO_ROOT_ABS}"
            DEPENDS "${fixed_src}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/hostfix.py"
            COMMENT "hostfix ${fixed}" VERBATIM)
        list(REMOVE_AT SLICE_ACTORS_SOURCES ${fixed_idx})
        list(APPEND SLICE_ACTORS_SOURCES "${fixed_out}")
    endif()
endforeach()

# ---- the actor runtime (wasm32 hosts) ------------------------------------------
# The actor framework (gate 9) plus the hosted actors' link closure
# (slice_actors.txt), the Itanium-ABI pieces no src/ TU defines yet
# (hal/actor_itanium.cpp), stand-ins for unhosted subsystems
# (hal/actor_stubs.cpp), and the ROM data the closure reads, generated from the
# user's ROM by port/tools/romsyms.py (port/actor_romsyms.txt lists the names).
if(SM64DS_WASM)
    set(SM64DS_ROM "" CACHE FILEPATH "your EU cartridge dump (ROM data for the actor runtime)")
    set(ACTOR_ROMSYMS_C "${CMAKE_BINARY_DIR}/actor_romsyms.c")
    if(SM64DS_ROM)
        file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/actor_romsyms.txt" ACTOR_ROMSYMS_LINES)
        list(FILTER ACTOR_ROMSYMS_LINES EXCLUDE REGEX "^#|^$")
        add_custom_command(OUTPUT "${ACTOR_ROMSYMS_C}"
            COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/romsyms.py"
                    "${SM64DS_ROM}" "${ACTOR_ROMSYMS_C}" ${ACTOR_ROMSYMS_LINES}
                    --raw gArctanTable
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/actor_romsyms.txt"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/romsyms.py" "${SM64DS_ROM}"
            COMMENT "romsyms: actor runtime data from the ROM"
            VERBATIM)
    elseif(NOT EXISTS "${ACTOR_ROMSYMS_C}")
        message(STATUS "SM64DS_ROM not set and no ${ACTOR_ROMSYMS_C}: actor targets will not link")
    endif()
    # per-actor file-holder ctors/dtors, from the manifests' alias tables
    file(GLOB_RECURSE SM64DS_MANIFESTS "${PORT_REPO_ROOT_ABS}/config/tu_manifest.d/*.json")
    set(HOST_ALIASES_C "${CMAKE_BINARY_DIR}/host_aliases.c")
    add_custom_command(OUTPUT "${HOST_ALIASES_C}"
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/host_aliases.py" "${HOST_ALIASES_C}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/host_aliases.py" ${SM64DS_MANIFESTS}
        COMMENT "host_aliases: file-holder forwarders" VERBATIM)
    set(SM64DS_ACTOR_RUNTIME "${HOST_ALIASES_C}"
        hal/heap_globals.cpp hal/os_arena.cpp hal/heap_vtable.cpp hal/fs.cpp
        hal/model_host.cpp hal/gx_upload_bridge.cpp hal/ctor_bridge.cpp
        hal/anim_bridge.cpp hal/anim_ctor_bridge.cpp hal/clsn_vtable.cpp hal/bg_ctor_bridge.cpp
        ${SLICE2_SOURCES} ${SLICE3A_SOURCES} ${SLICE3B_SOURCES} ${SLICE4B_SOURCES}
        ${SLICE7_SOURCES} ${SLICE8_SOURCES} ${SLICE9_SOURCES} ${SLICE_ACTORS_SOURCES}
        hal/actor_itanium.cpp hal/actor_stubs.cpp "${ACTOR_ROMSYMS_C}"
        ${GATE4A_GEN} ${GATE4B_GEN} ${GATE8_GEN} ${GATE9_GEN} "${ROMDATA_C}")
    # mwccarm-era control flow: gotos that jump past an initialised local are
    # legal to CodeWarrior and MSVC, an error to standard C++. clang accepts them
    # under -fms-compatibility (as -Wmicrosoft-goto) without touching src/.
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/../src/game/actors/d_a_krb.cpp
        PROPERTIES COMPILE_OPTIONS "-fms-compatibility;-Wno-microsoft-goto")

    function(sm64ds_actor_target target)
        target_include_directories(${target} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../include")
        target_link_libraries(${target} PRIVATE ntr)
        target_compile_definitions(${target} PRIVATE SM64DS_PLATFORM_PC
            SM64DS_PORT_GATE4B SM64DS_PORT_GATE8 PORT_REPO_ROOT="${PORT_REPO_ROOT_ABS}")
        target_compile_options(${target} PRIVATE -Wno-error=return-mismatch)
        target_link_options(${target} PRIVATE -Wl,--error-limit=0)
    endfunction()

    # Probe: one Goomba through the game's actor system, headless.
    add_executable(actor_probe EXCLUDE_FROM_ALL viewer/guest/actor_probe.cpp ${SM64DS_ACTOR_RUNTIME})
    sm64ds_actor_target(actor_probe)

    # The Metal viewer's guest (port/viewer): stage, player model and the
    # actor runtime, as a wasm32 REACTOR module (exports, no main) that
    # port/viewer/host recompiles to C with wasm2c and drives frame by frame.
    add_executable(viewer_guest viewer/guest/viewer_guest.cpp ${SM64DS_ACTOR_RUNTIME})
    sm64ds_actor_target(viewer_guest)
    target_link_options(viewer_guest PRIVATE -mexec-model=reactor)
endif()

# The whole game (port/game): every src/ TU for the wasm32 sandbox.
if(SM64DS_WASM)
    include("${CMAKE_CURRENT_SOURCE_DIR}/game/game.cmake")
endif()

# wasm32 fiber backend (port/ntr/rt.cpp): the targets that drive rt_run are
# rewritten by binaryen's Asyncify after linking, so SVC_WaitVBlankIntr can
# unwind the game's call chain back to the host loop and rewind into it next
# frame. ntr_rt_host_loop stays uninstrumented -- it IS the host fiber.
if(SM64DS_WASM)
    find_program(SM64DS_WASM_OPT wasm-opt REQUIRED)
    foreach(fiber_target IN ITEMS smoke_frames smoke_modelanim)
        add_custom_command(TARGET ${fiber_target} POST_BUILD
            COMMAND ${SM64DS_WASM_OPT} $<TARGET_FILE:${fiber_target}> --asyncify
                    --pass-arg=asyncify-removelist@ntr_rt_host_loop -g -O1
                    -o $<TARGET_FILE:${fiber_target}>
            COMMENT "asyncify ${fiber_target} (wasm32 fiber backend)"
            VERBATIM)
    endforeach()
endif()

if(BUILD_TESTING)
    set(PORT_SMOKE_TARGETS
        smoke
        smoke_heap
        smoke_roots
        smoke_gx
        smoke_model
        smoke_frames
        smoke_soak
        smoke_clsn
        smoke_modelanim
        smoke_oam
        smoke_soak_anim
        smoke_anim
        smoke_fs)
    foreach(smoke_target IN LISTS PORT_SMOKE_TARGETS)
        if(SM64DS_WASM)
            # wasmtime compiles the module to native code; the repo is mapped
            # at its own absolute path so PORT_REPO_ROOT opens unchanged.
            add_test(NAME ${smoke_target}
                COMMAND ${SM64DS_WASMTIME} run
                        "--dir=${PORT_REPO_ROOT_ABS}::${PORT_REPO_ROOT_ABS}"
                        $<TARGET_FILE:${smoke_target}>)
        else()
            add_test(NAME ${smoke_target} COMMAND $<TARGET_FILE:${smoke_target}>)
        endif()
        set_tests_properties(${smoke_target} PROPERTIES
            WORKING_DIRECTORY "${PORT_REPO_ROOT_ABS}")
    endforeach()
endif()

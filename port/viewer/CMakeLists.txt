# The Metal viewer: a native macOS host around the recompiled viewer guest.
#
#   guest  port/viewer/guest/viewer_guest.cpp -> viewer_guest.wasm (port/ build,
#          wasm32 toolchain) -> C via wasm2c, here
#   host   AppKit + Metal (main.mm), the WASI shim, and the wasm2c runtime
#
# Build with port/viewer/build.sh, which runs both halves in order.
cmake_minimum_required(VERSION 3.20)
project(sm64ds-viewer C CXX OBJCXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_OBJCXX_STANDARD 17)

set(SM64DS_GUEST_WASM "" CACHE FILEPATH "viewer_guest.wasm from the port/ wasm32 build")
if(NOT EXISTS "${SM64DS_GUEST_WASM}")
    message(FATAL_ERROR "set SM64DS_GUEST_WASM to the built viewer_guest.wasm")
endif()

find_program(WASM2C wasm2c REQUIRED)
get_filename_component(WABT_PREFIX "${WASM2C}" DIRECTORY)
get_filename_component(WABT_PREFIX "${WABT_PREFIX}" DIRECTORY)
set(WASM2C_RT "${WABT_PREFIX}/share/wabt/wasm2c")
set(WASM2C_INC "${WABT_PREFIX}/include")

# Static recompilation: the guest module becomes plain C, compiled with clang.
set(GEN "${CMAKE_BINARY_DIR}/gen")
add_custom_command(
    OUTPUT "${GEN}/viewer_guest.c" "${GEN}/viewer_guest.h"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${GEN}"
    COMMAND ${WASM2C} "${SM64DS_GUEST_WASM}" -n viewer -o "${GEN}/viewer_guest.c"
    DEPENDS "${SM64DS_GUEST_WASM}"
    COMMENT "wasm2c: recompiling the viewer guest to C")

add_library(guest STATIC
    "${GEN}/viewer_guest.c"
    "${WASM2C_RT}/wasm-rt-impl.c"
    "${WASM2C_RT}/wasm-rt-mem-impl.c"
    "${WASM2C_RT}/wasm-rt-exceptions-impl.c"
    host/guest_calls.c
    host/wasi_shim.cpp
    host/guest_vm.cpp)
target_include_directories(guest PUBLIC "${GEN}" "${WASM2C_INC}" "${WASM2C_RT}" host)
# wabt's setjmp buffer is too small for sigsetjmp on macOS; see the header.
target_compile_options(guest PUBLIC
    "SHELL:-include \"${CMAKE_CURRENT_SOURCE_DIR}/host/wasm_rt_macos_fix.h\"")
option(SM64DS_GUEST_BOUNDS_CHECK "explicit bounds checks instead of guard pages" OFF)
if(SM64DS_GUEST_BOUNDS_CHECK)
    target_compile_definitions(guest PUBLIC WASM_RT_MEMCHECK_BOUNDS_CHECK=1)
endif()
# The generated C is one large translation unit; -O2 is plenty and keeps
# compile time sane. Its unused-function noise is not ours to fix.
set_source_files_properties("${GEN}/viewer_guest.c" PROPERTIES
    COMPILE_OPTIONS "-O2;-w")

add_executable(viewer_probe host/probe.cpp)
target_link_libraries(viewer_probe PRIVATE guest)

add_executable(sm64ds_viewer host/main.mm)
target_link_libraries(sm64ds_viewer PRIVATE guest
    "-framework AppKit" "-framework Metal" "-framework MetalKit"
    "-framework QuartzCore" "-framework ImageIO" "-framework CoreServices"
    "-framework UniformTypeIdentifiers")
target_compile_options(sm64ds_viewer PRIVATE -fobjc-arc)
get_filename_component(SM64DS_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
target_compile_definitions(sm64ds_viewer PRIVATE SM64DS_REPO_ROOT="${SM64DS_REPO_ROOT}")
# The shader source ships next to the binary and is compiled at startup.
add_custom_command(TARGET sm64ds_viewer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/host/shaders.metal"
            "$<TARGET_FILE_DIR:sm64ds_viewer>/shaders.metal")

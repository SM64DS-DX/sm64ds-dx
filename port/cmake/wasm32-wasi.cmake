# Toolchain: the port as a 32-bit WebAssembly module (wasm32-wasip1).
#
# Why wasm32 on a 64-bit host: the recovered ABI is 32-bit (4-byte pointers,
# in-place file-offset rebasing, `(u32)&x` round-trips), and Apple Silicon can
# neither run 32-bit code nor map memory below 4 GiB. A wasm32 module keeps the
# DS ABI exactly -- 4-byte pointers, little-endian, linear memory from address
# 0 -- while the host runs it as native 64-bit code: ahead-of-time compiled by
# wasmtime, or translated to C by wasm2c and built with clang (recomp-style:
# every guest address is base + offset into one sandboxed memory).
#
# Memory map inside the module:
#   0x00000000 .. 0x00ffffff  C shadow stack (--stack-first)
#   0x02000000 .. 0x070007ff  DS regions (main RAM, I/O, palettes, VRAM, OAM),
#                             kept free so ntr::io_init maps them in place
#   0x08000000 ..             program data, then the C heap
#
# Usage:
#   cmake -S port -B build/port-wasm -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=port/cmake/wasm32-wasi.cmake
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR wasm32)

set(SM64DS_LLVM_ROOT "/opt/homebrew/opt/llvm" CACHE PATH "LLVM with the wasm32 target")
set(SM64DS_WASI_SYSROOT "/opt/homebrew/share/wasi-sysroot" CACHE PATH "wasi-libc + libc++ sysroot")

set(CMAKE_C_COMPILER "${SM64DS_LLVM_ROOT}/bin/clang")
set(CMAKE_CXX_COMPILER "${SM64DS_LLVM_ROOT}/bin/clang++")
set(CMAKE_AR "${SM64DS_LLVM_ROOT}/bin/llvm-ar")
set(CMAKE_RANLIB "${SM64DS_LLVM_ROOT}/bin/llvm-ranlib")
set(CMAKE_C_COMPILER_TARGET wasm32-unknown-wasip1)
set(CMAKE_CXX_COMPILER_TARGET wasm32-unknown-wasip1)
set(CMAKE_SYSROOT "${SM64DS_WASI_SYSROOT}")
set(CMAKE_EXECUTABLE_SUFFIX ".wasm")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# wasi-libc gates its POSIX emulation (mmap, signals, clocks) behind these.
set(SM64DS_WASI_DEFS "-D_WASI_EMULATED_MMAN -D_WASI_EMULATED_SIGNAL -D_WASI_EMULATED_PROCESS_CLOCKS")
# Line tables: wasmtime prints symbolized guest backtraces with file:line.
set(CMAKE_C_FLAGS_INIT "${SM64DS_WASI_DEFS} -gline-tables-only")
set(CMAKE_CXX_FLAGS_INIT "${SM64DS_WASI_DEFS} -fno-exceptions -gline-tables-only")
# --no-wasm-opt: clang otherwise runs binaryen behind our back, which drops the
# name section; asyncify runs it explicitly where the fiber backend needs it.
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "--no-wasm-opt -Wl,--stack-first -Wl,-z,stack-size=16777216 -Wl,--global-base=134217728 -Wl,--max-memory=2147483648 -lwasi-emulated-mman -lwasi-emulated-signal -lwasi-emulated-process-clocks")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

# CTest runs each .wasm through wasmtime (AOT-compiled to native arm64), with
# the repo mapped at its own absolute path so PORT_REPO_ROOT resolves inside.
find_program(SM64DS_WASMTIME wasmtime REQUIRED)

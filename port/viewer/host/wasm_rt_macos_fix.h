// Force-included into every TU of the recompiled guest (see CMakeLists.txt).
//
// wabt's wasm-rt.h stores its trap context in a `jmp_buf` but fills it with
// sigsetjmp(). On macOS sigjmp_buf is one int LONGER than jmp_buf (_JBLEN + 1:
// the saved-mask flag), so every trap setup writes 4 bytes past the runtime's
// buffer -- here onto its unwind-target pointer -- and the next trap jumps
// through garbage (EXC_ARM_DA_ALIGN, "possible pointer authentication failure").
//
// BSD setjmp/longjmp already save and restore the signal mask on macOS and fit
// jmp_buf exactly, so use them instead.
#pragma once
#include "wasm-rt.h"

#if defined(__APPLE__)
#undef WASM_RT_SETJMP_TRAP_SETBUF
#undef WASM_RT_SETJMP_EXN_SETBUF
#undef WASM_RT_LONGJMP_UNCHECKED
#define WASM_RT_SETJMP_TRAP_SETBUF(buf) setjmp(buf)
#define WASM_RT_SETJMP_EXN_SETBUF(buf) setjmp(buf)
#define WASM_RT_LONGJMP_UNCHECKED(buf, val) longjmp(buf, val)
#endif

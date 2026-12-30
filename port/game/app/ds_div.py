#!/usr/bin/env python3
"""Give the wasm2c output the DS's integer division instead of WebAssembly's.

WebAssembly traps on a zero divisor (and on INT_MIN / -1); the DS's runtime
divide (_s32_div_f / _u32_div_f, src/_s32_div_f.c) never does: a zero divisor
returns the dividend as the quotient and 0 as the remainder, and INT_MIN / -1
is INT_MIN. Game code relies on that -- e.g. dExtFrameCtrl_c::Advance takes
`% len` of a zero-length animation -- so a trap here is a crash the cartridge
never has. Rewrites the DIV_S / REM_S / DIVREM_U macros in game_guest-impl.h.

usage: ds_div.py <gen dir>
"""
import re, sys, pathlib

path = pathlib.Path(sys.argv[1]) / "game_guest-impl.h"
src = path.read_text()
new = {
    "DIV_S": ("#define DIV_S(ut, min, x, y)                       \\\n"
              "  ((UNLIKELY((y) == 0))                  ? (ut)(x)   \\\n"
              "   : (UNLIKELY((x) == min && (y) == -1)) ? (ut)(min) \\\n"
              "                                         : (ut)((x) / (y)))\n"),
    "REM_S": ("#define REM_S(ut, min, x, y)                       \\\n"
              "  ((UNLIKELY((y) == 0))                  ? (ut)0     \\\n"
              "   : (UNLIKELY((x) == min && (y) == -1)) ? 0         \\\n"
              "                                         : (ut)((x) % (y)))\n"),
}
for name, body in new.items():
    pat = re.compile(r"#define %s\(ut, min, x, y\)(?:[^\n]*\\\n)+[^\n]*\n" % name)
    src, n = pat.subn(lambda m: body, src)
    if n != 1:
        sys.exit(f"ds_div: {name} not found once in {path}")
pat = re.compile(r"#define DIVREM_U\(op, x, y\) \\\n[^\n]*\n\n#define DIV_U\(x, y\) DIVREM_U\(/, x, y\)\n#define REM_U\(x, y\) DIVREM_U\(%, x, y\)\n")
src, n = pat.subn(lambda m: "#define DIV_U(x, y) (UNLIKELY((y) == 0) ? (x) : (x) / (y))\n"
                             "#define REM_U(x, y) (UNLIKELY((y) == 0) ? 0 * (x) : (x) % (y))\n", src)
if n != 1:
    sys.exit(f"ds_div: DIVREM_U not found once in {path}")
path.write_text(src)

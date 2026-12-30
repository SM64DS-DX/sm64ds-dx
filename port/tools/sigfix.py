#!/usr/bin/env python3
"""Turn wasm-ld's signature-mismatch stubs into adapters.

When one object calls a function under a different signature than its
definition -- an extern with an extra argument, a void function whose result a
caller reads, a by-value struct an old declaration spells as words -- wasm-ld
links the call to a stub named `signature_mismatch:F` whose body is
`unreachable`. ARM never noticed these: extra arguments sat in unused
registers, missing ones were whatever the registers held, and a void result
was whatever r0 held. This rewrites each stub's body to call F the way the ARM
calling convention effectively did, argument by argument:

    same type                     passed through
    caller has fewer arguments    the missing ones are 0
    caller has more               the extras are dropped
    i32  -> i64                   zero-extended
    i64  -> i32 (or f64 -> i32)   the value goes to memory and its address is
                                  passed: a by-value struct, which wasm passes
                                  as a pointer to a copy (sigfix_spill_* in
                                  hal/game_runtime.cpp)
    f32 <-> i32                   reinterpreted (soft-float bits)
and the result: dropped if the caller wants none, 0 if F returns none.

    python port/tools/sigfix.py <module.wasm>     (rewrites it in place)
"""
import pathlib
import re
import shutil
import subprocess
import sys

VT = {0x7F: "i32", 0x7E: "i64", 0x7D: "f32", 0x7C: "f64"}


def uleb(b, i):
    r = s = 0
    while True:
        x = b[i]
        i += 1
        r |= (x & 0x7F) << s
        s += 7
        if not x & 0x80:
            return r, i


def enc_uleb(v):
    out = bytearray()
    while True:
        x = v & 0x7F
        v >>= 7
        if v:
            out.append(x | 0x80)
        else:
            out.append(x)
            return bytes(out)


def main():
    path = pathlib.Path(sys.argv[1])
    b = bytearray(path.read_bytes())
    assert b[:4] == b"\0asm"
    sections = []                     # (id, start of payload, end)
    i = 8
    while i < len(b):
        sid = b[i]
        size, j = uleb(b, i + 1)
        sections.append((sid, j, j + size, i))
        i = j + size

    types, func_types, n_imported = [], [], 0
    names = {}
    code = None
    for sid, s, e, hdr in sections:
        if sid == 1:                                   # types
            n, k = uleb(b, s)
            for _ in range(n):
                assert b[k] == 0x60
                k += 1
                np_, k = uleb(b, k)
                params = [VT[b[k + t]] for t in range(np_)]
                k += np_
                nr, k = uleb(b, k)
                results = [VT[b[k + t]] for t in range(nr)]
                k += nr
                types.append((params, results))
        elif sid == 2:                                 # imports: count functions
            n, k = uleb(b, s)
            for _ in range(n):
                ml, k = uleb(b, k); k += ml
                fl, k = uleb(b, k); k += fl
                kind = b[k]; k += 1
                if kind == 0:
                    t, k = uleb(b, k)
                    func_types.append(t)
                    n_imported += 1
                elif kind == 1:
                    k += 1
                    flags, k = uleb(b, k); _, k = uleb(b, k)
                    if flags & 1: _, k = uleb(b, k)
                elif kind == 2:
                    flags, k = uleb(b, k); _, k = uleb(b, k)
                    if flags & 1: _, k = uleb(b, k)
                elif kind == 3:
                    k += 2
                else:
                    k += 1; _, k = uleb(b, k)
        elif sid == 3:                                 # function -> type
            n, k = uleb(b, s)
            for _ in range(n):
                t, k = uleb(b, k)
                func_types.append(t)
        elif sid == 10:
            code = (s, e, hdr)
        elif sid == 0:
            nl, k = uleb(b, s)
            if bytes(b[k:k + nl]) == b"name":
                k += nl
                while k < e:
                    sub = b[k]
                    ssize, k2 = uleb(b, k + 1)
                    if sub == 1:                       # function names
                        n, m = uleb(b, k2)
                        for _ in range(n):
                            idx, m = uleb(b, m)
                            ln, m = uleb(b, m)
                            names[idx] = bytes(b[m:m + ln]).decode("utf-8", "replace")
                            m += ln
                    k = k2 + ssize

    by_name = {v: k for k, v in names.items()}
    spill = {"i64": by_name.get("sigfix_spill_i64"), "f64": by_name.get("sigfix_spill_f64")}
    # wasm-ld's `signature_mismatch:F`, and clang's per-TU `.LF_bitcast_invalid`
    # (a call through a cast to an incompatible function type)
    stubs = {}
    for idx, n in names.items():
        if n.startswith("signature_mismatch:"):
            stubs[idx] = n[len("signature_mismatch:"):]
        else:
            m = re.match(r"^\.L(.+?)_bitcast_invalid(?:\.\d+)?$", n)
            if m:
                stubs[idx] = m.group(1)
    if not stubs:
        print("sigfix: no signature-mismatch stubs", file=sys.stderr)
        return

    zero = {"i32": b"\x41\x00", "i64": b"\x42\x00", "f32": b"\x43" + bytes(4), "f64": b"\x44" + bytes(8)}

    def adapter(stub_idx, target_idx):
        p_from, r_from = types[func_types[stub_idx]]
        p_to, r_to = types[func_types[target_idx]]
        out = bytearray(b"\x00")                       # no locals
        for j, t in enumerate(p_to):
            if j >= len(p_from):
                out += zero[t]
                continue
            f = p_from[j]
            out += b"\x20" + enc_uleb(j)               # local.get j
            if f == t:
                pass
            elif f == "i32" and t == "i64":
                out += b"\xAD"                         # i64.extend_i32_u
            elif f in ("i64", "f64") and t == "i32" and spill[f] is not None:
                out += b"\x10" + enc_uleb(spill[f])     # by-value struct: its address
            elif f == "i64" and t == "i32":
                out += b"\xA7"                         # i32.wrap_i64
            elif f == "f32" and t == "i32":
                out += b"\xBC"
            elif f == "i32" and t == "f32":
                out += b"\xBE"
            else:
                out += b"\x1A" + zero[t]               # drop, pass 0
        out += b"\x10" + enc_uleb(target_idx)           # call F
        if r_to and not r_from:
            out += b"\x1A"                             # drop the result
        elif r_from and not r_to:
            out += zero[r_from[0]]
        elif r_from and r_to and r_from[0] != r_to[0]:
            out += b"\x1A" + zero[r_from[0]]
        out += b"\x0B"
        return bytes(out)

    # re-encode the code section with the stubs' new bodies
    cs, ce, chdr = code
    n, k = uleb(b, cs)
    bodies = []
    for fi in range(n):
        size, k2 = uleb(b, k)
        bodies.append(bytes(b[k2:k2 + size]))
        k = k2 + size
    fixed, missing = 0, []
    # wasm-ld names C++ functions demangled ("IRQ::SetFIQState(bool)") while a stub carries the mangled symbol
    # (".L_ZN3IRQ11SetFIQStateEb_bitcast_invalid"): look those up by their demangled name too
    mangled = sorted({f for f in stubs.values() if f.startswith("_Z") and f not in by_name})
    demangled = {}
    filt = shutil.which("c++filt") or shutil.which("llvm-cxxfilt")
    if mangled and filt:
        out = subprocess.run([filt], input="\n".join(mangled) + "\n", capture_output=True, text=True).stdout.splitlines()
        demangled = dict(zip(mangled, out))
    for idx, fname in stubs.items():
        tgt = by_name.get(fname)
        if tgt is None and fname in demangled:
            tgt = by_name.get(demangled[fname])
        if tgt is None:
            missing.append(fname)
            continue
        bodies[idx - n_imported] = adapter(idx, tgt)
        fixed += 1
    payload = enc_uleb(n) + b"".join(enc_uleb(len(x)) + x for x in bodies)
    new = bytes(b[:chdr]) + b"\x0A" + enc_uleb(len(payload)) + payload + bytes(b[ce:])
    path.write_bytes(new)
    print(f"sigfix: {fixed} stubs became adapters", file=sys.stderr)
    for m in missing:
        print(f"  no definition for {m}", file=sys.stderr)
    if missing:   # each would stay an `unreachable` stub: a crash the first time the call runs
        print(f"sigfix: {len(missing)} stub(s) left as traps -- give each a definition (or fix the caller's type)", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()

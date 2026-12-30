#!/usr/bin/env python3
"""Exact wasm signatures of every function a set of objects defines or calls.

WebAssembly checks call signatures exactly: a forwarder, a function pointer
taken from ROM data, or a HAL replacement declared with a guessed C prototype
links (with a "signature mismatch" warning) and then traps when called. The
compiled objects already know the truth -- each defined function's type, and
each undefined one's as its callers declared it -- so the generators read it
from there instead of guessing.

    python port/tools/wasm_sigs.py <out.json> <object or dir>...

Output: {"defined_funcs": {name: sig}, "undefined_funcs": {name: sig},
         "defined_data": [...], "undefined_data": [...]}
where sig is "i32,i32->i32" ("->" alone for void(void)).
"""
import json
import pathlib
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

TYPE = re.compile(r"^ - type\[(\d+)\] \((.*)\) -> (.*)$")
IMPORT_FUNC = re.compile(r"^ - func\[(\d+)\] sig=(\d+) <([^>]+)> <- ")
FUNC = re.compile(r"^ - func\[(\d+)\] sig=(\d+) <([^>]+)>$")
SYM_F = re.compile(r"^   - \d+: F <([^>]+)> func=(\d+) \[ ?(undefined )?")
SYM_D = re.compile(r"^   - \d+: D <([^>]+)>(.*)$")


def sig_text(params, result):
    p = ",".join(x.strip() for x in params.split(",") if x.strip())
    r = "" if result.strip() == "nil" else result.strip()
    return f"{p}->{r}"


def scan(obj):
    out = subprocess.run(["wasm-objdump", "-x", str(obj)], capture_output=True, text=True).stdout
    types, fsig = {}, {}
    res = {"df": {}, "uf": {}, "dd": set(), "ud": set(), "obj": str(obj)}
    section = None
    for line in out.splitlines():
        if line and not line.startswith(" "):
            section = line.split("[")[0].split(":")[0]
            continue
        if section == "Type":
            m = TYPE.match(line)
            if m:
                types[int(m.group(1))] = sig_text(m.group(2), m.group(3))
        elif section in ("Import", "Function"):
            m = IMPORT_FUNC.match(line) or FUNC.match(line)
            if m:
                fsig[int(m.group(1))] = types.get(int(m.group(2)))
        elif section == "Custom":
            m = SYM_F.match(line)
            if m:
                name = m.group(1)
                if name.startswith("env."):
                    name = name[4:]
                sig = fsig.get(int(m.group(2)))
                (res["uf"] if m.group(3) else res["df"]).setdefault(name, sig)
                continue
            m = SYM_D.match(line)
            if m:
                (res["ud"] if "undefined" in m.group(2) else res["dd"]).add(m.group(1))
    return res


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    objs = []
    for a in sys.argv[2:]:
        p = pathlib.Path(a)
        objs += sorted(p.rglob("*.obj")) + sorted(p.rglob("*.o")) if p.is_dir() else [p]
    df, uf, dd, ud = {}, {}, set(), set()
    callers = {}                       # undefined func -> {sig: [objects]}
    with ThreadPoolExecutor(12) as ex:
        for r in ex.map(scan, objs):
            df.update(r["df"])
            for k, v in r["uf"].items():
                uf.setdefault(k, v)
                callers.setdefault(k, {}).setdefault(v, []).append(pathlib.Path(r["obj"]).name)
            dd |= r["dd"]
            ud |= r["ud"]
    data = {"defined_funcs": df, "undefined_funcs": {k: v for k, v in uf.items() if k not in df},
            "defined_data": sorted(dd), "undefined_data": sorted(ud - dd),
            "call_sigs": {k: v for k, v in callers.items() if k not in df or len(v) > 1 or
                          any(s != df.get(k) for s in v)}}
    pathlib.Path(sys.argv[1]).write_text(json.dumps(data, indent=0))
    print(f"wasm_sigs: {len(objs)} objects, {len(df)} functions defined, {len(data['undefined_funcs'])} called "
          f"but undefined, {len(data['undefined_data'])} data undefined", file=sys.stderr)


if __name__ == "__main__":
    main()

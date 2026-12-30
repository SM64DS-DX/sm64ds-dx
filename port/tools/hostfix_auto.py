#!/usr/bin/env python3
"""Find the host-only line fixes a TU needs, by compiling it, and record them.

mwccarm accepts declarations standard C++ rejects. The commonest by far: a
block- or file-scope `extern` that disagrees with another declaration of the
same object -- its type (`int x[]` vs a header's `Mtx43 x`), or its language
linkage (`extern "C"` inside a C++ function vs a C++-linkage global). The fix
port/tools/hostfix.py applies by hand to d_a_coin.cpp generalises:

    extern T X ...;          ->   extern T hostfix_N ... __asm__("X");  + a binding

where the binding makes the original name mean the alias for the rest of the
scope -- `auto &X = hostfix_N;` inside a function, `#define X hostfix_N` at file
scope. The linker sees the same symbol; the function body is unchanged.

Plus the one-offs mwccarm took and C++ does not:
    `(extern T (*)(...))f`   a storage class in a cast type   -> drop `extern`
    `struct V2 v;`           elaborated typedef name           -> drop `struct`
    `T X[];` at file scope   a size-less definition            -> `extern T X[];`

It compiles, patches the reported lines, and repeats until the TU compiles or
stops improving. Each patch is recorded with the exact original line, so the
build can apply it only while the source still reads that way:

    python port/tools/hostfix_auto.py <port/game/hostfix.json> <source>...

The sources are the build's inputs as game_sources.py selects them (src/ or a
hostgen copy); the JSON keys are repo-relative src/ paths.
"""
import json
import pathlib
import re
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parents[2]
CLANG = "/opt/homebrew/opt/llvm/bin/clang++"
FLAGS = ["--target=wasm32-unknown-wasip1", "--sysroot=/opt/homebrew/share/wasi-sysroot",
         "-DSM64DS_PLATFORM_PC", "-DSM64DS_PORT_GATE4B", "-DSM64DS_PORT_GATE8",
         f"-I{REPO}/port", f"-I{REPO}/include", f"-I{REPO}/port/ntr/include",
         "-D_WASI_EMULATED_MMAN", "-D_WASI_EMULATED_SIGNAL", "-fno-exceptions", "-std=gnu++17",
         "-fms-compatibility", "-Wno-microsoft-goto", "-Wno-error=return-mismatch",
         "-ferror-limit=0", "-fsyntax-only", "-w", "-x", "c++"]
CONFLICT = re.compile(r"^(.*?):(\d+):\d+: error: (?:conflicting types for|redeclaration of|"
                      r"declaration of|redefinition of) '([A-Za-z_]\w*)'")
STORAGE_IN_CAST = re.compile(r"^(.*?):(\d+):\d+: error: type name does not allow storage class")
TYPEDEF_STRUCT = re.compile(r"^(.*?):(\d+):\d+: error: typedef '(\w+)' cannot be referenced with the 'struct'")
NEEDS_SIZE = re.compile(r"^(.*?):(\d+):\d+: error: definition of variable with array type needs an explicit size")


def compile_errors(path):
    r = subprocess.run([CLANG, *FLAGS, str(path)], capture_output=True, text=True)
    return [l for l in r.stderr.splitlines() if ": error:" in l or "note: previous" in l]


def scope_at(lines, n):
    """('block'|'file', namespace prefix) for line n (1-based)."""
    stack = []
    text = "".join(lines[: n - 1])
    text = re.sub(r"//[^\n]*|/\*.*?\*/|\"(?:\\.|[^\"\\])*\"|'(?:\\.|[^'\\])*'",
                  lambda m: '""' if m.group(0).startswith('"') else " ", text, flags=re.S)
    last = 0
    for m in re.finditer(r"[{}]", text):
        if m.group(0) == "{":
            before = text[last:m.start()][-200:]
            ns = re.search(r"namespace\s+(\w+)\s*$", before)
            kind = ("ns:" + ns.group(1)) if ns else \
                   "file" if re.search(r'(extern\s*""|namespace)\s*$', before) else \
                   "type" if re.search(r"\b(struct|class|union|enum)\b[^;{}()]*$", before) else "block"
            stack.append(kind)
        elif stack:
            stack.pop()
        last = m.end()
    if "block" in stack:
        return "block", ""
    return "file", "".join(k[3:] + "::" for k in stack if k.startswith("ns:"))


_SYMS = None


def symbol_for(name, is_function):
    """The linker symbol `name` really has: the plain name when symbols.txt
    knows it (C linkage, or a variable), else the one mangled function whose
    demangled name is `name` -- so an alias of a C++ function binds to its
    mangled symbol, not to a C name nothing defines."""
    global _SYMS
    if _SYMS is None:
        names = set()
        for f in (REPO / "config").rglob("symbols.txt"):
            for line in f.read_text().splitlines():
                if line.strip():
                    names.add(line.split()[0])
        mangled = sorted(n for n in names if n.startswith("_Z"))
        dem = subprocess.run(["c++filt"], input="\n".join(mangled), capture_output=True, text=True).stdout.splitlines()
        by_base = {}
        for m, d in zip(mangled, dem):
            base = d.split("(")[0]
            by_base.setdefault(base, []).append(m)
        _SYMS = (names, by_base)
    names, by_base = _SYMS
    if name in names or not is_function:
        return name
    cands = by_base.get(name, [])
    return cands[0] if len(cands) == 1 else name


def alias_decl(line, name, tag):
    """Rewrite the declaration of `name` on `line` to declare `tag` bound to
    the symbol `name`. Returns the new text, or None if the shape is unknown."""
    m = re.search(r"\b" + re.escape(name) + r"\b", line)
    if not m:
        return None
    head, tail = line[: m.start()], line[m.end():]
    # the declarator's suffix: array bounds or a parameter list
    sm = re.match(r"(\s*(?:\[[^\]]*\])+|\s*\([^;{]*\))", tail)
    suffix = sm.group(1) if sm else ""
    rest = tail[len(suffix):]
    # `extern "C"` would put the alias itself in C linkage: harmless, but the
    # label already names the symbol, so drop the linkage spec
    head = re.sub(r'extern\s+"C"\s+', "extern ", head)
    if not re.match(r"\s*[;={]", rest):
        return None
    is_fn = suffix.lstrip().startswith("(") and not _is_ctor_args(suffix.strip()[1:-1])
    label = symbol_for(name, is_fn)
    if suffix.lstrip().startswith("(") and _is_ctor_args(suffix.strip()[1:-1]):
        # an object built with constructor arguments, not a function: the
        # label goes between the name and the arguments
        return f'{head}{tag} __asm__("{label}"){suffix}{rest}'
    if re.match(r"\s*\{", rest) and suffix.lstrip().startswith("("):
        # a function definition: clang takes the label only on a declaration,
        # so declare the alias with it, then define the alias
        lead = re.sub(r"\bstatic\b|\binline\b", "", head)
        return f'{lead}{tag}{suffix} __asm__("{label}"); {head}{tag}{suffix}{rest}'
    return f'{head}{tag}{suffix} __asm__("{label}"){rest}'


PARAM = re.compile(r"(?:^|,)\s*(?:const\s+|struct\s+|unsigned\s+|signed\s+)*[A-Za-z_][\w:<>]*"
                   r"(?:\s*[*&]+\s*|\s+)(?:const\s+)?[A-Za-z_]\w*\s*(?:\[[^\]]*\])?\s*(?=,|$)")
TYPE_ONLY = re.compile(r"(?:^|,)\s*(?:(?:const|volatile|struct|unsigned|signed|void|char|short|int|long|"
                       r"float|double|bool|u8|u16|u32|u64|s8|s16|s32|s64|Fix12i|[A-Z]\w*_c|[A-Z]\w*)\s*)+"
                       r"[*&]+\s*(?=,|$)|(?:^|,)\s*(?:(?:const|unsigned|signed|void|char|short|int|long|float|"
                       r"double|bool|u8|u16|u32|u64|s8|s16|s32|s64)\s*)+(?=,|$)")


def _is_ctor_args(content):
    """True for `(ASSET_X)` or `((int)-0x50000, 0x100000)`; false for a
    parameter list such as `(char *self)`, `(void)`, `(int, int)` or `()`."""
    c = content.strip()
    if not c or c == "void":
        return False
    # an unnamed pointer/reference parameter: no expression ends in * or &
    if any(re.match(r"^[\w\s:<>]+[*&]+\s*$", seg) for seg in c.split(",")):
        return False
    return not PARAM.search(c) and not TYPE_ONLY.search(c)


def apply_manual(lines, rel):
    """port/game/hostfix_manual.json goes first, by exact text, single line."""
    data = json.loads((REPO / "port/game/hostfix_manual.json").read_text())
    for orig, repl, _why, *_opt in data.get(rel, []):
        for i, l in enumerate(lines):
            if l.strip() == orig:
                indent = l[: len(l) - len(l.lstrip())]
                lines[i] = indent + repl + "\n"


def fix_file(path, rel, patches):
    lines = path.read_text(errors="replace").splitlines(keepends=True)
    apply_manual(lines, rel)
    applied = {}
    counter = [0]
    for _round in range(12):
        errs = compile_errors(_write_tmp(lines, path))
        if not errs:
            break
        progress = False
        for i, e in enumerate(errs):
            if ": error:" not in e:
                continue
            m = re.match(r"^(.*?):(\d+):\d+: error: .*'hostfix_(\w+?)_(\d+)'", e)
            if m and int(m.group(2)) not in applied and _in_file(m.group(1), path) \
                    and int(m.group(2)) <= len(lines):
                n, name = int(m.group(2)), m.group(3)
                orig = lines[n - 1].rstrip("\n")
                lines[n - 1] = f"#undef {name}\n{orig}\n"
                applied[n] = (orig.strip(), f"#undef {name}\n{orig}")
                progress = True
                continue
            m = re.match(r"^(.*?):\d+:\d+: error: variable '(hostfix_(\w+?)_\d+)' is used but not defined "
                         r".*type does not have linkage", e)
            if m:
                # the declared type is local to the function, so the alias
                # cannot carry it: bind raw storage and view it through the type
                tag, name = m.group(2), m.group(3)
                for n, (o, r) in list(applied.items()):
                    if not re.search(re.escape(tag) + r"(\[[^\]]*\])?\s*__asm__", r or ""):
                        continue
                    dm = re.match(r"\s*extern\s+(.+?)\s*\b" + re.escape(name) + r"\s*(\[[^\]]*\])?\s*;", o)
                    if not dm:
                        break
                    ty, arr = dm.group(1), dm.group(2)
                    view = (f"auto {name} = ({ty} *){tag};" if arr else f"auto &{name} = *({ty} *){tag};")
                    repl = f'extern char {tag}[] __asm__("{name}"); {view}'
                    lead = lines[n - 1][: len(lines[n - 1]) - len(lines[n - 1].lstrip())]
                    lines[n - 1] = lead + repl + "\n"
                    applied[n] = (o, lead + repl)
                    progress = True
                    break
                continue
            # C's implicit void * conversion: cast at the column clang points to
            m = re.match(r"^(.*?):(\d+):(\d+): error: (?:assigning to|cannot initialize a variable of type) "
                         r"'([^']+)'(?: \(aka '[^']+'\))? (?:from incompatible type|with an rvalue of type) 'void \*'", e)
            if m and _in_file(m.group(1), path) and int(m.group(2)) not in applied:
                n, col, ty = int(m.group(2)), int(m.group(3)), m.group(4)
                orig = lines[n - 1].rstrip("\n")
                if 0 < col <= len(orig):
                    repl = orig[: col - 1] + f"({ty})" + orig[col - 1:]
                    lines[n - 1] = repl + "\n"
                    applied[n] = (orig.strip(), repl)
                    progress = True
                continue
            m = CONFLICT.match(e)
            if m and int(m.group(2)) not in applied:
                n, name = int(m.group(2)), m.group(3)
                undef_before = None
                # a file-scope declaration clashing with an earlier BLOCK-scope
                # one: the file-scope one is the TU's real view; alias the
                # block-scope stray instead
                if i + 1 < len(errs) and "note: previous" in errs[i + 1]:
                    pm = re.match(r"^(.*?):(\d+):", errs[i + 1])
                    if pm and _in_file(pm.group(1), path):
                        pn = int(pm.group(2))
                        here = lines[n - 1]
                        is_definition = re.search(r"\)\s*\{?\s*$", here) and (
                            "{" in here or (n < len(lines) and lines[n].strip().startswith("{")))
                        if pn not in applied and (
                                (scope_at(lines, n)[0] == "file" and scope_at(lines, pn)[0] == "block")
                                or is_definition):
                            if is_definition:
                                undef_before = n      # the definition takes its name back
                            n = pn
                orig = lines[n - 1].rstrip("\n")
                counter[0] += 1
                tag = f"hostfix_{name}_{counter[0]}"
                new = alias_decl(orig, name, tag)
                consumed = 0
                if new is None and not re.search(r"[;{]", orig):
                    # a declarator spanning lines: join up to the ; or {
                    joined = orig
                    for k in range(n, min(n + 8, len(lines))):
                        joined += " " + lines[k].strip()
                        consumed += 1
                        if re.search(r"[;{]", lines[k]):
                            break
                    new = alias_decl(joined, name, tag)
                if new is None:
                    continue
                for k in range(n, n + consumed):
                    o = lines[k].rstrip("\n")
                    lines[k] = "\n"
                    applied[k + 1] = (o.strip(), "")
                orig_full = orig
                scope, ns = scope_at(lines, n)
                is_def = re.search(r"\{\s*$", new) or "=" in new.split("__asm__")[-1]
                single = new.rstrip().endswith(";") or not is_def
                if scope == "block":
                    repl = new + ("" if is_def else f" auto &{name} = {tag};")
                elif ns:
                    # inside a named namespace: a namespace-local reference, a
                    # distinct C++ entity (a macro would mangle `using ns::X`)
                    repl = new + (f" static auto &{name} = {tag};" if single and not is_def else "")
                else:
                    # file scope. These TUs were stitched together from
                    # one-function files, each with its own externs: the alias
                    # holds for the NEXT function only, then the name reverts
                    repl = new
                    if single:
                        repl = f"#undef {name}\n" + new + f"\n#define {name} {tag}"
                        end = None if undef_before else _next_function_end(lines, n)
                        if undef_before and undef_before not in applied:
                            cur = lines[undef_before - 1].rstrip("\n")
                            lines[undef_before - 1] = f"#undef {name}\n{cur}\n"
                            applied[undef_before] = (cur.strip(), f"#undef {name}\n{cur}")
                        if end:
                            cur = lines[end - 1].rstrip("\n")
                            o = applied.get(end, (cur.strip(), None))[0]
                            lines[end - 1] = cur + f"\n#undef {name}\n"
                            applied[end] = (o, cur + f"\n#undef {name}")
                lines[n - 1] = repl + "\n"
                applied[n] = (orig.strip(), repl)
                progress = True
                continue
            for pat, fn in ((STORAGE_IN_CAST, lambda s: re.sub(r"\(\s*extern\s+", "(", s)),
                            (TYPEDEF_STRUCT, None), (NEEDS_SIZE, lambda s: "extern " + s.lstrip())):
                m = pat.match(e)
                if not m or int(m.group(2)) in applied:
                    continue
                n = int(m.group(2))
                orig = lines[n - 1].rstrip("\n")
                if pat is TYPEDEF_STRUCT:
                    repl = re.sub(r"\bstruct\s+" + re.escape(m.group(3)) + r"\b", m.group(3), orig)
                else:
                    repl = fn(orig)
                if repl != orig:
                    lines[n - 1] = repl + "\n"
                    applied[n] = (orig.strip(), repl)
                    progress = True
        if not progress:
            break
    left = compile_errors(_write_tmp(lines, path))
    if applied:
        patches[rel] = [[n, o, r] for n, (o, r) in sorted(applied.items())]
    return left


def _next_function_end(lines, n):
    """1-based line closing the first brace block that opens after line n."""
    depth, opened = 0, False
    for i in range(n, len(lines)):
        code = re.sub(r"//.*|\"(?:\\.|[^\"\\])*\"|'(?:\\.|[^'\\])*'", "", lines[i])
        for ch in code:
            if ch == "{":
                depth += 1
                opened = True
            elif ch == "}":
                depth -= 1
                if opened and depth == 0:
                    return i + 1
    return None


def _in_file(reported, path):
    return pathlib.Path(reported).name in (path.name, path.name + ".cpp")


def _write_tmp(lines, path):
    tmp = REPO / "build" / "hostfix_auto" / (path.name + ".cpp")
    tmp.parent.mkdir(parents=True, exist_ok=True)
    # a replacement can span several physical lines; a #line marker after it
    # keeps every later line at its original number, so the next round's
    # errors still index `lines`
    out = [f'#line 1 "{path}"\n']
    for i, l in enumerate(lines, 1):
        out.append(l)
        if l.count("\n") > 1:
            out.append(f'#line {i + 1} "{path}"\n')
    tmp.write_text("".join(out))
    return tmp


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    out = pathlib.Path(sys.argv[1])
    patches = json.loads(out.read_text()) if out.exists() else {}
    for a in sys.argv[2:]:
        path = pathlib.Path(a).resolve()
        rel = str(path.relative_to(REPO)) if str(path).startswith(str(REPO / "src")) else \
            "src/" + str(path).split("/src/", 1)[1].rsplit(".", 1)[0]
        if not str(path).startswith(str(REPO / "src")):
            # a hostgen copy: key by its src/ path (either extension)
            for ext in (".cpp", ".c"):
                if (REPO / (rel + ext)).exists():
                    rel = rel + ext
                    break
        patches.pop(rel, None)
        left = fix_file(path, rel, patches)
        print(f"{rel}: {len(patches.get(rel, []))} patches, {len(left)} errors left", file=sys.stderr)
        for e in left[:6]:
            print("    " + e.replace(str(REPO) + "/", ""), file=sys.stderr)
    out.write_text(json.dumps(patches, indent=1) + "\n")


if __name__ == "__main__":
    main()

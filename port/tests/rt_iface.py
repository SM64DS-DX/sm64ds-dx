#!/usr/bin/env python3
"""The game runtime's interface, as built: the check for moving code between its files.

Moving code between port/game/game_rt.cpp and port/game/rt/*.cpp must not change what the guest
exports, imports or links against. `snap` writes one text file per build; `diff` compares two, the
linked module's interface apart from the runtime objects' inventory:

  the linked module's interface (game_guest.wasm)
  exports    every wasm export with its exact wasm signature
  imports    every wasm import (module.name) with its signature

  the runtime objects' inventory (game_rt.cpp.obj and the port/game/rt/*.cpp objects game.cmake lists:
  an object left in the build folder by a file no longer built is not read)
  runtime    every symbol with external linkage they define: nm type, and for functions the exact wasm
             signature
  asyncify   the asyncify removelist names (port/game/game.cmake) and the object that defines each
  hostfix    every runtime function hostfix_manual.json names (the hooks spliced into the decomp)
  mismatch   every runtime function some caller declares with another signature (game_sigs.json's
             call_sigs: sigfix.py turns those calls into adapters, so a changed signature would still link)
  aliases    sha256 of the generated game_aliases.c
  where      which object defines each runtime symbol (shown, not compared: moves change it)

  python3 port/tests/rt_iface.py snap <build/port-wasm> <out.txt>
  python3 port/tests/rt_iface.py diff <base.txt> <new.txt> [--allow NAME ...]
      every section identical, except runtime symbols named by --allow (a move's reviewed additions,
      e.g. a read-only view); exit 0 identical (with only allowed additions), 1 different

Needs wasm-objdump (wabt) and llvm-nm (the wasm toolchain's, found next to CMAKE_AR).
"""
import hashlib, json, os, pathlib, re, subprocess, sys

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(REPO / 'port' / 'tools'))
import wasm_sigs  # noqa: E402  (scan(obj): an object's defined/undefined functions with exact signatures)


def llvm_nm(build):
    cache = (build / 'CMakeCache.txt').read_text()
    m = re.search(r'^CMAKE_C_COMPILER_AR:FILEPATH=(.*)$', cache, re.M) or re.search(r'^CMAKE_AR:FILEPATH=(.*)$', cache, re.M)
    nm = pathlib.Path(m.group(1)).with_name('llvm-nm') if m else None
    return str(nm) if nm and nm.exists() else 'llvm-nm'


def runtime_objects(build):
    """the runtime's objects for the sources game.cmake builds now (never a stale object of a removed file)"""
    cm = (REPO / 'port' / 'game' / 'game.cmake').read_text()
    hal = re.search(r'add_library\(game_hal OBJECT(.*?)\)', cm, re.S).group(1)
    srcs = [w for w in hal.split() if w == 'game/game_rt.cpp' or re.fullmatch(r'game/rt/\w+\.cpp', w)]
    objs = [build / 'CMakeFiles' / 'game_hal.dir' / (src + '.obj') for src in srcs]
    missing = [str(o) for o in objs if not o.exists()]
    if missing:
        sys.exit('rt_iface: not built: %s' % ' '.join(missing))
    return objs


def module_sigs(wasm):
    """exports and imports of the linked module with their signatures"""
    out = ''.join(subprocess.run(['wasm-objdump', '-x', '-j', sec, str(wasm)], capture_output=True, text=True, check=True).stdout
                  for sec in ('Type', 'Import', 'Function', 'Export'))   # (one -j at a time: wabt takes the last)
    types, fsig, exports, imports = {}, {}, [], []
    section = None
    for line in out.splitlines():
        if line and not line.startswith(' '):
            section = line.split('[')[0].split(':')[0]
            continue
        if section == 'Type':
            m = wasm_sigs.TYPE.match(line)
            if m:
                types[int(m.group(1))] = wasm_sigs.sig_text(m.group(2), m.group(3))
        elif section == 'Import':
            m = re.match(r'^ - func\[(\d+)\] sig=(\d+) <[^>]*> <- (\S+)$', line)
            if m:
                fsig[int(m.group(1))] = types.get(int(m.group(2)))
                imports.append('%s %s' % (m.group(3), types.get(int(m.group(2)))))
            elif line.startswith(' - '):
                imports.append(line.strip()[2:])
        elif section == 'Function':
            m = re.match(r'^ - func\[(\d+)\] sig=(\d+)', line)
            if m:
                fsig[int(m.group(1))] = types.get(int(m.group(2)))
        elif section == 'Export':
            m = re.match(r'^ - func\[(\d+)\] <[^>]*> -> "([^"]+)"$', line)
            if m:
                exports.append('%s %s' % (m.group(2), fsig.get(int(m.group(1)))))
            elif line.startswith(' - '):
                exports.append(re.sub(r'\[\d+\]', '', line.strip()[2:]))
    return sorted(exports), sorted(imports)


def snap(build, out):
    build, out = pathlib.Path(build).resolve(), pathlib.Path(out)
    objs = runtime_objects(build)
    nm = llvm_nm(build)
    lines = ['# rt_iface: %s' % build, '# runtime objects: %s' % ' '.join(o.name for o in objs)]

    exports, imports = module_sigs(build / 'game_guest.wasm')
    lines += ['[exports %d]' % len(exports)] + exports
    lines += ['[imports %d]' % len(imports)] + imports

    # what the runtime defines with external linkage
    defined = {}   # name -> (nm type, object)
    for o in objs:
        res = subprocess.run([nm, '--defined-only', '--extern-only', str(o)], capture_output=True, text=True, check=True).stdout
        for ln in res.splitlines():
            parts = ln.split()
            if len(parts) >= 2:
                name, t = parts[-1], parts[-2]
                if name in defined:
                    lines.append('# DUPLICATE definition: %s in %s and %s' % (name, defined[name][1], o.name))
                defined[name] = (t, o.name)
    sigs = {}
    for o in objs:
        sigs.update(wasm_sigs.scan(o)['df'])
    rt = ['%s %s %s' % (n, t, sigs.get(n, '-')) for n, (t, _) in sorted(defined.items())]
    lines += ['[runtime %d]' % len(rt)] + rt

    # asyncify's removelist: each name still defined, and by which object (the list itself from game.cmake)
    cm = (REPO / 'port' / 'game' / 'game.cmake').read_text()
    m = re.search(r'asyncify-removelist@([\w,]+)', cm)
    names = m.group(1).split(',') if m else []
    lines += ['[asyncify %d]' % len(names)] + ['%s %s' % (n, defined.get(n, ('-', 'NOT IN THE RUNTIME'))[1].replace('.cpp.obj', '')
                                                       if n in defined else 'NOT IN THE RUNTIME') for n in names]

    # the hooks hostfix_manual.json splices into the decomp: every runtime function it names
    hf = (REPO / 'port' / 'game' / 'hostfix_manual.json').read_text()
    words = set(re.findall(r'\b[A-Za-z_]\w*\b', hf))
    hook = sorted('%s %s' % (n, sigs.get(n, '-')) for n in defined if n in words)
    lines += ['[hostfix %d]' % len(hook)] + hook

    # runtime functions a caller declares with another signature than the definition's (sigfix adapts those)
    gs = json.loads((build / 'game_sigs.json').read_text())
    calls = gs.get('call_sigs', {})
    cl = sorted('%s %s' % (n, ' '.join('%s:%s' % (sg, ','.join(sorted(o))) for sg, o in sorted(calls[n].items())))
                for n in defined if n in calls)
    lines += ['[mismatch %d]' % len(cl)] + cl

    al = build / 'game_aliases.c'
    lines += ['[aliases]', hashlib.sha256(al.read_bytes()).hexdigest() if al.exists() else 'missing']
    where = ['%s %s' % (n, o.replace('.cpp.obj', '')) for n, (_, o) in sorted(defined.items())]
    lines += ['[where %d]' % len(where)] + where
    out.write_text('\n'.join(lines) + '\n')
    print('rt_iface: %d exports, %d imports, %d runtime symbols (%d hostfix hooks) from %s -> %s'
          % (len(exports), len(imports), len(rt), len(hook), ', '.join(o.name for o in objs), out))


def sections(path):
    out, cur = {}, None
    for ln in pathlib.Path(path).read_text().splitlines():
        if ln.startswith('#'):
            continue
        m = re.match(r'^\[(\w+)', ln)
        if m:
            cur = m.group(1)
            out[cur] = []
        elif cur:
            out[cur].append(ln)
    return out


def diff(a, b, allow):
    A, Bs = sections(a), sections(b)
    bad = False
    for group, names in (('the linked module\'s interface', ('exports', 'imports')),
                         ('the runtime objects\' inventory', ('runtime', 'asyncify', 'hostfix', 'mismatch', 'aliases'))):
        print('rt_iface: %s' % group)
        for sec in names:
            sa, sb = set(A.get(sec, [])), set(Bs.get(sec, []))
            gone, new = sorted(sa - sb), sorted(sb - sa)
            ok_new = [x for x in new if sec == 'runtime' and x.split()[0] in allow]
            other = [x for x in new if x not in ok_new]
            state = 'identical' if not gone and not new else ('identical + allowed additions' if not gone and not other else 'DIFFERENT')
            print('  %-9s %4d -> %4d  %s' % (sec, len(sa), len(sb), state))
            for x in ok_new:
                print('      + %s   (allowed)' % x)
            for x in other:
                print('      + %s' % x)
            for x in gone:
                print('      - %s' % x)
            bad = bad or bool(gone or other)
    missing = [n for n in allow if not any(x.split()[0] == n for x in Bs.get('runtime', []))]
    for n in missing:
        print('  note: allowed %s is not in the new build' % n)
    return 1 if bad else 0


def main():
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == 'snap':
        return snap(a[1], a[2]) or 0
    if len(a) >= 3 and a[0] == 'diff':
        allow = [x for i, x in enumerate(a[3:]) if i and a[3:][i - 1] == '--allow']
        return diff(a[1], a[2], allow)
    if len(a) == 2 and a[0] not in ('snap', 'diff'):   # (the first form: snap)
        return snap(a[0], a[1]) or 0
    sys.exit(__doc__)


if __name__ == '__main__':
    sys.exit(main())

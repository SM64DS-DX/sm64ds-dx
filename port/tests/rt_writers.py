#!/usr/bin/env python3
"""rt_writers.py: who may write the game runtime's shared state (port/docs/ARCHITECTURE.md), fail-closed.

A writable `rt::` reference (a variable in namespace rt whose type is not const) may be written only by the functions
table B (TABLE_B below) names for it. Everywhere else a use of it must be demonstrably read-only. This tool proves that from the
compiler's own syntax tree, not from text:

  python3 port/tests/rt_writers.py check <build/port-wasm>     every runtime file game.cmake builds now
  python3 port/tests/rt_writers.py selftest <build/port-wasm>  the fixtures below (each must pass or fail as stated)

Inputs, reconciled first (any mismatch fails): every port/game/rt/*.cpp on disk, the runtime files in game.cmake's
game_hal list (game/game_rt.cpp must be one), and exactly one compile command each in the build's `ninja -t compdb`.
Each file is parsed with its real compile command (the guest's clang, target, sysroot, defines and include paths),
switched to `-fsyntax-only -Xclang -ast-dump=json`. The clang must be major version 23 (pinned).
Coverage, per file (fails otherwise): the dump is a TranslationUnitDecl with top-level declarations walked; namespace
rt was found; every writable `extern T &name;` declared in an rt/*.h the file includes (by the preprocessor's own
`-M` list, not the dump) was collected from the dump as a writable rt variable; every `rt::name` of a table-B name in
the file's text was collected (writable, or still a read-only view) and seen used.
Also per file: the dump is structurally whole ('{', the TU, its inner list of top-level declarations each closed,
the list closed, '}'; a stream cut between two declarations fails); its compile command's source resolves (realpath)
to the repository file it is listed for and is named once; an allowed writer's qualified name has one signature
(an overload is never authorised). Qualified names come from the semantic context (an out-of-line `void ns::f()`
is ns::f). Every top-level declaration is walked.
Uses are found by declaration identity (ids reset per file): a DeclRefExpr whose referenced declaration is one of the
file's rt variables, whether written `rt::name` or `name` after `using rt::name;`. A local of the same name is
another declaration and is not a use. Each use is classified by the expression around it:
  READ     an lvalue-to-rvalue conversion, a conversion to const (a const member call, a const reference), an
           unevaluated operand (sizeof, decltype)
  WRITE    the left side of `=` or a compound assignment, `++`/`--`, whose result is discarded or only read
  MUTATE   a non-const member or operator call on it (`g_sleeping.erase(..)`, `g_sleeping[k]`)
  ESCAPE   a mutable alias or pointer leaves the expression: `&name`, a non-const reference bound to it (a variable,
           a range-for, a function argument, a return), a non-const iterator or pointer returned by a call on it,
           an array decayed to a non-const pointer, and the same for the lvalue result of `=`, `op=` or prefix ++/--
  UNKNOWN  anything else (fail-closed)
Rules: outside an allowed (file, function), only READ passes. The function is the innermost callable around the use,
by its full qualified name: a lambda, a local class's method or any method is never the free function table B names.
Inside an allowed one, WRITE and MUTATE pass; an ESCAPE passes only if REVIEWED below lists it (variable, function,
kind and source line); UNKNOWN never passes. A REVIEWED entry for a variable the run declared that matches no use
fails (stale). A REVIEWED iterator escape must land in a local of that function (or be compared at once); that
local is then followed: compared, stepped, assigned, dereferenced for a read, or handed back to the same variable's
erase, else it escapes again and fails. Every const_cast and const-removing cast in game_rt.cpp and rt/* must be in
CAST_REVIEWED (function, source line, count), both ways. Also failed: a writable rt variable table B does not list; `using rt::name;` for a writable name in a
file holding none of its writers; any rt view or reference bound to a temporary (a type mismatch); a const_cast, or a
cast that removes const, applied to an rt variable or to a local reference or pointer bound to one (tracked through
locals); a parse error; a compiler that is not clang 23.
rt::rw: a table-B variable that also has read-only users elsewhere keeps its plain
`rt::name` as a const view, and its writable reference is `rt::rw::name`. Variables are collected in namespace rt and in
every namespace nested in it, each classified once by its semantic context seen through linkage blocks (extern "C" /
"C++" { }), a previous declaration first; a nested namespace other than rt::rw (anonymous, inline, any other name, one
nested in rt::rw, or one inside a linkage block inside either) fails closed. Also failed: an rt::rw name TABLE_RW does not list, or a const one; a writable plain rt::name of a
TABLE_RW variable; `using rt::rw::name` or any `rt::rw::name` (even a read) in a file holding none of its writers; and,
as for any writable reference, a write through it outside its writers.
Test tool only: no guest code, no ABI change.
"""
import collections, json, os, pathlib, re, shlex, subprocess, sys, tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
CLANG_MAJOR = 23

# Table B: variable -> the OTHER writers that use its writable rt:: reference, as
# (area, function: its full qualified name; these are all global free functions). The owner's own code writes the
# variable itself, never through rt::.
TABLE_B = {
    'g_sleeping': [('audio', 'cont_fill')],
    'g_vs_time': [('battle', 'sm64ds_battle_cleanup'), ('battle', 'bt_new_match')],
    'g_vs_pool_n': [('battle', 'bt_new_match')],
    'g_hall_leaving': [('coop', 'sm64ds_coop_hall_leaving'), ('coop', 'sm64ds_coop_hall_go')],
    'g_vs_ask_armed': [('core', 'game_frame')],
    'g_stage_gone': [('present', 'game_present_hires')],
    'g_quit_from_rematch': [('split_cam', 'sm64ds_vs_rematch_done'), ('split_cam', 'sm64ds_vs_quit_confirm')],
    'g_vs_course': [('vs_colours', 'game_vs_course')],
    'g_vs_extra': [('vs_colours', 'sm64ds_vs_course_pad')],
    'g_tl_bottom_frame': [('vs_flow', 'sm64ds_vs_menu')],
    'g_vs_level_over': [('vs_play', 'game_vs_level')],
    'g_cam_x': [('coop', 'sm64ds_coop_inputs'), ('split_view', 'game_cam')],
    'g_cam_y': [('split_view', 'game_cam')],
}
# Table B's variables that also have read-only users in files holding none of their writers: plain rt::name is their const view, rt::rw::name the writable reference for the writers' files only.
TABLE_RW = {'g_vs_time', 'g_tl_bottom_frame', 'g_cam_x'}   # (g_cam_x: link_ext reads it)
assert TABLE_RW <= set(TABLE_B)
# Where an area's code is: its own file (in game.cmake's list), else game_rt.cpp. A writer is
# enabled for its own file only: when its area moves, the pair follows it.
AREA_FILE = {'link': 'game/rt/link_ext.cpp', 'core': 'game/game_rt.cpp'}

# Escapes inside an allowed writer, each read by hand: (variable, function, kind, the source line stripped) -> why.
REVIEWED = {
    ('g_sleeping', 'cont_fill', 'ESCAPE iterator result', 'for (auto it = g_sleeping.begin(); it != g_sleeping.end();)'):
        'the erase-while-iterating loop: the iterators are locals of cont_fill, compared and erased there only',
    ('g_sleeping', 'cont_fill', 'ESCAPE iterator result', 'if (g_frames - it->second.frame > 4) it = g_sleeping.erase(it); else ++it;'):
        'erase returns the next iterator into the same local `it` of the loop above',
    ('g_sleeping', 'cont_fill', 'ESCAPE reference bound', 'for (const auto &[uid, sn] : g_sleeping) {'):
        'range-for: the hidden __range reference is local to the loop; the elements are bound const',
}

# Every const_cast and every cast that removes const in the checked files (game_rt.cpp, rt/*): (the innermost
# function, by its qualified name; the source line stripped) -> (how many on that line, why it is safe). A cast not
# listed, or more of them, fails; an entry that matches fewer fails (stale). The key is the function, not the file:
# a moved function takes its entries with it. None of them is on an rt:: variable (those fail on their own, always).
CAST_REVIEWED = {
    ('game_frame',
     'for (unsigned i = 0; i < nth && found; ++i) found = dActor_c::FindWithActorID(actor, const_cast<dActor_c *>(found));'):
        (1, "dActor_c::FindWithActorID's start-after argument is non-const in the DS API: iteration only"),   # (game_rt.cpp:1360 at 7065be9)
    ('bt_bomb_contact',
     'uint8_t *b = static_cast<uint8_t *>(const_cast<void *>(sh.a));'):
        (1, "a hit-pair's actor pointer (the DS game's own actor, kept const in the pair); not rt state"),   # (game_rt.cpp:2500 at 7065be9)
    ('bt_bomb_contact',
     '_ZN7daPly_c4HurtERK7Vector3jihhh(const_cast<uint8_t *>(pl), bp, static_cast<unsigned>(*reinterpret_cast<const int32_t *>(b + 0x3e0)), 0xc000, 1, 0, 1);   // (daBmb_c::mHurtDamage, as its blast)'):
        (1, "daPly_c::Hurt takes a non-const this: the DS game's player actor; not rt state"),   # (game_rt.cpp:2510 at 7065be9)
    ('sm64ds_battle_tint_draw',
     'uint8_t *q = const_cast<uint8_t *>(ntr::vram_pltt(data_020a4bd8, &l));'):
        (1, 'ntr::vram_pltt gives the emulated DS VRAM palette as const: palette colours written into emulated VRAM; not rt state'),   # (game_rt.cpp:2614 at 7065be9)
    ('game_water_shadows',
     'for (const dActor_c *b = dActor_c::FindWithActorID(22, nullptr); b; b = dActor_c::FindWithActorID(22, const_cast<dActor_c *>(b)))'):
        (1, "dActor_c::FindWithActorID's start-after argument is non-const in the DS API: iteration only"),   # (game_rt.cpp:2882 at 7065be9)
    ('sm64ds_battle_egg_draw',
     'uint8_t *dst = const_cast<uint8_t *>(ntr::vram_pltt(off, &dlen));'):
        (1, 'ntr::vram_pltt gives the emulated DS VRAM palette as const: palette colours written into emulated VRAM; not rt state'),   # (game_rt.cpp:3137 at 7065be9)
    ('sm64ds_battle_cleanup',
     'uint8_t *q = g_bt_egg_pal_off[k] >= 0 ? const_cast<uint8_t *>(ntr::vram_pltt(static_cast<uint32_t>(g_bt_egg_pal_off[k]), &l)) : nullptr;'):
        (1, 'ntr::vram_pltt gives the emulated DS VRAM palette as const: palette colours written into emulated VRAM; not rt state'),   # (game_rt.cpp:3196 at 7065be9)
    ('bt_counter_step',
     'uint8_t *b = static_cast<uint8_t *>(const_cast<void *>(sh.a));'):
        (1, "a hit-pair's actor pointer (the DS game's own actor, kept const in the pair); not rt state"),   # (game_rt.cpp:3231 at 7065be9)
    ('vs_pal_apply',
     'uint8_t *p = const_cast<uint8_t *>(ntr::vram_pltt(g_vs_pal_base[i] << 4, &len));'):
        (1, 'ntr::vram_pltt gives the emulated DS VRAM palette as const: palette colours written into emulated VRAM; not rt state'),   # (game_rt.cpp:4220 at 7065be9)
    ('uw_track',
     'else if (!sm64ds_player_swimming(const_cast<uint8_t *>(p0)) && !p0[0x706]) g_uw_have = false;'):
        (1, 'sm64ds_player_swimming takes a non-const player pointer: a query'),   # (game_rt.cpp:6646 at 7065be9)
    ('uw_track',
     'sm64ds_player_swimming(const_cast<uint8_t *>(p0)), (int)p0[0x706], g_uw_steps);'):
        (1, 'sm64ds_player_swimming takes a non-const player pointer: a query'),   # (game_rt.cpp:6654 at 7065be9)
    ('game_present_hires',
     ': (_ZN7daPly_c6IsAnimEj(const_cast<uint8_t *>(pl), 0x40) || _ZN7daPly_c6IsAnimEj(const_cast<uint8_t *>(pl), 0x41) ||'):
        (2, 'daPly_c::IsAnim takes a non-const this in the DS API: a query'),   # (game_rt.cpp:8552 at 7065be9)
    ('game_present_hires',
     '_ZN7daPly_c6IsAnimEj(const_cast<uint8_t *>(pl), 0x43)) ? 3.0f : 1.0f;'):
        (1, 'daPly_c::IsAnim takes a non-const this in the DS API: a query'),   # (game_rt.cpp:8553 at 7065be9)
    ('game_present_hires',
     'for (const dActor_c *g = dActor_c::FindWithActorID(307, nullptr); g; g = dActor_c::FindWithActorID(307, const_cast<dActor_c *>(g))) {'):
        (1, "dActor_c::FindWithActorID's start-after argument is non-const in the DS API: iteration only"),   # (game_rt.cpp:8579 at 7065be9)
    ('game_present_hires',
     'for (const dActor_c *g = dActor_c::FindWithActorID(307, nullptr); g && !out.sil_off; g = dActor_c::FindWithActorID(307, const_cast<dActor_c *>(g))) {'):
        (1, "dActor_c::FindWithActorID's start-after argument is non-const in the DS API: iteration only"),   # (game_rt.cpp:8611 at 7065be9)
}

CALLABLES = ('FunctionDecl', 'CXXMethodDecl', 'CXXConstructorDecl', 'CXXDestructorDecl', 'CXXConversionDecl')
WRAPPERS = ('ParenExpr', 'MaterializeTemporaryExpr', 'ExprWithCleanups', 'FullExpr', 'ConstantExpr')
DISCARD = ('CompoundStmt', 'ForStmt', 'WhileStmt', 'DoStmt', 'IfStmt', 'SwitchStmt', 'CaseStmt', 'DefaultStmt',
           'LabelStmt', 'AttributedStmt')
CASTS = ('CXXConstCastExpr', 'CStyleCastExpr', 'CXXFunctionalCastExpr', 'CXXReinterpretCastExpr', 'CXXStaticCastExpr')
# a reviewed iterator's operators: libc++'s unordered_map iterators' own (by where they are written)
ITER_OPS = re.compile(r'^std::__\w+::__hash_map_(const_)?iterator::operator(==|!=|\+\+|--|=|->|\*)$')
NO_ID = ('TemplateArgument', 'CXXCtorInitializer')   # (clang's own nodes without an id, and its *TypeLoc nodes; an
                                                     # empty {} is a null child)
TRANSPARENT = ('LinkageSpecDecl', 'ExportDecl')   # (contexts a declaration's namespace is seen through)
CONTEXTS = ('NamespaceDecl', 'CXXRecordDecl', 'ClassTemplateSpecializationDecl', 'ClassTemplatePartialSpecializationDecl',
            'LinkageSpecDecl', 'TranslationUnitDecl')


def rel_port(path):
    p = str(path)
    k = p.find('/port/')
    return p[k + len('/port/'):] if k >= 0 else p


# ---- inputs -------------------------------------------------------------------------------------------------------
def runtime_sources(repo):
    cm = (repo / 'port' / 'game' / 'game.cmake').read_text()
    m = re.search(r'add_library\(game_hal OBJECT(.*?)\)', cm, re.S)
    if not m:
        return []
    return [w for w in m.group(1).split() if w == 'game/game_rt.cpp' or re.fullmatch(r'game/rt/\w+\.cpp', w)]


def rt_on_disk(repo):
    return sorted('game/rt/' + p.name for p in (repo / 'port' / 'game' / 'rt').glob('*.cpp'))


def reconcile(on_disk, hal, db_files):
    """the three lists must agree: rt/*.cpp on disk, game.cmake's runtime files, one compile command each"""
    fails = []
    if not hal:
        fails.append('no runtime files to check: game.cmake game_hal names none')
    if 'game/game_rt.cpp' not in hal:
        fails.append('game/game_rt.cpp is not in game.cmake game_hal')
    rt_hal = {f for f in hal if f.startswith('game/rt/')}
    for f in sorted(set(on_disk) - rt_hal):
        fails.append('%s is on disk but not in game.cmake game_hal' % f)
    for f in sorted(rt_hal - set(on_disk)):
        fails.append('%s is in game.cmake game_hal but not on disk' % f)
    cnt = collections.Counter(db_files)
    for f in hal:
        if cnt[f] != 1:
            fails.append('%s has %d compile commands (needs exactly 1)' % (f, cnt[f]))
    for f in sorted({d for d in db_files if d.startswith('game/rt/')} - rt_hal):
        fails.append('%s has a compile command but is not in game.cmake game_hal' % f)
    return fails


# options whose operand is the next argument (so never the input file)
OPERAND_OPTS = {'-o', '-MT', '-MF', '-MQ', '-MJ', '-I', '-D', '-U', '-include', '-imacros', '-isystem', '-iquote',
                '-idirafter', '-isysroot', '-iprefix', '-iwithprefix', '-iwithprefixbefore', '-include-pch', '-Xclang',
                '-Xlinker', '-Xpreprocessor', '-Xassembler', '-mllvm', '-x', '-target', '-arch', '-L', '-l', '--sysroot',
                '-resource-dir', '-working-directory', '-ivfsoverlay', '-dependency-file', '-serialize-diagnostics',
                '--serialize-diagnostics', '-main-file-name', '-F', '-framework'}


def positional_inputs(args):
    """the compiler's input operands: every argument after the compiler that is neither an option nor an option's
    operand (an option this list does not know as taking one leaves its operand here: more than one input, a fail)"""
    out, i = [], 1
    while i < len(args):
        w = args[i]
        if w in OPERAND_OPTS:
            i += 2
            continue
        if not w.startswith('-'):
            out.append(i)
        i += 1
    return out


def check_entry(entry, expected):
    """the compile command's one input operand is the repository file it is listed for (realpath), and so is the
    entry's own `file`"""
    a = shlex.split(entry['command'])
    pos = positional_inputs(a)
    fails = []
    if len(pos) != 1:
        fails.append('compile command for %s has %d input operands (%s; needs exactly 1)' % (
            expected, len(pos), ', '.join(a[i] for i in pos) or 'none'))
    for what, src in [('its input operand', a[pos[0]]) if len(pos) == 1 else (None, None), ('its entry', entry['file'])]:
        if what and os.path.realpath(os.path.join(entry['directory'], src)) != os.path.realpath(expected):
            fails.append('compile command for %s compiles %s (%s, resolves to %s)' % (
                expected, src, what, os.path.realpath(os.path.join(entry['directory'], src))))
    return fails


def substitute_source(entry, path):
    """the entry, compiling `path` instead: its arguments parsed, its one input operand replaced"""
    a = shlex.split(entry['command'])
    pos = positional_inputs(a)
    if len(pos) != 1:
        raise ValueError('the command has %d input operands' % len(pos))
    a[pos[0]] = str(path)
    return dict(entry, file=str(path), command=shlex.join(a))


def compdb(build):
    p = subprocess.run(['ninja', '-C', str(build), '-t', 'compdb'], capture_output=True, text=True)
    if p.returncode:
        sys.exit('rt_writers: ninja -t compdb failed: ' + p.stderr)
    return json.loads(p.stdout)


def base_args(entry):
    """the entry's compile command without its outputs"""
    a = shlex.split(entry['command'])
    out, skip = [], False
    for w in a:
        if skip:
            skip = False
            continue
        if w in ('-o', '-MT', '-MF'):
            skip = True
            continue
        if w in ('-c', '-MD', '-MMD'):
            continue
        out.append(w)
    return out


def ast_command(entry):
    out = base_args(entry)
    return out[:1] + ['-fsyntax-only', '-Xclang', '-ast-dump=json'] + out[1:]


def dep_command(entry):
    out = base_args(entry)
    return out[:1] + ['-M'] + out[1:]


def deps_of(cmd, cwd):
    """the preprocessor's list of files the TU includes (independent of the AST dump)"""
    p = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if p.returncode:
        return None
    toks = [t.replace('\\ ', ' ') for t in re.findall(r'(?:\\ |[^\s\\])+', p.stdout.replace('\\\n', ' '))]
    return [t for t in toks if not t.endswith(':')]


def clang_major(clang):
    try:
        v = subprocess.run([clang, '--version'], capture_output=True, text=True).stdout
    except OSError:
        return -1
    m = re.search(r'clang version (\d+)\.', v)
    return int(m.group(1)) if m else -1


WRITABLE_DECL = re.compile(r'\bextern\s+([^;(){}]*?)&\s*(\w+)\s*;')


def declared_writable(text):
    """the references a header declares writable: the type before `&` not const at its top level (Checker.ref_const:
    `const int &` and `void *const &` are views, `int &` and `const int *&` writable)"""
    return {n for t, n in WRITABLE_DECL.findall(re.sub(r'//[^\n]*', '', text)) if not Checker.ref_const(t + '&')}


# ---- the syntax tree, streamed: only top-level declarations that name an rt variable are parsed -------------------
LINE_RE = re.compile(r'^\s*"line": (\d+),?$')
FILE_RE = re.compile(r'^\s*"file": "(.*)",?$')


class Checker:
    def __init__(self, allowed, reviewed, writable_table, rel=rel_port, decl_header=None, casts=None, cast_file=None,
                 rw_table=frozenset()):
        self.allowed = allowed            # {(variable, file, function)}
        self.rw_table = set(rw_table)     # TABLE_RW: names whose writable reference is rt::rw::name
        assert self.rw_table <= set(writable_table)
        self.writer_names = {fn for (_, _, fn) in allowed}
        self.reviewed = reviewed
        self.casts = casts or {}          # CAST_REVIEWED
        self.cast_file = cast_file or (lambda r: r == 'game/game_rt.cpp' or r.startswith('game/rt/'))
        self.cast_seen = {}               # (file, line, function, text) -> count: the most one file's parse showed
        self.table = writable_table       # names table B lists
        self.rel = rel
        self.decl_header = decl_header or (lambda r: r.startswith('game/rt/') and r.endswith('.h'))
        self.all_vars = {}                # name -> (qualType, writable): every file's, for the report
        self.reviewed_hit = set()
        self.fails, self.notes, self.uses, self.coverage = [], [], [], []
        self.begin_tu('')

    def begin_tu(self, main_rel):
        # clang's ids are per-process addresses: a new file starts a new map
        self.rt_vars, self.rt_names, self.aliases = {}, set(), {}
        self.contexts, self.locals, self.iters = {}, set(), {}
        self.iter_seen = collections.Counter()
        self.var_ids, self.fn_lex, self.fn_canon = set(), {}, {}
        self.rw_ids = set()      # (rt::rw's variables' declaration ids)
        self.ns_class = {}       # namespace id -> ('rt' | 'rw' | 'bad', its path): namespace rt, rt::rw, anything nested in rt
        self.link_parent = {}    # linkage block (extern "C" / "C++" { }) id -> the namespace it is in (None: global)
        self.writer_canon = collections.defaultdict(set)
        self.sigs = collections.defaultdict(set)
        self.cast_tu = collections.Counter()
        self.tu = {'file': main_rel, 'chunks': 0, 'rt_ns': 0, 'writable': set(), 'used': collections.Counter(),
                   'rw_names': set(), 'used_rw': collections.Counter(), 'head_ok': False, 'complete': False}

    # sticky locations: clang writes a location's file and line only when they change, in dump order
    def walk_loc(self, o, st):
        if isinstance(o, dict):
            for k, v in o.items():
                if k == 'includedFrom':
                    continue
                if k == 'file':
                    st['file'] = v
                elif k == 'line':
                    st['line'] = v
                elif isinstance(v, (dict, list)):
                    self.walk_loc(v, st)

    def run_tu(self, cmd, cwd, main_file, src_lines, shell=False):
        p = subprocess.Popen(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, bufsize=1 << 20,
                             shell=shell)
        st = {'file': main_file, 'line': 0}
        chunk = None
        include_next = False
        head = []
        # the dump's structure: '{', the TU's own lines, '  "inner": [', the top-level declarations ('    {' .. '    },'
        # each, the last '    }'), '  ]', '}'. Anything else, or a stream that stops before the end, is incomplete.
        phase, last_comma, bad = 'head', None, None
        for ln in p.stdout:
            if len(head) < 4:
                head.append(ln)
                if len(head) == 4:
                    self.tu['head_ok'] = head[0] == '{\n' and any('"kind": "TranslationUnitDecl"' in h for h in head)
                    m = re.match(r'^  "id": "(0x[0-9a-f]+)",$', head[1].rstrip('\n'))
                    if m:
                        self.contexts[m.group(1)] = ''
            if chunk is None:
                if phase == 'head':
                    if ln == '  "inner": [\n':
                        phase = 'array'
                    elif ln.startswith('    {') or not ln.startswith(('{', '  ')):
                        bad = bad or 'a declaration before the TU\'s inner list'
                elif phase == 'array' and ln == '    {\n' and last_comma is not False:
                    chunk, start = [ln], dict(st)
                    self.tu['chunks'] += 1
                elif phase == 'array' and ln == '  ]\n' and last_comma is not True:
                    phase = 'closed'
                elif phase == 'closed' and ln in ('}\n', '}'):   # (the dump's last line: no newline)
                    phase = 'done'
                else:
                    bad = bad or 'unexpected line %r after %d declarations' % (ln[:40], self.tu['chunks'])
                continue
            chunk.append(ln)
            if '"includedFrom"' in ln:
                include_next = True
            elif include_next and '"file"' in ln:
                include_next = False
            else:
                if '"line": ' in ln:
                    m = LINE_RE.match(ln)
                    if m:
                        st['line'] = int(m.group(1))
                elif '"file": ' in ln:
                    m = FILE_RE.match(ln)
                    if m:
                        st['file'] = json.loads('"' + m.group(1) + '"')
            if ln in ('    }\n', '    },\n'):
                last_comma = ln == '    },\n'
                self.chunk(''.join(chunk).rstrip().rstrip(','), start, src_lines)
                chunk = None
        err = p.stderr.read()
        rc = p.wait()
        if rc != 0 or chunk is not None:
            self.fails.append('parse of %s failed (exit %d): %s' % (main_file, rc, '\n'.join(l for l in err.split('\n') if 'error' in l)[:2000]))
        if phase != 'done' or bad:
            self.fails.append('%s: the syntax-tree dump is incomplete (%s; %d top-level declarations walked, list %s)' % (
                main_file, bad or 'it stops before its end', self.tu['chunks'],
                'closed' if phase in ('closed', 'done') else 'never closed'))
        else:
            self.tu['complete'] = True

    def finish_tu(self, main_rel, deps, text):
        """the coverage this file must show, or it fails"""
        t = self.tu
        self.coverage.append('%s: %d top-level declarations, %d rt namespace blocks, %d rt variables (%d writable), '
                             '%d uses, %s included files' % (main_rel, t['chunks'], t['rt_ns'], len(self.rt_names),
                                                            len(t['writable']), sum(t['used'].values()),
                                                            len(deps) if deps is not None else 'NO'))
        for qn, canons in sorted(self.writer_canon.items()):
            if len(canons) > 1:
                self.fails.append('%s: allowed writer %s has %d canonical declarations: two functions of one name' % (
                    main_rel, qn, len(canons)))
        for qn, types in sorted(self.sigs.items()):
            if len(types) > 1:
                self.fails.append('%s: allowed writer %s has %d signatures (%s): an overload is never authorised' % (
                    main_rel, qn, len(types), ' / '.join(sorted(types))))
        for k, c in self.cast_tu.items():
            self.cast_seen[k] = max(self.cast_seen.get(k, 0), c)
        for (where, local, op), c in sorted(self.iter_seen.items()):
            self.notes.append('%s: reviewed iterator %s followed: %s x%d' % (where, local, op, c))
        if not t['head_ok'] or t['chunks'] == 0:
            self.fails.append('%s: no top-level declarations walked (an empty or unrecognised syntax-tree dump)' % main_rel)
            return
        if t['rt_ns'] == 0:
            self.fails.append('%s: namespace rt not found in the syntax tree' % main_rel)
        if deps is None:
            self.fails.append('%s: the preprocessor include list (-M) failed' % main_rel)
            deps = []
        want = set()
        for d in deps:
            r = self.rel(d)
            if self.decl_header(r) and os.path.isfile(d):
                for n in declared_writable(pathlib.Path(d).read_text()):
                    want.add((n, r))
        for n, r in sorted(want):
            if n not in t['writable']:
                self.fails.append('%s: %s declares writable rt::%s but the syntax tree gave no such declaration' % (main_rel, r, n))
        for n in sorted(self.table):   # (a table-B name may still be a read-only view: its writers not yet moved)
            if re.search(r'\brt::%s\b' % n, text) and (n not in self.rt_names or not t['used'][n]):
                self.fails.append('%s: the text names rt::%s but the syntax tree showed %s' % (
                    main_rel, n, 'no use of it' if n in self.rt_names else 'no rt declaration of it'))
        for n in sorted(set(re.findall(r'\brt::rw::(\w+)\b', text))):
            if n not in t['rw_names'] or not t['used_rw'][n]:
                self.fails.append('%s: the text names rt::rw::%s but the syntax tree showed %s' % (
                    main_rel, n, 'no use of it' if n in t['rw_names'] else 'no rt::rw declaration of it'))

    def chunk(self, text, st, src_lines):
        # every top-level declaration is walked: the qualified names, the cast inventory and the overload check need
        # all of them, not only those that name an rt variable
        self.walk(json.loads(text), [], dict(st), src_lines)

    @staticmethod
    def enclosing_ns(chain):
        """the namespace a declaration is directly in, through linkage blocks; None at global scope or anywhere else
        (in a function, a class, a statement)"""
        for a in chain:
            k = a.get('kind')
            if k in TRANSPARENT:
                continue
            return a.get('id') if k == 'NamespaceDecl' else None
        return None

    def resolve_ns(self, ctx):
        """a semantic context id (parentDeclContextId) -> its namespace, through linkage blocks"""
        seen = set()
        while ctx in self.link_parent and ctx not in seen:
            seen.add(ctx)
            ctx = self.link_parent[ctx]
        return ctx

    def classify_ns(self, n, chain, st):
        """namespace rt, rt::rw, or (fail-closed) any other namespace inside rt -- by its enclosing namespace, through
        linkage blocks"""
        parent = self.ns_class.get(self.enclosing_ns(chain))
        name = n.get('name') or '(anonymous)'
        if parent:
            pcls, ppath = parent
            path = '%s::%s' % (ppath, name)
            if pcls == 'rt' and name == 'rw' and not n.get('isInline'):
                cls = 'rw'
            else:
                cls = 'bad'
                self.fails.append('%s:%d: namespace %s%s nested in namespace rt: only rt::rw may be (fail-closed)' % (
                    self.rel(st['file']), st['line'], path, ' (inline)' if n.get('isInline') else ''))
        elif n.get('name') == 'rt':
            cls, path = 'rt', 'rt'
            self.tu['rt_ns'] += 1
        else:
            return
        self.ns_class[n.get('id')] = (cls, path)
        orig = n.get('originalNamespace', {}).get('id')
        if orig and orig not in self.ns_class:
            self.ns_class[orig] = (cls, path)

    def classify_var(self, d, chain):
        """a variable at namespace scope in rt or rt::rw, once: by its previous declaration if that is one, else by
        its semantic context (an out-of-line `int &rt::rw::g = b;` or, inside rt, `int &rw::g = b;`), else by where it
        is, through linkage blocks"""
        prev = d.get('previousDecl')
        if prev in self.rt_vars:
            self.collect_var(d, rw=prev in self.rw_ids)
            return
        ctx = self.resolve_ns(d['parentDeclContextId']) if 'parentDeclContextId' in d else self.enclosing_ns(chain)
        cls = self.ns_class.get(ctx, (None,))[0]
        if cls in ('rt', 'rw'):
            self.collect_var(d, rw=cls == 'rw')

    def writer_files(self, name):
        return {af for (v, af, _) in self.allowed if v == name}

    def collect_var(self, d, rw=False):
        """an rt variable's declaration (in a namespace rt or rt::rw block, or `T &rt::name = ...;` outside one)"""
        qt = d['type']['qualType']
        writable = not self.ref_const(qt)
        name = d['name']
        self.rt_vars[d['id']] = (name, qt, writable)
        if rw:
            self.rw_ids.add(d['id'])
            self.tu['rw_names'].add(name)
        else:
            self.rt_names.add(name)
        self.all_vars[('rw::' if rw else '') + name] = (qt, writable)
        if writable:
            self.tu['writable'].add(name)
        if rw:
            if not writable:
                self.fails.append('rt::rw::%s (%s) is const: rt::rw holds only writable references' % (name, qt))
            if name not in self.rw_table:
                self.fails.append('rt::rw::%s (%s) is not listed in TABLE_RW (table B\'s rt::rw names)' % (name, qt))
        elif writable and name not in self.table:
            self.fails.append('writable rt::%s (%s) is not in table B' % (name, qt))
        elif writable and name in self.rw_table:
            self.fails.append('writable rt::%s (%s): it has read-only users, so plain rt::%s must be a const view and its '
                              'writable reference rt::rw::%s' % (name, qt, name, name))
        if self.binds_temporary(d):
            self.fails.append('rt::%s (%s) is bound to a temporary, not to the variable: a type mismatch' % (d['name'], qt))

    @staticmethod
    def binds_temporary(n):
        """a definition's initializer that makes a temporary (a view of another type would read a copy, frozen)"""
        if not isinstance(n, dict):
            return False
        if n.get('kind') in ('MaterializeTemporaryExpr', 'CXXBindTemporaryExpr'):
            return True
        return any(Checker.binds_temporary(c) for c in n.get('inner', []) if isinstance(c, dict))

    def walk(self, n, chain, st, src_lines):
        if not isinstance(n, dict):
            return
        self.walk_loc({k: n[k] for k in ('loc', 'range') if k in n}, st)
        kind = n.get('kind')
        inner = n.get('inner')
        if inner is not None and (not isinstance(inner, list) or any(
                not isinstance(c, dict) or (c and ('kind' not in c or ('id' not in c and c['kind'] not in NO_ID
                                                                 and not c['kind'].endswith('TypeLoc'))))
                for c in inner)):
            self.fails.append('%s:%d: a malformed syntax-tree node (%s: its inner list or a child without kind/id)' % (
                self.rel(st['file']), st['line'], kind))
            return
        if kind in TRANSPARENT and 'id' in n:
            self.link_parent[n['id']] = self.enclosing_ns(chain)   # (a linkage block: its namespace is its parent's)
        if kind == 'NamespaceDecl':
            self.classify_ns(n, chain, st)
        if kind in ('VarDecl', 'ParmVarDecl', 'BindingDecl', 'DecompositionDecl'):
            self.var_ids.add(n.get('id'))
            if kind == 'VarDecl':
                self.classify_var(n, chain)
        if kind in CONTEXTS and 'id' in n:
            self.contexts[n['id']] = self.prefix(n, chain) if kind == 'LinkageSpecDecl' else self.qualify(n, chain, n.get('name') or '(anonymous)')
        if kind == 'UsingShadowDecl':
            self.check_using(n, st)
        if kind in ('FunctionDecl', 'CXXMethodDecl'):
            self.fn_lex[n.get('id')] = self.lexical(chain, n.get('name', '?'))
        if kind == 'FunctionTemplateDecl' and self.qualify(n, chain, n.get('name', '?')) in self.writer_names:
            self.fails.append('%s:%d: a function template named %s, an allowed writer: a writer is never a template' % (
                self.rel(st['file']), st['line'], n.get('name')))
        if kind == 'FunctionDecl':
            qn = self.qualify(n, chain, n.get('name', '?'))
            canon = self.fn_canon.get(n.get('previousDecl'), n.get('previousDecl')) or n.get('id')
            self.fn_canon[n.get('id')] = canon
            if qn in self.writer_names and not (chain and chain[0].get('kind') == 'FunctionTemplateDecl'):
                t = n.get('type', {})
                self.sigs[qn].add(t.get('desugaredQualType', t.get('qualType', '?')))
                self.writer_canon[qn].add(canon)
        if kind == 'VarDecl' and n.get('storageClass') not in ('static', 'extern') and 'tls' not in n and any(
                a.get('kind') in CALLABLES + ('LambdaExpr', 'BlockExpr') for a in chain):
            self.locals.add(n.get('id'))
        if kind in CASTS and self.cast_file(self.rel(st['file'])):
            inner = n.get('inner', [])
            if kind == 'CXXConstCastExpr' or (inner and self.target_const(inner[0]) is True and self.target_const(n) is False):
                self.cast_tu[(self.rel(st['file']), st['line'], self.function_of(chain), self.src_text(st, src_lines))] += 1
        if kind == 'DeclRefExpr':
            rd = n.get('referencedDecl', {})
            rid = rd.get('id')
            if rd.get('kind') == 'VarDecl' and rd.get('name') in self.rt_names and rid not in self.rt_vars and rid not in self.var_ids:
                self.fails.append('%s:%d in %s: a reference to %s whose declaration the walk never saw (an unresolved id)' % (
                    self.rel(st['file']), st['line'], self.function_of(chain), rd.get('name')))
            if rid in self.rt_vars:
                self.use(n, chain, st, src_lines)
            elif rid in self.aliases:
                self.alias_use(n, chain, st)
            if rid in self.iters:
                self.iter_use(n, chain, st)
        for c in n.get('inner', []) if isinstance(n.get('inner'), list) else []:
            self.walk(c, [n] + chain, st, src_lines)

    def check_using(self, n, st):
        t = n.get('target', {})
        if t.get('id') in self.rw_ids:
            name = self.rt_vars[t['id']][0]
            f = self.rel(st['file'])
            if f not in self.writer_files(name):
                self.fails.append('%s:%d: using rt::rw::%s in a file holding none of its writers' % (f, st['line'], name))
            return
        if t.get('id') in self.rt_vars and self.rt_vars[t['id']][2]:
            name = self.rt_vars[t['id']][0]
            f = self.rel(st['file'])
            if not any(af == f for (v, af, _) in self.allowed if v == name):
                self.fails.append('%s:%d: using rt::%s (writable) in a file holding none of its writers' % (f, st['line'], name))

    def prefix(self, decl, outer):
        """the qualified name of the declaration's semantic context: an out-of-line definition (`void ns::f() {}`)
        carries it as parentDeclContextId; otherwise the nearest enclosing namespace or class. A context the walk
        has not registered gives a name no writer has (fail-closed)"""
        pdc = decl.get('parentDeclContextId')
        if pdc is not None:
            return self.contexts.get(pdc, '<context %s>' % pdc)
        for b in outer:
            if b.get('kind') in CONTEXTS:
                return self.contexts.get(b.get('id'), '<context %s>' % b.get('id'))
        return ''

    def lexical(self, outer, name):
        """the name by where it is written (a friend operator defined in a class: that class)"""
        quals = [b.get('name') or '(anonymous)' for b in reversed(outer)
                 if b.get('kind') in ('NamespaceDecl', 'CXXRecordDecl', 'ClassTemplateSpecializationDecl')]
        return '::'.join(quals + [name])

    def qualify(self, decl, outer, name):
        p = self.prefix(decl, outer)
        return p + '::' + name if p else name

    def function_of(self, chain):
        """the innermost callable around the use, by its full qualified name (its semantic context)"""
        for i, a in enumerate(chain):
            k = a.get('kind')
            if k in ('LambdaExpr', 'BlockExpr'):
                return 'lambda in ' + self.function_of(chain[i + 1:])
            if k in CALLABLES:
                outer = chain[i + 1:]
                if any(b.get('kind') in CALLABLES + ('LambdaExpr', 'BlockExpr') for b in outer):
                    return 'local class in ' + self.function_of(outer)
                name = self.qualify(a, outer, a.get('name', '?'))
                if any(b.get('kind') in ('FunctionTemplateDecl', 'ClassTemplateDecl') for b in outer):
                    return 'template ' + name     # (a template's body or an instance of it: never a writer)
                return name if k == 'FunctionDecl' else 'method ' + name
        return '(file scope)'

    def src_text(self, st, src_lines):
        line = st['line']
        text = src_lines.get(st['file'], [])
        return text[line - 1].strip() if 0 < line <= len(text) else ''

    def use(self, n, chain, st, src_lines):
        name, qt, writable = self.rt_vars[n['referencedDecl']['id']]
        var = name   # (the variable's bare name: table B's key; `name` is the one shown, rt::rw::'s with its prefix)
        fn = self.function_of(chain)
        f = self.rel(st['file'])
        line = st['line']
        text = self.src_text(st, src_lines)
        where = '%s:%d in %s' % (f, line, fn)
        if n['referencedDecl']['id'] in self.rw_ids:
            self.tu['used_rw'][name] += 1
            if f not in self.writer_files(name):
                self.fails.append('%s: rt::rw::%s named in a file holding none of its writers  | %s' % (where, name, text))
            name = 'rw::' + name
        else:
            self.tu['used'][name] += 1
        if self.removes_const(n, chain):
            self.fails.append('%s: const_cast or a const-removing cast on rt::%s  | %s' % (where, name, text))
            return
        if self.to_integer(chain):
            self.fails.append('%s: rt::%s turned into an integer (its address, a pointer to integer cast)  | %s' % (where, name, text))
            return
        b = self.binder(n, chain)
        if b:
            self.aliases[b] = name
        if not writable:
            return
        kind = self.classify(n, chain)
        allowed = (var, f, fn) in self.allowed
        self.uses.append((name, f, line, fn, kind, allowed))
        if kind == 'READ':
            return
        if not allowed:
            self.fails.append('%s: %s rt::%s outside its writers  | %s' % (where, kind, name, text))
        elif kind.startswith('UNKNOWN'):
            self.fails.append('%s: %s rt::%s (unclassified, in an allowed writer)  | %s' % (where, kind, name, text))
        elif kind.startswith('ESCAPE'):
            key = (var, fn, kind, text)
            if key in self.reviewed:
                self.reviewed_hit.add(key)
                self.notes.append('%s: %s rt::%s -- reviewed: %s' % (where, kind, name, self.reviewed[key]))
                if kind.startswith('ESCAPE iterator result'):
                    why = self.iter_receiver(n['referencedDecl']['id'], chain, fn)
                    if why:
                        self.fails.append('%s: a reviewed iterator of rt::%s %s  | %s' % (where, name, why, text))
            else:
                self.fails.append('%s: %s rt::%s (an alias escapes; not reviewed)  | %s' % (where, kind, name, text))

    SKIP_TEMP = WRAPPERS + ('MaterializeTemporaryExpr', 'CXXBindTemporaryExpr')

    @staticmethod
    def callee(call):
        """an operator or member call's function name"""
        c = (call.get('inner') or [{}])[0]
        while c.get('kind') == 'ImplicitCastExpr':
            c = (c.get('inner') or [{}])[0]
        return c.get('referencedDecl', {}).get('name') or c.get('name', '')

    @staticmethod
    def callee_id(call):
        c = (call.get('inner') or [{}])[0]
        while c.get('kind') == 'ImplicitCastExpr':
            c = (c.get('inner') or [{}])[0]
        return c.get('referencedDecl', {}).get('id')

    def skip_up(self, cur, chain, copies=True):
        """up through wrappers, temporaries, no-op conversions and (with copies) the iterator's copy: (node, rest)"""
        j = 0
        while j < len(chain):
            a = chain[j]
            k = a.get('kind')
            if k in self.SKIP_TEMP or (k == 'ImplicitCastExpr' and a.get('castKind') in ('NoOp', 'ConstructorConversion')) or (
                    copies and k == 'CXXConstructExpr' and len(a.get('inner', [])) == 1):
                cur = a
                j += 1
                continue
            break
        return cur, chain[j:]

    def iter_receiver(self, var_id, chain, fn):
        """a REVIEWED iterator escape must go into a local of the function (then followed: iter_use) or be compared at
        once; None if so, else why not"""
        i = next((k for k, a in enumerate(chain) if a.get('kind') == 'CXXMemberCallExpr'), None)
        if i is None:
            return 'not from a member call'
        cur, rest = self.skip_up(chain[i], chain[i + 1:])
        p = rest[0] if rest else {}
        k = p.get('kind')
        if k == 'VarDecl':
            if p.get('id') in self.locals:
                self.iters[p['id']] = (var_id, fn)
                return None
            return 'is stored in %s, not a local of %s' % (p.get('name'), fn)
        if k == 'CXXOperatorCallExpr':
            op, args = self.callee(p), p.get('inner', [])[1:]
            if op in ('operator==', 'operator!=') and any(a is cur for a in args):
                return None
            if op == 'operator=' and len(args) == 2 and args[1] is cur:
                lhs = args[0]
                while lhs.get('kind') == 'ImplicitCastExpr' or lhs.get('kind') in WRAPPERS:
                    lhs = (lhs.get('inner') or [{}])[0]
                lid = lhs.get('referencedDecl', {}).get('id')
                if lhs.get('kind') == 'DeclRefExpr' and lid in self.locals:
                    self.iters[lid] = (var_id, fn)
                    return None
                return 'is assigned to %s, not a local' % lhs.get('referencedDecl', {}).get('name', lhs.get('kind'))
        return 'escapes into %s' % (k or 'nothing')

    def iter_use(self, n, chain, st):
        """a local holding a reviewed iterator: compared, stepped, assigned, dereferenced for a read, or handed back
        to the same variable's own member call (erase); anything else lets it escape again"""
        var_id, fn = self.iters[n['referencedDecl']['id']]
        where = '%s:%d in %s' % (self.rel(st['file']), st['line'], self.function_of(chain))
        local = n['referencedDecl'].get('name')
        if self.function_of(chain) != fn:
            self.fails.append('%s: the reviewed iterator %s is used outside %s' % (where, local, fn))
            return
        cur, rest = self.skip_up(n, chain, copies=False)
        p = rest[0] if rest else {}
        k = p.get('kind')
        if k == 'UnaryOperator' and p.get('opcode') in ('++', '--') and self.discarded(rest[1:]):
            self.iter_seen[(where, local, 'builtin ' + p['opcode'])] += 1
            return
        if k == 'BinaryOperator' and p.get('opcode') in ('==', '!='):
            self.iter_seen[(where, local, 'builtin ' + p['opcode'])] += 1
            return
        if k == 'CXXOperatorCallExpr' and not ITER_OPS.match(self.fn_lex.get(self.callee_id(p), '')):
            self.fails.append('%s: the reviewed iterator %s goes to %s, not an unordered_map iterator\'s own operator' % (
                where, local, self.fn_lex.get(self.callee_id(p), 'an unresolved %s' % self.callee(p))))
            return
        if k == 'CXXOperatorCallExpr':
            op, args = self.callee(p), p.get('inner', [])[1:]
            first = bool(args) and args[0] is cur
            if (op in ('operator==', 'operator!=') and any(a is cur for a in args)) or (
                    first and op in ('operator=', 'operator++', 'operator--') and self.discarded(rest[1:])) or (
                    first and op in ('operator->', 'operator*') and self.classify(p, rest[1:]) == 'READ'):
                self.iter_seen[(where, local, op)] += 1
                return
        if k == 'CXXConstructExpr':
            q, more = self.skip_up(p, rest[1:], copies=False)
            call = more[0] if more else {}
            obj = (call.get('inner') or [{}])[0]
            base = obj
            while base.get('kind') in ('MemberExpr', 'ImplicitCastExpr') + WRAPPERS:
                base = (base.get('inner') or [{}])[0]
            if (call.get('kind') == 'CXXMemberCallExpr' and obj.get('kind') == 'MemberExpr' and obj.get('name') == 'erase'
                    and q is not obj and base.get('referencedDecl', {}).get('id') == var_id):
                self.iter_seen[(where, local, 'erase argument')] += 1
                return
        self.fails.append('%s: the reviewed iterator %s escapes again (%s)' % (where, local, k or 'no parent'))

    def alias_use(self, n, chain, st):
        name = self.aliases[n['referencedDecl']['id']]
        if self.to_integer(chain, loaded_ok=False):   # (a local bound to the view: its value is the view's address)
            self.fails.append('%s:%d in %s: %s, a local bound to rt::%s, turned into an integer (a pointer to integer cast)' % (
                self.rel(st['file']), st['line'], self.function_of(chain), n['referencedDecl'].get('name'), name))
        if self.removes_const(n, chain):
            self.fails.append('%s:%d in %s: const_cast or a const-removing cast on %s, a local bound to rt::%s' % (
                self.rel(st['file']), st['line'], self.function_of(chain), n['referencedDecl'].get('name'), name))
        b = self.binder(n, chain)
        if b:
            self.aliases[b] = name

    @staticmethod
    def expr_chain(chain):
        out = []
        for a in chain:
            if a.get('kind', '').endswith('Stmt') or a.get('kind', '').endswith('Decl'):
                break
            out.append(a)
        return out

    @staticmethod
    def ref_const(qt):
        """is what a reference variable of this type refers to const at its top level (so nothing writes the variable
        through it): `const int &`, `const bool (&)[4]`, `void *const &`, `const int *const &` -- not `const int *&`
        (a pointer to const, itself writable) nor `int &`"""
        t = qt.strip()
        if '(&)' in t:   # (a reference to an array: its elements' type)
            base = t.split('(&)')[0].strip()
        else:
            base = t[:-1].strip() if t.endswith('&') else t
        if base.endswith('const'):   # (`T *const`, `T const`)
            return True
        return base.startswith('const ') and '*' not in base

    @staticmethod
    def is_const(qt):
        return qt.startswith('const ') or ' const' in qt.split('<')[0]

    @classmethod
    def target_const(cls, node):
        """is what this expression designates const: an lvalue's object, a pointer's pointee (None: a plain value)"""
        qt = node.get('type', {}).get('qualType', '')
        if node.get('valueCategory') in ('lvalue', 'xvalue'):
            return cls.is_const(qt)
        if '*' in qt:
            return 'const' in qt.rsplit('*', 1)[0]
        return None

    def to_integer(self, chain, loaded_ok=True):
        """the view itself (its storage: `&view`, an array's decay) turned into an integer. Once the expression has
        loaded a value from it (an lvalue-to-rvalue conversion: a pointer view's value, an element, a member), a cast
        to an integer is of that value -- a read, the view's own address not in it. For a local bound to a view
        (loaded_ok False) any cast to an integer counts: the local's value is the view's address"""
        for a in self.expr_chain(chain):
            if loaded_ok and a.get('kind') == 'ImplicitCastExpr' and a.get('castKind') == 'LValueToRValue':
                return False
            if a.get('castKind') == 'PointerToIntegral':
                return True
        return False

    def removes_const(self, node, chain):
        prev = node
        for a in self.expr_chain(chain):
            k = a.get('kind')
            if k == 'CXXConstCastExpr':
                return True
            if k in CASTS and self.target_const(prev) is True and self.target_const(a) is False:
                return True
            prev = a
        return False

    @staticmethod
    def binder(node, chain):
        """a local reference or pointer this expression is bound to (through casts to const, member and element
        access, `&`, array decay), or None"""
        cur = node
        for a in chain:
            k = a.get('kind')
            inner = a.get('inner', [])
            if k in WRAPPERS or (k == 'ImplicitCastExpr' and a.get('castKind') in (
                    'NoOp', 'DerivedToBase', 'UncheckedDerivedToBase', 'ArrayToPointerDecay')):
                cur = a
                continue
            if k == 'MemberExpr' and a.get('type', {}).get('qualType') != '<bound member function type>':
                cur = a
                continue
            if k == 'ArraySubscriptExpr' and inner and inner[0] is cur:
                cur = a
                continue
            if k == 'UnaryOperator' and a.get('opcode') == '&':
                cur = a
                continue
            if k in ('CXXOperatorCallExpr', 'CXXMemberCallExpr') and a.get('valueCategory') == 'lvalue':
                cur = a
                continue
            if k == 'VarDecl':
                vt = a.get('type', {}).get('qualType', '')
                return a.get('id') if ('&' in vt or '*' in vt) else None
            return None
        return None

    def classify(self, node, chain):
        cur = node
        for i, p in enumerate(chain):
            k = p.get('kind')
            inner = p.get('inner', [])
            first = inner[0] if inner else None
            qt = p.get('type', {}).get('qualType', '')
            if k in WRAPPERS:
                cur = p
                continue
            if k in ('ImplicitCastExpr', 'CXXStaticCastExpr', 'CStyleCastExpr', 'CXXFunctionalCastExpr'):
                ck = p.get('castKind')
                if ck == 'LValueToRValue':
                    return 'READ'
                if ck in ('NoOp', 'UncheckedDerivedToBase', 'DerivedToBase') and self.is_const(qt):
                    return 'READ'
                if ck in ('NoOp', 'UncheckedDerivedToBase', 'DerivedToBase'):
                    cur = p
                    continue
                if ck == 'ArrayToPointerDecay':
                    return 'READ' if self.is_const(qt) else 'ESCAPE pointer (array decay)'
                if ck in ('IntegralCast', 'FloatingCast', 'IntegralToFloating', 'FloatingToIntegral', 'IntegralToBoolean',
                          'FloatingToBoolean', 'ToVoid') and p.get('valueCategory') == 'prvalue':
                    return 'READ'
                return 'UNKNOWN cast %s' % ck
            if k == 'UnaryExprOrTypeTraitExpr' or k == 'CXXTypeidExpr':
                return 'READ'
            if k == 'MemberExpr':
                if qt == '<bound member function type>':
                    call = chain[i + 1] if i + 1 < len(chain) else {}
                    if call.get('kind') != 'CXXMemberCallExpr':
                        return 'UNKNOWN member function use'
                    return self.after_call(call, chain[i + 2:], 'MUTATE')
                cur = p
                continue
            if k == 'ArraySubscriptExpr':
                if first is cur:
                    cur = p
                    continue
                return 'UNKNOWN subscript'
            if k == 'CXXOperatorCallExpr':
                if cur is first:
                    return 'UNKNOWN operator callee'
                return self.after_call(p, chain[i + 1:], 'MUTATE')
            if k == 'BinaryOperator':
                if p.get('opcode') == '=' and first is cur:
                    return self.after_write(p, chain[i + 1:])
                if p.get('opcode') == ',' and inner and inner[0] is cur:
                    return 'READ'
                return 'UNKNOWN binary %s' % p.get('opcode')
            if k == 'CompoundAssignOperator':
                return self.after_write(p, chain[i + 1:]) if first is cur else 'UNKNOWN compound'
            if k == 'UnaryOperator':
                op = p.get('opcode')
                if op in ('++', '--'):
                    return 'WRITE' if p.get('isPostfix') else self.after_write(p, chain[i + 1:])
                if op == '&':
                    return 'ESCAPE address taken'
                return 'UNKNOWN unary %s' % op
            if k in ('CallExpr', 'CXXMemberCallExpr', 'CXXConstructExpr', 'CXXTemporaryObjectExpr', 'InitListExpr'):
                return 'ESCAPE mutable reference argument'
            if k == 'VarDecl':
                vt = p.get('type', {}).get('qualType', '')
                if '&' in vt and not self.is_const(vt):
                    return 'ESCAPE reference bound'
                return 'UNKNOWN variable initialised from it (%s)' % vt
            if k == 'ReturnStmt':
                return 'ESCAPE returned'
            return 'UNKNOWN %s' % k
        return 'UNKNOWN (no parent)'

    @staticmethod
    def discarded(rest):
        """the value of the expression whose parents are `rest` is thrown away (an expression statement)"""
        j = 0
        while j < len(rest) and rest[j].get('kind') in WRAPPERS:
            j += 1
        return j == len(rest) or rest[j].get('kind') in DISCARD

    def after_write(self, op, rest):
        """`=`, `op=` and prefix ++/-- give back the variable as an lvalue: follow it into its consumer"""
        if self.discarded(rest):
            return 'WRITE'
        k = self.classify(op, rest)
        return 'WRITE' if k == 'READ' else k

    def after_call(self, call, rest, what):
        """a non-const call on the variable: its result decides whether an alias escapes"""
        qt = call.get('type', {}).get('qualType', '')
        if call.get('valueCategory') == 'lvalue':      # a reference into it (operator[], front, at): follow that lvalue
            if self.discarded(rest):
                return what
            k = self.classify(call, rest)
            return what if k == 'READ' else k
        if '*' in qt and not self.is_const(qt.split('*')[0]):
            return 'ESCAPE pointer result'
        if 'iterator' in qt and 'const_iterator' not in qt and 'const_local_iterator' not in qt:
            return 'ESCAPE iterator result'
        return what

    def check_casts(self):
        """the run's const_casts and const-removing casts against CAST_REVIEWED, both ways"""
        seen = collections.Counter()
        where = collections.defaultdict(list)
        for (f, line, fn, text), c in self.cast_seen.items():
            seen[(fn, text)] += c
            where[(fn, text)].append('%s:%d' % (f, line))
        for key in sorted(set(seen) | set(self.casts)):
            want = self.casts.get(key, (0, ''))[0]
            if seen[key] > want:
                self.fails.append('%s: %d const-removing cast(s) not in the cast inventory, in %s  | %s' % (
                    ', '.join(where[key]), seen[key] - want, key[0], key[1]))
            elif seen[key] < want:
                self.fails.append('stale cast inventory entry (%d listed, %d found) in %s  | %s' % (want, seen[key], key[0], key[1]))
            else:
                self.notes.append('cast  %s in %s: %d, inventoried: %s  | %s' % (', '.join(where[key]), key[0], want,
                                                                               self.casts[key][1], key[1]))

    def finish_run(self):
        self.stale_reviewed()
        self.check_casts()

    def stale_reviewed(self):
        for key in sorted(self.reviewed):
            if key not in self.reviewed_hit and self.all_vars.get(key[0], ('', False))[1]:
                self.fails.append('stale REVIEWED entry (rt::%s is declared but no use matches it): %s in %s, %s | %s'
                                  % (key[0], key[2], key[1], key[0], key[3]))
            elif key not in self.reviewed_hit:
                self.notes.append('REVIEWED entry dormant (no writable rt::%s in this build): %s | %s' % (key[0], key[1], key[3]))


# ---- runs ---------------------------------------------------------------------------------------------------------
def run(build, repo, allowed, reviewed, table, rw_table=frozenset()):
    build = pathlib.Path(build).resolve()
    db = compdb(build)
    files = runtime_sources(repo)
    ck = Checker(allowed, reviewed, table, casts=CAST_REVIEWED, rw_table=rw_table)
    ck.fails += reconcile(rt_on_disk(repo), files, [rel_port(e['file']) for e in db])
    if ck.fails:
        return ck, files
    for rel in files:
        ent = [e for e in db if rel_port(e['file']) == rel][0]
        bad = check_entry(ent, repo / 'port' / rel)
        if bad:
            ck.fails += bad
            continue
        cmd = ast_command(ent)
        if clang_major(cmd[0]) != CLANG_MAJOR:
            ck.fails.append('%s is not clang %d' % (cmd[0], CLANG_MAJOR))
            continue
        src = {ent['file']: pathlib.Path(ent['file']).read_text().split('\n')}
        for hdr in pathlib.Path(ent['file']).parent.glob('*.h'):
            src[str(hdr)] = hdr.read_text().split('\n')
        ck.begin_tu(rel)
        ck.run_tu(cmd, ent['directory'], ent['file'], src)
        ck.finish_tu(rel, deps_of(dep_command(ent), ent['directory']), '\n'.join(src[ent['file']]))
    ck.finish_run()
    return ck, files


def allowed_pairs(repo):
    built = runtime_sources(repo)
    out = set()
    for v, ws in TABLE_B.items():
        for area, fn in ws:
            f = AREA_FILE.get(area, 'game/rt/%s.cpp' % area)
            out.add((v, f if f in built else 'game/game_rt.cpp', fn))
    return out


def report(ck, title):
    writable = sorted((n, q) for n, (q, w) in ck.all_vars.items() if w)
    print('%s: rt variables %d, writable %d (%s)' % (title, len(ck.all_vars), len(writable),
                                                     ', '.join('%s: %s' % w for w in writable) or 'none'))
    for c in ck.coverage:
        print('  file  ' + c)
    for name, f, line, fn, kind, allowed in ck.uses:
        print('  use   rt::%s %s:%d in %s: %s%s' % (name, f, line, fn, kind, ' (allowed writer)' if allowed else ''))
    for n in ck.notes:
        print('  note  ' + n)
    for m in ck.fails:
        print('FAIL  ' + m)
    print('%s: %s' % (title, 'FAILED' if ck.fails else 'PASSED'))
    return 1 if ck.fails else 0


# ---- fixtures -----------------------------------------------------------------------------------------------------
FIXTURE_H = '''#pragma once
#include <unordered_map>
namespace rt {
extern int &g_fx;                                   // writable, listed
extern std::unordered_map<int, int> &g_fxmap;       // writable, listed
extern const int &g_fxview;                         // a read-only view
extern void *const &g_fxptr;                        // a read-only view of a pointer (its pointee not const)
extern const int &g_fxrw;                           // the read-only view of a TABLE_RW variable ...
namespace rw {
extern int &g_fxrw;                                 // ... and its writable reference, for its writers' files only
}
}
'''
REV_ADDR = ('g_fx', 'fx_writer', 'ESCAPE address taken', 'void fx_writer() { int *p = &g_fx; *p = 1; }')
REV_IT1 = ('g_fxmap', 'cont_fill', 'ESCAPE iterator result', 'for (auto it = g_fxmap.begin(); it != g_fxmap.end();)')
REV_IT2 = ('g_fxmap', 'cont_fill', 'ESCAPE iterator result', 'if (it->second > 4) it = g_fxmap.erase(it); else ++it;')
# name -> dict(src, writers (allowed functions in it), want PASSED/FAILED, frag: every failure must contain it,
#              uses: for a pass, the exact uses seen as 'var:line function KIND', reviewed: extra REVIEWED keys,
#              any: the fragment need be in one failure only, frags: each in some failure and every failure has one,
#              casts: the cast inventory, stub: a shell command standing in for the compiler's dump ({cmd} = the real one))
FIXTURES = {
    'pass_writer.cpp': dict(src='''#include "fx.h"
using rt::g_fx; using rt::g_fxmap;
void fx_writer() { g_fx = 1; g_fx += 2; ++g_fx; g_fx--; --g_fx; g_fxmap.erase(1); g_fxmap[3] = 4; rt::g_fx = 5;
  int y = (g_fx = 7); (void)y; if ((g_fx += 1) > 3) g_fx = 0; for (int i = 0; i < 2; ++g_fx) ++i; }
''', writers=['fx_writer'], want='PASSED', uses=[
        'g_fx:3 fx_writer WRITE', 'g_fx:3 fx_writer WRITE', 'g_fx:3 fx_writer WRITE', 'g_fx:3 fx_writer WRITE',
        'g_fx:3 fx_writer WRITE', 'g_fxmap:3 fx_writer MUTATE', 'g_fxmap:3 fx_writer WRITE', 'g_fx:3 fx_writer WRITE',
        'g_fx:4 fx_writer WRITE', 'g_fx:4 fx_writer WRITE', 'g_fx:4 fx_writer WRITE', 'g_fx:4 fx_writer WRITE']),
    'pass_reads.cpp': dict(src='''#include "fx.h"
using rt::g_fx; using rt::g_fxmap; using rt::g_fxview;
void fx_writer() {}
int fx_reader() { return g_fx + rt::g_fx + (int)g_fxmap.size() + (g_fxmap.count(1) ? 1 : 0) + (g_fxmap.empty() ? 0 : 1) + g_fxview + (int)sizeof g_fx; }
int fx_reader2() { const std::unordered_map<int, int> &m = g_fxmap; int s = 0; for (const auto &kv : m) s += kv.second; return s + (g_fx > 3); }
''', writers=['fx_writer'], want='PASSED', uses=[
        'g_fx:4 fx_reader READ', 'g_fx:4 fx_reader READ', 'g_fxmap:4 fx_reader READ', 'g_fxmap:4 fx_reader READ',
        'g_fxmap:4 fx_reader READ', 'g_fx:4 fx_reader READ', 'g_fxmap:5 fx_reader2 READ', 'g_fx:5 fx_reader2 READ']),
    'pass_shadow.cpp': dict(src='''#include "fx.h"
void fx_shadow() { int g_fx = 0; g_fx = 5; ++g_fx; g_fx += 1; (void)g_fx; std::unordered_map<int, int> g_fxmap; g_fxmap.erase(1); }
''', writers=[], want='PASSED', uses=[]),
    'pass_reviewed.cpp': dict(src='''#include "fx.h"
using rt::g_fx;
void fx_writer() { int *p = &g_fx; *p = 1; }
''', writers=['fx_writer'], want='PASSED', reviewed=[REV_ADDR], uses=['g_fx:3 fx_writer ESCAPE address taken']),
    'pass_dormant_reviewed.cpp': dict(src='''#include "fx.h"
using rt::g_fx;
void fx_writer() { g_fx = 1; }
''', writers=['fx_writer'], want='PASSED', reviewed=[('g_not_yet', 'fx_writer', 'ESCAPE address taken', 'x')],
        uses=['g_fx:3 fx_writer WRITE']),
    'fail_forbidden_fn.cpp': dict(src='''#include "fx.h"
using rt::g_fx;
void fx_writer() { g_fx = 1; }
void fx_other() { g_fx = 3; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_other: WRITE rt::g_fx outside its writers'),
    'fail_qualified.cpp': dict(src='''#include "fx.h"
void fx_q() { rt::g_fx = 1; }
''', writers=[], want='FAILED', frag='in fx_q: WRITE rt::g_fx outside its writers'),
    'fail_compound.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_c() { rt::g_fx += 2; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_c: WRITE rt::g_fx outside its writers'),
    'fail_increment.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_i() { rt::g_fx++; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_i: WRITE rt::g_fx outside its writers'),
    'fail_decrement.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_d() { --rt::g_fx; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_d: WRITE rt::g_fx outside its writers'),
    'fail_mutable_ref.cpp': dict(src='''#include "fx.h"
void take(int &);
void fx_writer() {}
void fx_r() { take(rt::g_fx); }
''', writers=['fx_writer'], want='FAILED', frag='in fx_r: ESCAPE mutable reference argument rt::g_fx'),
    'fail_erase.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_e() { rt::g_fxmap.erase(1); }
''', writers=['fx_writer'], want='FAILED', frag='in fx_e: MUTATE rt::g_fxmap outside its writers'),
    'fail_ref_bound.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_b() { int &r = rt::g_fx; (void)r; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_b: ESCAPE reference bound rt::g_fx'),
    'fail_escape_unreviewed.cpp': dict(src='''#include "fx.h"
void fx_writer() { int *q = &rt::g_fx; *q = 2; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_writer: ESCAPE address taken rt::g_fx (an alias escapes; not reviewed)'),
    'fail_writer_ref_alias.cpp': dict(src='''#include "fx.h"
using rt::g_fxmap;
void cont_fill() { auto &m = g_fxmap; m.erase(1); }
''', writers=['cont_fill'], want='FAILED', frag='in cont_fill: ESCAPE reference bound rt::g_fxmap (an alias escapes; not reviewed)'),
    'fail_writer_ptr_alias.cpp': dict(src='''#include "fx.h"
using rt::g_fxmap;
void cont_fill() { auto *p = &g_fxmap; p->erase(1); }
''', writers=['cont_fill'], want='FAILED', frag='in cont_fill: ESCAPE address taken rt::g_fxmap (an alias escapes; not reviewed)'),
    'fail_write_result_ref.cpp': dict(src='''#include "fx.h"
void fx_writer() { int &r = (rt::g_fx = 1); (void)r; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_writer: ESCAPE reference bound rt::g_fx (an alias escapes; not reviewed)'),
    'fail_write_result_addr.cpp': dict(src='''#include "fx.h"
void fx_writer() { int *p = &++rt::g_fx; (void)p; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_writer: ESCAPE address taken rt::g_fx (an alias escapes; not reviewed)'),
    'fail_impersonation.cpp': dict(src='''#include "fx.h"
void cont_fill() {}
namespace other { void cont_fill() { rt::g_fxmap.clear(); } }
struct S { void cont_fill() { rt::g_fxmap.clear(); } };
''', writers=['cont_fill'], want='FAILED', frag='MUTATE rt::g_fxmap outside its writers'),
    'fail_lambda.cpp': dict(src='''#include "fx.h"
void fx_writer() { auto f = [] { rt::g_fx = 1; }; f(); }
''', writers=['fx_writer'], want='FAILED', frag='WRITE rt::g_fx outside its writers'),
    'fail_const_cast.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_k() { const_cast<int &>(rt::g_fxview) = 1; }
''', writers=['fx_writer'], want='FAILED', frags=['in fx_k: const_cast or a const-removing cast on rt::g_fxview', 'not in the cast inventory']),
    'fail_cstyle_cast.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_k() { (int &)rt::g_fxview = 1; }
''', writers=['fx_writer'], want='FAILED', frags=['in fx_k: const_cast or a const-removing cast on rt::g_fxview', 'not in the cast inventory']),
    'fail_const_alias_cast.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_a() { const int &r = rt::g_fx; const int &r2 = r; const_cast<int &>(r2) = 1; }
''', writers=['fx_writer'], want='FAILED', frags=['in fx_a: const_cast or a const-removing cast on r2, a local bound to rt::g_fx', 'not in the cast inventory']),
    'fail_const_ptr_alias_cast.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_a() { const int *p = &rt::g_fxview; *(int *)p = 1; }
''', writers=['fx_writer'], want='FAILED', frags=['in fx_a: const_cast or a const-removing cast on p, a local bound to rt::g_fxview', 'not in the cast inventory']),
    'fail_using.cpp': dict(src='''#include "fx.h"
using rt::g_fx;
int fx_u() { return g_fx; }
''', writers=[], want='FAILED', frag='using rt::g_fx (writable) in a file holding none of its writers'),
    'fail_temporary.cpp': dict(src='''#include "fx.h"
int g_fx_int;
namespace rt { extern const long long &g_fxl; const long long &g_fxl = ::g_fx_int; }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frag='rt::g_fxl (const long long &) is bound to a temporary'),
    'fail_unlisted.cpp': dict(src='''#include "fx.h"
namespace rt { extern int &g_fx_unlisted; }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frag='writable rt::g_fx_unlisted (int &) is not in table B'),
    'fail_stale_reviewed.cpp': dict(src='''#include "fx.h"
using rt::g_fx;
void fx_writer() { g_fx = 1; }
''', writers=['fx_writer'], want='FAILED', reviewed=[REV_ADDR], frag='stale REVIEWED entry'),
    'fail_parse_error.cpp': dict(src='''#include "fx.h"
void fx_writer() { rt::g_fx = ; }
''', writers=['fx_writer'], want='FAILED', frag='parse of', any=True),
    'fail_ast_empty.cpp': dict(src='''#include "fx.h"
void fx_writer() { rt::g_fx = 1; }
''', writers=['fx_writer'], want='FAILED', stub='true',
        frags=['no top-level declarations walked', 'the syntax-tree dump is incomplete (it stops before its end; 0 top-level']),
    'fail_ast_reindented.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_q() { rt::g_fx = 1; }
''', writers=['fx_writer'], want='FAILED', stub="{cmd} | sed 's/^/ /'",
        frags=['no top-level declarations walked', 'the syntax-tree dump is incomplete (a declaration before the TU']),
    'fail_ast_other_file.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_q() { rt::g_fx = 1; }
''', writers=['fx_writer'], want='FAILED', stub="{cmd_other}", frag='fail_ast_other_file.cpp: '),
    'pass_cast_inventoried.cpp': dict(src='''#include "fx.h"
void fx_k() { const char *s = "a"; char *t = const_cast<char *>(s); char *u = (char *)s; (void)t; (void)u; }
''', writers=[], want='PASSED', uses=[], casts=[('fx_k', 'void fx_k() { const char *s = "a"; char *t = const_cast<char *>(s); char *u = (char *)s; (void)t; (void)u; }', 2)]),
    'fail_cast_new.cpp': dict(src='''#include "fx.h"
void fx_k() { const char *s = "a"; char *t = const_cast<char *>(s); char *u = (char *)s; (void)t; (void)u; }
''', writers=[], want='FAILED', casts=[('fx_k', 'void fx_k() { const char *s = "a"; char *t = const_cast<char *>(s); char *u = (char *)s; (void)t; (void)u; }', 1)],
        frag='1 const-removing cast(s) not in the cast inventory, in fx_k'),
    'fail_cast_stale.cpp': dict(src='''#include "fx.h"
void fx_k() { const char *s = "a"; (void)s; }
''', writers=[], want='FAILED', casts=[('fx_k', 'gone', 1)], frag='stale cast inventory entry (1 listed, 0 found) in fx_k'),
    'fail_ptr_copy_cast.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_p() { const int &r = rt::g_fx; const int *p = &r;
  const int *q = p;
  *const_cast<int *>(q) = 1; }
''', writers=['fx_writer'], want='FAILED', frag='fail_ptr_copy_cast.cpp:5: 1 const-removing cast(s) not in the cast inventory, in fx_p'),
    'fail_overload.cpp': dict(src='''#include "fx.h"
void fx_writer() { rt::g_fx = 1; }
void fx_writer(int) { rt::g_fx = 2; }
''', writers=['fx_writer'], want='FAILED', frags=['allowed writer fx_writer has 2 signatures',
                                                  'allowed writer fx_writer has 2 canonical declarations']),
    'fail_out_of_line_ns.cpp': dict(src='''#include "fx.h"
namespace other { void cont_fill(); }
void cont_fill() {}
void other::cont_fill() { rt::g_fxmap.clear(); }
''', writers=['cont_fill'], want='FAILED', frag='in other::cont_fill: MUTATE rt::g_fxmap outside its writers'),
    'fail_compound_result_alias.cpp': dict(src='''#include "fx.h"
void fx_writer() { int &r = (rt::g_fx += 1); (void)r; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_writer: ESCAPE reference bound rt::g_fx (an alias escapes; not reviewed)'),
    'fail_predecrement_addr.cpp': dict(src='''#include "fx.h"
void fx_writer() { int *p = &--rt::g_fx; (void)p; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_writer: ESCAPE address taken rt::g_fx (an alias escapes; not reviewed)'),
    'fail_unknown_shape.cpp': dict(src='''#include "fx.h"
void fx_writer() { int x = 0; bool c = x > 0; (c ? rt::g_fx : x) = 1; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_writer: UNKNOWN ConditionalOperator rt::g_fx (unclassified, in an allowed writer)'),
    'fail_ast_truncated.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_q() { rt::g_fx = 1; }
''', writers=['fx_writer'], want='FAILED', stub="{cmd} > {d}/trunc.json; head -n $(grep -n '^    }},$' {d}/trunc.json | tail -1 | cut -d: -f1) {d}/trunc.json",
        frags=['the syntax-tree dump is incomplete (it stops before its end', 'the text names rt::g_fx but the syntax tree showed no use']),
    'pass_reviewed_iter.cpp': dict(src='''#include "fx.h"
using rt::g_fxmap;
void cont_fill() {
  for (auto it = g_fxmap.begin(); it != g_fxmap.end();)
    if (it->second > 4) it = g_fxmap.erase(it); else ++it;
}
''', writers=['cont_fill'], want='PASSED', reviewed=[REV_IT1, REV_IT2], uses=[
        'g_fxmap:4 cont_fill ESCAPE iterator result', 'g_fxmap:4 cont_fill ESCAPE iterator result',
        'g_fxmap:5 cont_fill ESCAPE iterator result']),
    'fail_reviewed_iter_stored.cpp': dict(src='''#include "fx.h"
using rt::g_fxmap;
static std::unordered_map<int, int>::iterator keep;
void cont_fill() {
  for (auto it = g_fxmap.begin(); it != g_fxmap.end();)
    if (it->second > 4) it = g_fxmap.erase(it); else { keep = it; ++it; }
}
''', writers=['cont_fill'], want='FAILED', reviewed=[REV_IT1, ('g_fxmap', 'cont_fill', 'ESCAPE iterator result',
        'if (it->second > 4) it = g_fxmap.erase(it); else { keep = it; ++it; }')],
        frag='fail_reviewed_iter_stored.cpp:6 in cont_fill: the reviewed iterator it escapes again'),
    'fail_reviewed_iter_by_ref.cpp': dict(src='''#include "fx.h"
using rt::g_fxmap;
void take(std::unordered_map<int, int>::iterator &);
void cont_fill() {
  for (auto it = g_fxmap.begin(); it != g_fxmap.end();)
    if (it->second > 4) it = g_fxmap.erase(it); else { take(it); ++it; }
}
''', writers=['cont_fill'], want='FAILED', reviewed=[REV_IT1, ('g_fxmap', 'cont_fill', 'ESCAPE iterator result',
        'if (it->second > 4) it = g_fxmap.erase(it); else { take(it); ++it; }')],
        frag='fail_reviewed_iter_by_ref.cpp:6 in cont_fill: the reviewed iterator it escapes again (CallExpr)'),
    'fail_reviewed_iter_static.cpp': dict(src='''#include "fx.h"
using rt::g_fxmap;
void cont_fill() { static auto it = g_fxmap.begin(); (void)(it == g_fxmap.end()); }
''', writers=['cont_fill'], want='FAILED', reviewed=[('g_fxmap', 'cont_fill', 'ESCAPE iterator result',
        'void cont_fill() { static auto it = g_fxmap.begin(); (void)(it == g_fxmap.end()); }')],
        frag='a reviewed iterator of rt::g_fxmap is stored in it, not a local of cont_fill'),
    'fail_template_writer.cpp': dict(src='''#include "fx.h"
void fx_writer() { rt::g_fx = 1; }
template <class T> void fx_writer(T) { rt::g_fx = 2; }
void fx_call() { fx_writer(3); }
''', writers=['fx_writer'], want='FAILED', frags=['a function template named fx_writer, an allowed writer',
                                                  'in template fx_writer: WRITE rt::g_fx outside its writers']),
    'fail_malformed_node.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_q() { rt::g_fx = 1; }
''', writers=['fx_writer'], want='FAILED', stub='''{cmd} | sed 's/"kind": "CompoundStmt"/"knd": "CompoundStmt"/' ''',
        frags=['a malformed syntax-tree node', 'the text names rt::g_fx but the syntax tree showed no use']),
    'fail_unresolved_id.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_q() { rt::g_fx = 1; }
''', writers=['fx_writer'], want='FAILED', stub="{cmd} | python3 {d}/reid.py g_fx",
        frags=['a reference to g_fx whose declaration the walk never saw', 'the text names rt::g_fx but the syntax tree showed no use']),
    'fail_out_of_namespace_def.cpp': dict(src='''#include "fx.h"
int g_fx_backing;
int &rt::g_fx = g_fx_backing;
void fx_writer() {}
void fx_q() { rt::g_fx = 1; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_q: WRITE rt::g_fx outside its writers'),
    'pass_out_of_namespace_def.cpp': dict(src='''#include "fx.h"
int g_fx_backing;
int &rt::g_fx = g_fx_backing;
void fx_writer() { rt::g_fx = 1; }
''', writers=['fx_writer'], want='PASSED', uses=['g_fx:4 fx_writer WRITE']),
    'fail_pointer_to_integer.cpp': dict(src='''#include "fx.h"
#include <cstdint>
void fx_writer() {}
void fx_u() { uintptr_t u = reinterpret_cast<uintptr_t>(&rt::g_fxview); *reinterpret_cast<int *>(u) = 1; }
void fx_v() { uintptr_t u = (uintptr_t)&rt::g_fxview; *(int *)u = 2; }
void fx_w() { const int *p = &rt::g_fxview; uintptr_t u = (uintptr_t)p; *(int *)u = 3; }
''', writers=['fx_writer'], want='FAILED', frags=['in fx_u: rt::g_fxview turned into an integer', 'in fx_v: rt::g_fxview turned into an integer',
                                                  'in fx_w: p, a local bound to rt::g_fxview, turned into an integer']),
    'pass_pointer_view_value_to_integer.cpp': dict(src='''#include "fx.h"
#include <cstdint>
void fx_writer() {}
int fx_r() { return static_cast<int>(reinterpret_cast<uintptr_t>(rt::g_fxptr)); }
uintptr_t fx_s() { using rt::g_fxptr; return (uintptr_t)g_fxptr + reinterpret_cast<uintptr_t>(&*static_cast<char *>(g_fxptr)); }
''', writers=['fx_writer'], want='PASSED', uses=[]),
    'fail_pointer_view_address_to_integer.cpp': dict(src='''#include "fx.h"
#include <cstdint>
void fx_writer() {}
void fx_u() { uintptr_t u = reinterpret_cast<uintptr_t>(&rt::g_fxptr); *reinterpret_cast<void **>(u) = nullptr; }
void fx_v() { void *const *p = &rt::g_fxptr; uintptr_t u = (uintptr_t)p; *(void **)u = nullptr; }
''', writers=['fx_writer'], want='FAILED', frags=['in fx_u: rt::g_fxptr turned into an integer',
                                                  'in fx_v: p, a local bound to rt::g_fxptr, turned into an integer']),
    'fail_pointer_view_const_cast.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_k() { const_cast<void *&>(rt::g_fxptr) = nullptr; }
''', writers=['fx_writer'], want='FAILED', frags=['in fx_k: const_cast or a const-removing cast on rt::g_fxptr', 'not in the cast inventory']),
    'fail_view_cstyle_ref_cast.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_k() { (int &)rt::g_fxview = 1; }
''', writers=['fx_writer'], want='FAILED', frags=['in fx_k: const_cast or a const-removing cast on rt::g_fxview', 'not in the cast inventory']),
    'fail_pointer_view_address_cast_write.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_k() { *(void **)&rt::g_fxptr = 0; }
''', writers=['fx_writer'], want='FAILED', frags=['in fx_k: const_cast or a const-removing cast on rt::g_fxptr', 'not in the cast inventory']),
    'fail_view_cstyle_bound.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
void fx_k() { int &r = (int &)rt::g_fxview; r = 1; }
void fx_l() { void **p = (void **)&rt::g_fxptr; *p = nullptr; }
''', writers=['fx_writer'], want='FAILED', frags=['in fx_k: const_cast or a const-removing cast on rt::g_fxview',
                                                  'in fx_l: const_cast or a const-removing cast on rt::g_fxptr', 'not in the cast inventory']),
    'fail_pointer_to_const_writable.cpp': dict(src='''#include "fx.h"
namespace rt { extern const int *&g_fxcp; }
void fx_writer() {}
void fx_q() { rt::g_fxcp = nullptr; }
''', writers=['fx_writer'], want='FAILED', frags=['writable rt::g_fxcp (const int *&) is not in table B', 'in fx_q: WRITE rt::g_fxcp']),
    'pass_const_pointer_view.cpp': dict(src='''#include "fx.h"
namespace rt { extern const int *const &g_fxcpv; extern const bool (&g_fxarr)[4]; }
void fx_writer() {}
int fx_r() { return *rt::g_fxcpv + rt::g_fxarr[1]; }
''', writers=['fx_writer'], want='PASSED', uses=[]),
    'fail_reviewed_iter_custom_op.cpp': dict(src='''#include "fx.h"
using rt::g_fxmap;
struct Tag {};
bool operator==(const std::unordered_map<int, int>::iterator &, Tag) { return false; }
void cont_fill() {
  for (auto it = g_fxmap.begin(); it != g_fxmap.end();)
    if (it == Tag{}) it = g_fxmap.erase(it); else ++it;
}
''', writers=['cont_fill'], want='FAILED', reviewed=[('g_fxmap', 'cont_fill', 'ESCAPE iterator result',
        'for (auto it = g_fxmap.begin(); it != g_fxmap.end();)'), ('g_fxmap', 'cont_fill', 'ESCAPE iterator result',
        'if (it == Tag{}) it = g_fxmap.erase(it); else ++it;')],
        frag="the reviewed iterator it goes to operator==, not an unordered_map iterator's own operator"),
    # rt::rw
    'pass_rw_writer.cpp': dict(src='''#include "fx.h"
using rt::rw::g_fxrw;
void fx_writer() { g_fxrw = 1; ++rt::rw::g_fxrw; }
int fx_reader() { return g_fxrw + rt::g_fxrw; }
''', writers=['fx_writer'], want='PASSED', uses=['rw::g_fxrw:3 fx_writer WRITE', 'rw::g_fxrw:3 fx_writer WRITE',
                                                 'rw::g_fxrw:4 fx_reader READ']),
    'pass_rw_reader.cpp': dict(src='''#include "fx.h"
using rt::g_fxrw;
int fx_reader() { return g_fxrw + rt::g_fxrw; }
''', writers=[], want='PASSED', uses=[]),
    'pass_rw_out_of_namespace_def.cpp': dict(src='''#include "fx.h"
int g_fxrw_backing;
int &rt::rw::g_fxrw = g_fxrw_backing;
void fx_writer() { rt::rw::g_fxrw = 1; }
''', writers=['fx_writer'], want='PASSED', uses=['rw::g_fxrw:4 fx_writer WRITE']),
    'fail_rw_write_outside_writer.cpp': dict(src='''#include "fx.h"
using rt::rw::g_fxrw;
void fx_writer() { g_fxrw = 1; }
void fx_other() { g_fxrw = 2; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_other: WRITE rt::rw::g_fxrw outside its writers'),
    'fail_rw_out_of_namespace_def.cpp': dict(src='''#include "fx.h"
int g_fxrw_backing;
int &rt::rw::g_fxrw = g_fxrw_backing;
void fx_writer() {}
void fx_q() { rt::rw::g_fxrw = 1; }
''', writers=['fx_writer'], want='FAILED', frag='in fx_q: WRITE rt::rw::g_fxrw outside its writers'),
    'fail_rw_using_in_non_writer.cpp': dict(src='''#include "fx.h"
using rt::rw::g_fxrw;
int fx_reader() { return g_fxrw; }
''', writers=[], want='FAILED', frags=['using rt::rw::g_fxrw in a file holding none of its writers',
                                       'rt::rw::g_fxrw named in a file holding none of its writers']),
    'fail_rw_read_in_non_writer.cpp': dict(src='''#include "fx.h"
int fx_reader() { return rt::rw::g_fxrw; }
''', writers=[], want='FAILED', frag='rt::rw::g_fxrw named in a file holding none of its writers'),
    'fail_unknown_nested_namespace.cpp': dict(src='''#include "fx.h"
namespace rt { namespace sneaky { extern int &g_fxs; } }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frag='namespace rt::sneaky nested in namespace rt: only rt::rw may be'),
    'fail_anonymous_nested_namespace.cpp': dict(src='''#include "fx.h"
namespace rt { namespace { int g_fxa; } }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frag='namespace rt::(anonymous) nested in namespace rt'),
    'fail_inline_nested_namespace.cpp': dict(src='''#include "fx.h"
namespace rt { inline namespace v2 { extern int &g_fxi; } }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frag='namespace rt::v2 (inline) nested in namespace rt'),
    'fail_namespace_in_rw.cpp': dict(src='''#include "fx.h"
namespace rt { namespace rw { namespace deeper { extern int &g_fxd; } } }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frag='namespace rt::rw::deeper nested in namespace rt'),
    'fail_rw_not_listed.cpp': dict(src='''#include "fx.h"
namespace rt { namespace rw { extern int &g_fxnew; } }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frag='rt::rw::g_fxnew (int &) is not listed in TABLE_RW'),
    'fail_rw_const.cpp': dict(src='''#include "fx.h"
namespace rt { namespace rw { extern const int &g_fxview; } }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frags=['rt::rw::g_fxview (const int &) is const',
                                                  'rt::rw::g_fxview (const int &) is not listed in TABLE_RW']),
    'fail_linkage_nested_namespace.cpp': dict(src='''#include "fx.h"
namespace rt { extern "C++" { namespace detail { extern int &g_fxld; } } }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frag='namespace rt::detail nested in namespace rt: only rt::rw may be'),
    'fail_linkage_nested_in_rw.cpp': dict(src='''#include "fx.h"
namespace rt { namespace rw { extern "C++" { namespace deeper { extern int &g_fxlr; } } } }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frag='namespace rt::rw::deeper nested in namespace rt: only rt::rw may be'),
    'fail_extern_c_unlisted.cpp': dict(src='''#include "fx.h"
namespace rt { extern "C" { extern int &g_fxc_unlisted; } }
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', frag='writable rt::g_fxc_unlisted (int &) is not in table B'),
    'pass_rw_qualified_def_in_rt.cpp': dict(src='''#include "fx.h"
int g_fxrw_backing;
namespace rt { int &rw::g_fxrw = ::g_fxrw_backing; }
void fx_writer() { rt::rw::g_fxrw = 1; }
''', writers=['fx_writer'], want='PASSED', uses=['rw::g_fxrw:4 fx_writer WRITE'], plain_none='g_fxrw'),
    'fail_rw_plain_writable.cpp': dict(src='''#include "fx.h"
void fx_writer() {}
''', writers=['fx_writer'], want='FAILED', rw_table={'g_fxrw', 'g_fx'},
        frag='writable rt::g_fx (int &): it has read-only users, so plain rt::g_fx must be a const view'),
}
# reconcile(on_disk, hal, compdb files) cases: name -> (on_disk, hal, db, the fragment every failure must contain)
R_DISK = ['game/rt/a.cpp', 'game/rt/b.cpp']
R_HAL = ['game/game_rt.cpp', 'game/rt/a.cpp', 'game/rt/b.cpp']
RECONCILE = {
    'pass_lists_agree': (R_DISK, R_HAL, R_HAL + ['game/other.cpp'], None),
    'fail_empty_list': ([], [], [], 'game_hal'),
    'fail_no_game_rt': (R_DISK, R_HAL[1:], R_HAL, 'game/game_rt.cpp'),
    'fail_missing_compdb': (R_DISK, R_HAL, R_HAL[:2], 'game/rt/b.cpp has 0 compile commands'),
    'fail_two_compdb': (R_DISK, R_HAL, R_HAL + ['game/rt/a.cpp'], 'game/rt/a.cpp has 2 compile commands'),
    'fail_not_in_cmake': (R_DISK + ['game/rt/c.cpp'], R_HAL, R_HAL + ['game/rt/c.cpp'], 'game/rt/c.cpp'),
}


N_ENTRY = 0
REID = '''import sys
name, lines, last_id, var, done = sys.argv[1], sys.stdin.read().split('\\n'), None, False, False
for i, ln in enumerate(lines):
    t = ln.strip()
    if t.startswith('"id": "'):
        last_id = i
    elif t == '"kind": "VarDecl",':
        var = True
    elif var and not done and t == '"name": "%s",' % name and last_id is not None:
        lines[last_id] = lines[last_id].split('"id"')[0] + '"id": "0xdead0001",'
        done = True
    elif t.startswith('"kind"'):
        var = False
sys.stdout.write('\\n'.join(lines))
'''


def entry_cases(d):
    """check_entry cases: name -> (entry, expected path, the fragment every failure must contain, or None)"""
    d = pathlib.Path(d)
    (d / 'src').mkdir()
    (d / 'src' / 'a.cpp').write_text('int a;\n')
    (d / 'src' / 'b.cpp').write_text('int b;\n')
    (d / 'link.cpp').symlink_to(d / 'src' / 'a.cpp')
    a, b = str(d / 'src' / 'a.cpp'), str(d / 'src' / 'b.cpp')
    e = lambda f, cmd: {'directory': str(d), 'file': f, 'command': cmd}
    return {
        'pass_entry': (e(a, shlex.join(['clang++', '-c', a, '-o', 'a.o'])), a, None),
        'pass_entry_symlink': (e(str(d / 'link.cpp'), shlex.join(['clang++', '-c', str(d / 'link.cpp')])), a, None),
        'pass_entry_relative': (e('src/a.cpp', 'clang++ -c src/a.cpp'), a, None),
        'fail_entry_other_file': (e(b, shlex.join(['clang++', '-c', b])), a, 'compiles'),
        'fail_entry_named_twice': (e(a, shlex.join(['clang++', '-c', a, a])), a, 'has 2 input operands'),
        'fail_entry_not_named': (e(a, shlex.join(['clang++', '-c', b])), a, 'compiles %s (its input operand' % b),
        'fail_entry_mt_decoy': (e(a, shlex.join(['clang++', '-MT', a, '-c', b])), a, 'compiles %s (its input operand' % b),
        'fail_entry_unknown_option': (e(a, shlex.join(['clang++', '-fwhatever', b, '-c', a])), a, 'has 2 input operands'),
    }


def reuse_case(d, entry_for, base):
    """two files through one checker; the second's dump has a local variable renumbered to the first file's id of
    rt::g_fx: ids are per file, so its writes are a local's (no use), not rt::g_fx's"""
    d = pathlib.Path(d)
    f1, f2 = d / 'reuse1.cpp', d / 'reuse2.cpp'
    f1.write_text('#include "fx.h"\nvoid fx_writer() { rt::g_fx = 1; }\n')
    src2 = '#include "fx.h"\nvoid fx_local() { int g_fx = 0; g_fx = 5; ++g_fx; }\n'
    f2.write_text(src2)
    ck = Checker({(v, 'reuse1.cpp', 'fx_writer') for v in ('g_fx', 'g_fxmap', 'g_fxrw')}, {}, {'g_fx', 'g_fxmap', 'g_fxrw'},
                 rel=lambda p: pathlib.Path(p).name, decl_header=lambda r: r == 'fx.h', cast_file=lambda r: False,
                 rw_table={'g_fxrw'})
    ck.begin_tu('reuse1.cpp')
    ck.run_tu(ast_command(entry_for(f1)), base['directory'], str(f1), {str(f1): f1.read_text().split('\n')})
    ck.finish_tu('reuse1.cpp', deps_of(dep_command(entry_for(f1)), base['directory']), f1.read_text())
    first = [i for i, v in ck.rt_vars.items() if v[0] == 'g_fx']
    dump = subprocess.run(ast_command(entry_for(f2)), cwd=base['directory'], capture_output=True, text=True).stdout
    fn = [n for n in json.loads(dump)['inner'] if n.get('name') == 'fx_local']
    local = [v['id'] for v in json.loads(json.dumps(fn))[0]['inner'][0]['inner'][0]['inner'] if v.get('name') == 'g_fx']
    ok = len(first) == 1 and len(local) == 1 and ('"id": "%s"' % first[0]) not in dump
    if ok:
        (d / 'reuse2.json').write_text(dump.replace('"%s"' % local[0], '"%s"' % first[0]))
        n_before = len(ck.uses)
        ck.begin_tu('reuse2.cpp')
        ck.run_tu('cat ' + shlex.quote(str(d / 'reuse2.json')), base['directory'], str(f2), {str(f2): src2.split('\n')}, shell=True)
        ck.finish_tu('reuse2.cpp', deps_of(dep_command(entry_for(f2)), base['directory']), src2)
        ck.finish_run()
        ok = not ck.fails and len(ck.uses) == n_before
    print('%s %-30s expected PASSED (the renumbered local is no use of rt::g_fx), got %s%s' % (
        'ok   ' if ok else 'WRONG', 'pass_cross_file_id_reuse', 'FAILED' if ck.fails else 'PASSED',
        '' if not ck.fails else ': ' + ' / '.join(ck.fails)))
    return not ok


def selftest(build):
    bad = 0
    db = compdb(pathlib.Path(build).resolve())
    base = [e for e in db if rel_port(e['file']) == 'game/game_rt.cpp'][0]
    with tempfile.TemporaryDirectory(prefix='rt_writers_fx_') as d:
        (pathlib.Path(d) / 'fx.h').write_text(FIXTURE_H)
        (pathlib.Path(d) / 'reid.py').write_text(REID)
        (pathlib.Path(d) / 'other.cpp').write_text('#include "fx.h"\nint fx_other_file() { return rt::g_fxview; }\n')

        def entry_for(path):
            return substitute_source(base, path)

        for name, fx in FIXTURES.items():
            f = pathlib.Path(d) / name
            f.write_text(fx['src'])
            allowed = {(v, name, w) for v in ('g_fx', 'g_fxmap', 'g_fxrw') for w in fx['writers']}
            reviewed = {k: 'fixture' for k in fx.get('reviewed', [])}
            casts = {(fn, t): (c, 'fixture') for fn, t, c in fx.get('casts', [])}
            ck = Checker(allowed, reviewed, {'g_fx', 'g_fxmap', 'g_fxrw'}, rel=lambda p: pathlib.Path(p).name,
                         decl_header=lambda r: r == 'fx.h', casts=casts, cast_file=lambda r, n=name: r in (n, 'fx.h'),
                         rw_table=fx.get('rw_table', {'g_fxrw'}))
            ent = entry_for(f)
            cmd = ast_command(ent)
            if cmd[-1] != str(f) or clang_major(cmd[0]) != CLANG_MAJOR:
                print('FAIL  fixture command does not name the fixture, or is not clang %d: %s' % (CLANG_MAJOR, cmd[-1]))
                return 1
            ck.begin_tu(name)
            if 'stub' in fx:
                sh = fx['stub'].format(cmd=shlex.join(cmd), d=shlex.quote(d),
                                       cmd_other=shlex.join(ast_command(entry_for(pathlib.Path(d) / 'other.cpp'))))
                ck.run_tu(sh, base['directory'], str(f), {str(f): fx['src'].split('\n')}, shell=True)
            else:
                ck.run_tu(cmd, base['directory'], str(f), {str(f): fx['src'].split('\n')})
            ck.finish_tu(name, deps_of(dep_command(ent), base['directory']), fx['src'])
            ck.finish_run()
            got = 'FAILED' if ck.fails else 'PASSED'
            frag = fx.get('frag')
            match = any if fx.get('any') else all     # (a parse error may fail on its recovery nodes as well)
            why_ok = frag is None or (ck.fails and match(frag in m for m in ck.fails))
            if 'frags' in fx:
                why_ok = all(any(fr in m for m in ck.fails) for fr in fx['frags']) and all(
                    any(fr in m for fr in fx['frags']) for m in ck.fails)
            ok = got == fx['want'] and why_ok and (name == 'fail_parse_error.cpp' or not any('parse of' in m for m in ck.fails))
            seen = ['%s:%d %s %s' % (u[0], u[2], u[3], u[4]) for u in ck.uses]
            if 'plain_none' in fx and ck.all_vars.get(fx['plain_none'], ('', False))[1]:
                ok = False   # (the qualified rt::rw definition taken for a writable plain rt:: one)
                print('WRONG %s: a writable plain rt::%s was collected' % (name, fx['plain_none']))
            if fx['want'] == 'PASSED' and sorted(seen) != sorted(fx['uses']):
                ok = False
                print('WRONG %s uses: expected %s' % (name, fx['uses']))
            bad += not ok
            print('%s %-30s expected %s, got %s%s' % ('ok   ' if ok else 'WRONG', name, fx['want'], got,
                                                    '' if not ck.fails else ': ' + ' / '.join(ck.fails)))
            if fx['want'] == 'PASSED':
                print('        uses seen (exactly as expected): ' + ('; '.join(seen) or 'none'))
            for n in ck.notes:
                print('        note ' + n)
        bad += reuse_case(d, entry_for, base)
        global N_ENTRY
        cases = entry_cases(d)
        N_ENTRY = len(cases)
        for name, (ent, exp, frag) in cases.items():
            fails = check_entry(ent, exp)
            ok = (not fails) if frag is None else (bool(fails) and all(frag in m for m in fails))
            bad += not ok
            print('%s %-30s expected %s, got %s%s' % ('ok   ' if ok else 'WRONG', name, 'PASSED' if frag is None else 'FAILED',
                                                    'FAILED' if fails else 'PASSED', '' if not fails else ': ' + ' / '.join(fails)))
        for name, (disk, hal, dbf, frag) in RECONCILE.items():
            fails = reconcile(disk, hal, dbf)
            ok = (not fails) if frag is None else (bool(fails) and all(frag in m for m in fails))
            bad += not ok
            print('%s %-30s expected %s, got %s%s' % ('ok   ' if ok else 'WRONG', name, 'PASSED' if frag is None else 'FAILED',
                                                    'FAILED' if fails else 'PASSED', '' if not fails else ': ' + ' / '.join(fails)))
    print('selftest: %s (%d fixtures, 1 two-file case, %d compile-command cases, %d list cases)' % (
        'PASSED' if not bad else '%d WRONG' % bad, len(FIXTURES), N_ENTRY, len(RECONCILE)))
    return 1 if bad else 0


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ('check', 'selftest'):
        sys.exit(__doc__)
    build = sys.argv[2]
    if sys.argv[1] == 'selftest':
        sys.exit(selftest(build))
    repo = pathlib.Path(build).resolve()
    while not (repo / 'port' / 'game' / 'game.cmake').exists() and repo != repo.parent:
        repo = repo.parent
    ck, files = run(build, repo, allowed_pairs(repo), REVIEWED, set(TABLE_B), TABLE_RW)
    sys.exit(report(ck, 'rt_writers (%d files: %s)' % (len(files), ', '.join(files))))


if __name__ == '__main__':
    main()

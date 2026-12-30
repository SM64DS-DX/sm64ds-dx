#!/usr/bin/env python3
"""The full pre-install test in one command: golden + golden_extra (BASE vs NEW) and the gameplay sweep's set on NEW,
all at once, the games of all three sharing one cap (SM64DS_GAME_SLOTS: port/tests/game_slots.py).

  /usr/bin/python3 -I port/tests/full_test.py BASE_BIN NEW_BIN --out D [--jobs N] [--only REGEX] [--who NAME]
                                              [--one-slot] [--no-lock] [--skip golden,golden_extra,sweep]

  BASE_BIN   the build NEW is compared with (golden / golden_extra compare: every picture and sound byte for byte)
  NEW_BIN    the build to install; the sweep runs it
  --out      the run's folder (on the internal disk; created): golden/, golden_extra/, sweep/, *.log, summary.md
  --jobs     games at once for the whole test (default: this Mac's performance cores, at most one per 3 GB)
  --only     the sweep's cases (default the pre-install set: ^(ast-|vs-|mg-|arrive-|spots-|gap-|chk-))
  --who      the name for the GPU turn file and log (default $SM64DS_GPU_WHO, else 'full_test.py')
  --one-slot take one GPU slot (A, else B) instead of both
  --upload-stride N  the sweep's renderer upload in play every N-th frame instead of every frame (sweep.py
             --upload-stride: not the minigames, whose Touchless pointer is placed from the last upload). Default 1:
             every frame, as the sweep has always run; needs a build with SM64DS_UPLOAD_STRIDE (older ones upload
             every frame whatever it says)
  --no-lock  the caller holds the GPU lock(s) already (SM64DS_GPU_LOCK_HELD=1 does the same)

Every game goes through the internal-disk runner (port-review-astra/local-test: internal.py for golden, the runner's
prepared app for the sweep), as when the three ran one after another. Pass/fail is each tool's own, unchanged:
golden/golden_extra exit 0 (identical), the sweep exit 0 (every case passed). Exit status: 0 all three passed,
1 something failed or differed, 2 a run could not start.

GPU lock (DSPorts/sweep/GPU_RULES.md): waits while the player's game is open and while /tmp/sm64ds-gpu.next names
someone else, then takes slot A and B (both: this runs the whole machine for its ~12 minutes), with the rule-10 trap
(given back on exit, Ctrl-C, SIGTERM, SIGHUP), and logs the run in GPU_RUNS.log. The next-turn file is left alone.
"""
import os, re, signal, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
WORK = os.path.dirname(REPO)
sys.path.insert(0, HERE)
import game_slots  # noqa: E402

SETUP = os.path.join(WORK, 'port-review-astra', 'local-test', 'setup.py')
SWEEP_SET = '^(ast-|vs-|mg-|arrive-|spots-|gap-|chk-)'
LOCKS = ('/tmp/sm64ds-gpu.lock', '/tmp/sm64ds-gpu.lockB')
NEXT = '/tmp/sm64ds-gpu.next'
GPU_LOG = os.path.join(WORK, 'sweep', 'GPU_RUNS.log')
PY = '/usr/bin/python3'


def say(msg):
    print('full_test: %s' % msg, flush=True)


def user_game_open():
    p = subprocess.run(['pgrep', '-fl', 'MacOS/sm64ds'], capture_output=True, text=True).stdout
    return any('/MacOS/sm64ds' in ln and 'SM64DS-Batch' not in ln for ln in p.splitlines())


def take_locks(who, both):
    said = None
    while True:
        why = None
        if user_game_open():
            why = "the player's game is open"
        else:
            try:
                nxt = open(NEXT).read().strip()
            except OSError:
                nxt = ''
            if nxt and who.lower() not in (nxt.lower(), *nxt.lower().split()):
                why = 'the next turn is %r (%s)' % (nxt, NEXT)
        if why is None:
            got = []
            for lk in LOCKS:
                try:
                    os.mkdir(lk)
                    got.append(lk)
                    if not both:
                        break
                except FileExistsError:
                    if both:
                        break
            if got and (len(got) == 2 or not both):
                return got
            for lk in got:
                os.rmdir(lk)
            why = 'GPU slot%s held' % (' A or B' if both else 's A and B')
        if why != said:
            say('waiting: %s' % why)
            said = why
        time.sleep(5)


def main(argv):
    if not argv or argv[0] in ('-h', '--help', 'help'):
        print(__doc__)
        return 0
    opts = {'--out': '', '--jobs': '', '--only': SWEEP_SET, '--who': os.environ.get('SM64DS_GPU_WHO', '') or 'full_test.py',
            '--skip': '', '--upload-stride': '1'}
    flags = {'--one-slot': False, '--no-lock': os.environ.get('SM64DS_GPU_LOCK_HELD', '') in ('1', 'yes', 'true')}
    pos, i = [], 0
    while i < len(argv):
        a = argv[i]
        if a in opts:
            if i + 1 >= len(argv):
                print('full_test: %s needs a value' % a, file=sys.stderr)
                return 2
            opts[a] = argv[i + 1]
            i += 2
        elif a in flags:
            flags[a] = True
            i += 1
        elif a.startswith('-'):
            print('full_test: unknown option %r (see --help)' % a, file=sys.stderr)
            return 2
        else:
            pos.append(a)
            i += 1
    if len(pos) != 2 or not opts['--out']:
        print('full_test: give BASE_BIN NEW_BIN --out D (see --help)', file=sys.stderr)
        return 2
    base, new = map(os.path.abspath, pos)
    for b in (base, new):
        if not os.path.isfile(b):
            print('full_test: no binary at %s' % b, file=sys.stderr)
            return 2
    out = os.path.abspath(opts['--out'])
    if out.startswith('/Volumes/'):
        print('full_test: --out must be on the internal disk (the pictures are big; copy the reports back)', file=sys.stderr)
        return 2
    if os.path.exists(os.path.join(out, 'summary.md')):
        print('full_test: %s already holds a run: give a fresh --out' % out, file=sys.stderr)
        return 2
    skip = set(filter(None, opts['--skip'].split(',')))
    jobs = int(opts['--jobs']) if opts['--jobs'] else game_slots.auto_jobs()
    os.makedirs(out, exist_ok=True)
    cache = subprocess.run([PY, '-I', SETUP], capture_output=True, text=True, check=True).stdout.strip()
    if not cache or cache.startswith('/Volumes/'):
        print('full_test: no internal-disk runner cache (%r)' % cache, file=sys.stderr)
        return 2

    env = dict(os.environ)
    env.update({game_slots.ENV: '%s:%d' % (os.path.join(out, '.slots'), jobs), 'SM64DS_GAME_FAMILY': str(os.getpid()),
                'SM64DS_GPU_LOCK_HELD': '1', 'SM64DS_BATCH_CACHE': cache})
    internal = os.path.join(cache, 'internal.py')
    runs = []
    if 'golden' not in skip:
        runs.append(('golden', [PY, '-I', internal, os.path.join(HERE, 'golden.py'), 'compare', base, new,
                                '--dir', os.path.join(out, 'golden'), '--jobs', '8']))
    if 'golden_extra' not in skip:
        runs.append(('golden_extra', [PY, '-I', internal, os.path.join(HERE, 'golden_extra.py'), 'compare', base, new,
                                      '--dir', os.path.join(out, 'golden_extra'), '--jobs', '12']))
    if 'sweep' not in skip:
        runs.append(('sweep', [PY, '-I', os.path.join(HERE, 'sweep.py'), 'run', '--only', opts['--only'],
                               '--jobs', str(max(jobs, 2) * 2), '--bin', new, '--out', os.path.join(out, 'sweep'),
                               '--who', opts['--who'], '--no-lock', '--cache', cache, '--upload-stride', opts['--upload-stride']]))

    procs, locks = [], []

    def give_back(*_):
        for _, p, _ in procs:   # (each tool in its own session: its games too -- golden's die with their group)
            try:
                os.killpg(p.pid, signal.SIGTERM)
            except OSError:
                pass
        for _, p, _ in procs:
            try:
                p.wait(timeout=30)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(p.pid, signal.SIGKILL)
                except OSError:
                    pass
        for lk in locks:
            try:
                os.rmdir(lk)
            except OSError:
                pass
        locks.clear()

    def on_signal(sig, frame):
        give_back()
        raise SystemExit(128 + sig)
    for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, on_signal)

    t0 = None
    try:
        if not flags['--no-lock']:
            locks[:] = take_locks(opts['--who'], not flags['--one-slot'])
            say('GPU %s taken' % ' + '.join(locks))
        t0 = time.time()
        say('%d games at once; %s' % (jobs, ', '.join(n for n, _ in runs)))
        for name, cmd in runs:
            log = open(os.path.join(out, name + '.log'), 'w')
            procs.append((name, subprocess.Popen(cmd, env=env, stdout=log, stderr=subprocess.STDOUT, cwd=out,
                                                 start_new_session=True), log))
        codes = {}
        while len(codes) < len(procs):
            for name, p, log in procs:
                if name not in codes and p.poll() is not None:
                    codes[name] = p.returncode
                    log.close()
                    say('%s done (exit %d) at %.0f s' % (name, p.returncode, time.time() - t0))
            time.sleep(1)
    finally:
        give_back()
        if t0 is not None and not flags['--no-lock']:
            try:
                with open(GPU_LOG, 'a') as f:
                    f.write('%s\t%s\tfull_test %d games at once: %s [%s]\t%s\n' % (
                        time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(t0)), time.strftime('%Y-%m-%d %H:%M:%S'),
                        jobs, ', '.join(n for n, _ in runs), opts['--who'], new))
            except OSError:
                pass
    wall = time.time() - t0
    lines = ['# Full test %s' % time.strftime('%Y-%m-%d %H:%M'), '', 'Base %s, new %s, %d games at once, %.1f min wall.' %
             (base, new, jobs, wall / 60), '']
    ok = True
    for name, _, _ in procs:
        tail = open(os.path.join(out, name + '.log'), errors='replace').read().splitlines()
        key = [ln for ln in tail if re.match(r'(golden: (IDENTICAL|DIFFERENT|PROBLEM)|sweep: \d+/\d+ passed)', ln)]
        lines.append('- **%s**: exit %d%s' % (name, codes[name], (' -- ' + ' / '.join(key[-3:])) if key else ''))
        ok = ok and codes[name] == 0
    lines += ['', 'Logs: %s/{golden,golden_extra,sweep}.log; the sweep report %s/sweep/report.md' % (out, out)]
    open(os.path.join(out, 'summary.md'), 'w').write('\n'.join(lines) + '\n')
    print('\n'.join(lines))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

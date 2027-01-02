#!/usr/bin/env python3
"""Golden replay test for the macOS host: the safety net for behaviour-identical refactors.

Runs a fixed set of deterministic routes (recorded replays in ../test_replays plus two scripted
routes) through a built `sm64ds`, each under fixed graphics/audio settings, and keeps every shot
(PNG at fixed frames) and the run's --wav. Two runs of the same build must be byte-identical;
a code move that is meant to change nothing must stay byte-identical too.

  golden.sh record  [--bin B] [--dir D]       run B (default build/game/app/sm64ds) into D/ref
  golden.sh check   [--bin B] [--dir D]       run B into D/last and compare with D/ref
  golden.sh compare BIN_A BIN_B [--dir D]     run two builds (into D/a, D/b) and compare them
  golden.sh diff    DIR_A DIR_B               compare two existing output folders
  golden.sh list                              the cases

  options: --only bob,castle-rt (route or case names)  --jobs N (default 2)  --size WxH (960x540)

D defaults to $GOLDEN_DIR, else <repo>/../golden (outside the repository: the pictures are big
and come from the player's ROM). Exit status: 0 byte-identical, 1 different, 2 a run failed.

Where pictures differ the report gives, per file, how many pixels, the largest channel step, the
bounding box and which parts of the picture (a 4x4 grid); D/<run>/diffs/ gets an image per file
(the reference dimmed, the changed pixels red). Where a --wav differs it gives the first sample
that differs (as a time), how many samples and the largest step.

Every recorded picture is checked for being real (not one flat colour, not black), and each
texture-pack run for pack hits > 0 (a run that loads no pack shows plain DS art and still
compares equal to itself). Pictures are read with ffmpeg; the rest is the Python standard library.
"""
import array, hashlib, json, os, shutil, struct, subprocess, sys, time, wave, zlib
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import game_slots  # noqa: E402  (the games-at-once cap shared with sweep.py: port/tests/full_test.py)

# Pictures are decoded with ffmpeg (Homebrew's); everything else is the Python standard library.
FFMPEG = shutil.which('ffmpeg') or '/opt/homebrew/bin/ffmpeg'
if not os.path.exists(FFMPEG):
    FFMPEG = None  # (byte comparison still works; pixel reports and blank checks need ffmpeg)

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
WORK = os.path.dirname(REPO)  # the folder holding the repo: replays, ROM, textures, sounds
REPLAYS = os.path.join(WORK, 'test_replays')

# ---- the settings sets -------------------------------------------------------------------
# Rendering and audio rows only: camera/control rows change how a replay plays and stay as
# recorded. dyn_res is off everywhere (it follows the clock, so it is not deterministic).
SETS = {
    # the DS look: no hi-res, no pack, the DS's lighting/shadows/sound, 30 fps, 4:3
    'ds': dict(hires=0, texpack=0, texfilter=0, materials=0, lighting=0, curved=0, smooth_joints=0, shadows=0, ao=0,
               reflections=0, bloom=0, sun_rays=0, sun_glare=0, hdr=0, dof=0, grading=0, rim_light=0,
               silhouette=0, outlines=0, ambience=0, grass=0, impact_fx=0, footprints=0, framerate=0,
               upscale=0, dyn_res=0, render_thread=0, widescreen=0, filter2d=0, sharp_text=0,
               audio_quality=0, native_effects=0, reverb=0, ambient_sound=0),
    # ray traced: shadows, occlusion and reflections traced, 60 interpolated, MetalFX quality
    'rt': dict(hires=1, texpack=1, texfilter=1, materials=1, lighting=1, curved=1, smooth_joints=1, shadows=1, ao=1,
               reflections=1, bloom=1, sun_rays=1, sun_glare=1, hdr=1, dof=1, grading=1, rim_light=1,
               silhouette=1, outlines=0, ambience=1, grass=1, impact_fx=1, footprints=1, framerate=1,
               upscale=1, dyn_res=0, render_thread=1, widescreen=1, filter2d=3, sharp_text=1,
               audio_quality=2, native_effects=1, reverb=1, ambient_sound=2),
    # shadow mapped + screen-space AO, cel shading, strong post, DS-exact 120, headphones
    'sm': dict(hires=1, texpack=1, texfilter=1, materials=1, lighting=1, curved=1, smooth_joints=1, shadows=3, ao=2,
               reflections=0, bloom=2, sun_rays=1, sun_glare=1, hdr=0, dof=2, grading=2, rim_light=1,
               silhouette=1, outlines=1, ambience=1, grass=1, impact_fx=1, footprints=1, framerate=5,
               upscale=0, dyn_res=0, render_thread=1, widescreen=1, filter2d=1, sharp_text=1,
               audio_quality=1, native_effects=1, reverb=1, ambient_sound=1, sound_mode=2, spatial=1),
}

# ---- the routes --------------------------------------------------------------------------
# frames: run length; every/start: a shot every N frames from `start` (plus the final frame's)
ROUTES = {
    # title -> main menu -> file select -> castle grounds -> moat (underwater) -> star select -> Bob-omb Battlefield
    'bob': dict(replay='c2_to2700.inputs', save='start.sav', env={'SM64DS_WARP': '6@2750'},
                args=['--press', '1@2950+3', '--press', '1@2990+3', '--press', '1@3290+3',
                      '--camera', '2500@3150+150'],
                frames=3600, every=150, start=300, blank_ok=[3000]),   # (3000: the white fade into the course)
    # a session: menus -> castle grounds -> main hall (lobby) and rooms
    'castle': dict(replay='user_2026-11-30_2143.inputs', save='user_2026-11-30_2143.sav', env={},
                   args=[], frames=9600, every=600, start=600),
    # local split-screen VS (2 pads): VS lobby, course select, a Castle Grounds match
    'vs': dict(replay=None, save=None, env={'SM64DS_PADS': '2', 'SM64DS_VS_CHOICE': '1', 'SM64DS_SCENE': '6@700'},
               args=['--press', '0x1@1450+6', '--press', '0x1@1900+6'], frames=2700, every=300, start=900),
    # two-player co-op adventure on the bob route: split castle grounds and moat, shared screen in BoB
    'coop': dict(replay='c2_to2700.inputs', save='start.sav', env={'SM64DS_COOP': '2', 'SM64DS_WARP': '6@2750'},
                 args=['--press', '1@2950+3', '--press', '1@2990+3', '--press', '1@3290+3'],
                 frames=3600, every=300, start=300, blank_ok=[3000]),
}

CASES = [('bob', 'ds'), ('bob', 'rt'), ('bob', 'sm'),
         ('castle', 'ds'), ('castle', 'rt'), ('castle', 'sm'),
         ('vs', 'rt'), ('coop', 'sm')]


def case_name(route, sset):
    return '%s-%s' % (route, sset)


def sha256(path, chunk=1 << 20):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(chunk), b''):
            h.update(b)
    return h.hexdigest()


def tree_fingerprint(root):
    """Paths, sizes and modification times of every file under root (what the game could load)."""
    if not os.path.isdir(root):
        return 'missing'
    h = hashlib.sha256()
    n = 0
    for d, dirs, files in os.walk(root):
        dirs.sort()
        for fn in sorted(files):
            p = os.path.join(d, fn)
            st = os.stat(p)
            h.update(('%s %d %d\n' % (os.path.relpath(p, root), st.st_size, int(st.st_mtime))).encode())
            n += 1
    return '%s (%d files)' % (h.hexdigest()[:16], n)


def rom_path():
    if os.environ.get('SM64DS_ROM'):
        return os.environ['SM64DS_ROM']
    roms = os.path.join(WORK, 'roms')
    for fn in sorted(os.listdir(roms)) if os.path.isdir(roms) else []:
        if fn.lower().endswith('.nds'):
            return os.path.join(roms, fn)
    sys.exit('golden: no ROM (set SM64DS_ROM)')


def git_state():
    try:
        head = subprocess.run(['git', '-C', REPO, 'rev-parse', '--short', 'HEAD'], capture_output=True, text=True).stdout.strip()
        dirty = subprocess.run(['git', '-C', REPO, 'status', '--porcelain', '--untracked-files=no', '--', 'port/game'],
                               capture_output=True, text=True).stdout.strip()
        return head + (' + uncommitted changes in port/game' if dirty else '')
    except OSError:
        return '?'


def environment(binary):
    pack_root = os.environ.get('SM64DS_PACK_DIR') or os.path.join(WORK, 'textures')
    return {
        'binary': os.path.abspath(binary),
        'binary_sha256': sha256(binary),
        'git': git_state(),
        'rom_sha256': sha256(rom_path())[:16],
        'pack_root': pack_root,
        'pack_upscaled_4x': tree_fingerprint(os.path.join(pack_root, 'upscaled_4x')),
        'pack_music': tree_fingerprint(os.path.join(pack_root, 'music')),
        'sounds': tree_fingerprint(os.path.join(WORK, 'sounds')),
        'when': time.strftime('%Y-%m-%d %H:%M:%S'),
    }


# ---- running a case ----------------------------------------------------------------------
def run_case(binary, out, route, sset, size):
    r = ROUTES[route]
    name = case_name(route, sset)
    d = os.path.join(out, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    env = {k: v for k, v in os.environ.items() if not k.startswith('SM64DS_') or k in ('SM64DS_PACK_DIR',)}
    env['SM64DS_ROM'] = rom_path()
    env['SM64DS_PACK_TRACE'] = '1'          # (the pack hits line)
    env['SM64DS_VOICE_DIR'] = ''            # (no voice pack: the goldens are the game's own voices)
    env['SM64DS_AUDIO_SYNC'] = '1'          # (each frame's sound mixed on the game's thread, not a queue racing the renderer)
    env['SM64DS_ACOUSTICS_SYNC'] = '1'      # (the sound-path search likewise)
    env['SM64DS_SHOT_FROM'] = str(r['start'])
    env['SM64DS_RECORD'] = os.path.join(d, 'record.inputs')  # (never the live build/last_run.inputs)
    save = os.path.join(d, 'run.sav')       # a fresh copy each run: the game writes into it
    if r['save']:
        shutil.copyfile(os.path.join(REPLAYS, r['save']), save)
    env['SM64DS_SAVE'] = save
    env.update(r['env'])
    args = [os.path.abspath(binary)]
    if r['replay']:
        args += ['--replay', os.path.join(REPLAYS, r['replay'])]
    args += r['args']
    args += ['--frames', str(r['frames']), '--size', r.get('size', size), '--audio', '0',   # (a route's own: golden_areas' shape)
             '--wav', os.path.join(d, 'audio.wav'), '--shot', os.path.join(d, 'shot.png'),
             '--shot-every', str(r['every'])]
    args += ['--set', 'coop_screen=0', '--set', 'coop_split2=1', '--set', 'vs_split2=1', '--set', 'touchless=0']   # (Touchless Auto, its old default; Shared when close: the co-op cases cover joining and splitting; two players above and below, as the cases were made. The game's defaults: Always split, side by side)
    for k, v in SETS[sset].items():
        args += ['--set', '%s=%d' % (k, v)]
    t0 = time.time()
    with game_slots.slot(), open(os.path.join(d, 'stderr.log'), 'w') as log:
        t0 = time.time()   # (the game's own time: not the wait for a slot)
        try:
            p = subprocess.run(args, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=900, cwd=d)
            code = p.returncode
        except subprocess.TimeoutExpired:
            code = 'timeout'
    for junk in ('run.sav', 'record.inputs'):
        if os.path.exists(os.path.join(d, junk)):
            os.remove(os.path.join(d, junk))
    hits = None
    with open(os.path.join(d, 'stderr.log'), errors='replace') as log:
        for line in log:
            if 'pack hits' in line:
                try:
                    hits = int(line.split('pack hits')[1].split(',')[0])
                except ValueError:
                    pass
    files = sorted(f for f in os.listdir(d) if f.endswith('.png') or f.endswith('.wav'))
    info = {'exit': code, 'seconds': round(time.time() - t0, 1), 'pack_hits': hits,
            'files': {f: sha256(os.path.join(d, f)) for f in files},
            'command': ' '.join(args[1:])}
    with open(os.path.join(d, 'case.json'), 'w') as f:
        json.dump(info, f, indent=1)
    return name, info


def run_all(binary, out, cases, size, jobs):
    if not os.path.isfile(binary):
        sys.exit('golden: no binary at %s (build it: ninja -C build/game/app sm64ds)' % binary)
    os.makedirs(out, exist_ok=True)
    man = {'environment': environment(binary), 'size': size, 'cases': {}}
    print('golden: %s -> %s (%d cases, %d at a time)' % (binary, out, len(cases), jobs))
    # (a copy: other sessions rebuild in this checkout, and a binary swapped mid-run mixes two builds)
    snap = os.path.join(out, 'sm64ds')
    shutil.copy2(binary, snap)
    binary = snap
    with ThreadPoolExecutor(max_workers=jobs) as ex:
        for name, info in ex.map(lambda c: run_case(binary, out, c[0], c[1], size), cases):
            ok = info['exit'] == 0
            print('  %-11s %s  %5.1fs  %2d files%s' % (name, 'ok  ' if ok else 'FAIL', info['seconds'], len(info['files']),
                  '' if info['pack_hits'] is None else '  pack hits %d' % info['pack_hits']))
            man['cases'][name] = info
    with open(os.path.join(out, 'manifest.json'), 'w') as f:
        json.dump(man, f, indent=1)
    return man


# ---- checks on one run -------------------------------------------------------------------
def sanity(out, man):
    """Pictures that are blank or black, runs that failed, pack runs that loaded no pack."""
    problems = []
    for name, info in sorted(man['cases'].items()):
        blank_ok = ['shot_f%05d.png' % f for f in ROUTES[name.split('-')[0]].get('blank_ok', [])]
        if info['exit'] != 0:
            problems.append('%s: exit %s (see %s)' % (name, info['exit'], os.path.join(out, name, 'stderr.log')))
        sset = name.split('-')[-1]
        if SETS.get(sset, {}).get('texpack') and not info.get('pack_hits'):
            problems.append('%s: texture pack set but no pack hits (no pack loaded?)' % name)
        if not any(f.endswith('.png') for f in info['files']):
            problems.append('%s: no pictures' % name)
        if 'audio.wav' not in info['files']:
            problems.append('%s: no audio.wav' % name)
        else:
            peak = wav_peak(os.path.join(out, name, 'audio.wav'))
            if peak < 64:
                problems.append('%s: audio.wav is silent (peak %d)' % (name, peak))
        if FFMPEG is None:
            continue
        for f in info['files']:
            if not f.endswith('.png') or f in blank_ok:
                continue
            w, h, px = decode(os.path.join(out, name, f), (160, 90))
            counts = {}
            for i in range(0, len(px), 3):
                k = px[i:i + 3]
                counts[k] = counts.get(k, 0) + 1
            top = max(counts.values()) / float(w * h)
            lmax = max(px)
            if lmax < 24 or top > 0.90 or len(counts) < 32:
                problems.append('%s/%s: looks blank (brightest %d, one colour covers %.0f%%, %d colours)' %
                                (name, f, lmax, top * 100, len(counts)))
    return problems


def wav_peak(path):
    with wave.open(path) as w:
        a = array.array('h', w.readframes(w.getnframes()))
    return max((abs(v) for v in a), default=0)


# ---- comparing two runs ------------------------------------------------------------------
def png_size(path):
    with open(path, 'rb') as f:
        head = f.read(24)
    return struct.unpack('>II', head[16:24])


def decode(path, size=None):
    """(width, height, RGB bytes) of a picture, scaled to size (w, h) if given."""
    w, h = size or png_size(path)
    cmd = [FFMPEG, '-loglevel', 'error', '-i', path]
    if size:
        cmd += ['-vf', 'scale=%d:%d:flags=area' % size]
    cmd += ['-f', 'rawvideo', '-pix_fmt', 'rgb24', '-']
    px = subprocess.run(cmd, capture_output=True, check=True).stdout
    return w, h, px


def write_png(path, w, h, rgb):
    raw = b''.join(b'\x00' + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


DIM = bytes(v * 2 // 5 for v in range(256))


def describe_png(a, b, diff_out):
    if FFMPEG is None:
        return 'pixels differ (ffmpeg needed for where)'
    if png_size(a) != png_size(b):
        return 'sizes differ: %dx%d vs %dx%d' % (png_size(a) + png_size(b))
    w, h, pa = decode(a)
    _, _, pb = decode(b)
    if pa == pb:
        return 'same pixels, different file bytes (PNG encoding)'
    out = bytearray(pa.translate(DIM))   # the reference dimmed, the changed pixels red
    row = w * 3
    count, maxstep = 0, 0
    x0, y0, x1, y1 = w, h, -1, -1
    cells = set()
    for y in range(h):
        ra, rb = pa[y * row:(y + 1) * row], pb[y * row:(y + 1) * row]
        if ra == rb:
            continue
        for x in range(w):
            i = x * 3
            if ra[i:i + 3] != rb[i:i + 3]:
                count += 1
                maxstep = max(maxstep, abs(ra[i] - rb[i]), abs(ra[i + 1] - rb[i + 1]), abs(ra[i + 2] - rb[i + 2]))
                x0, y0, x1, y1 = min(x0, x), min(y0, y), max(x1, x), max(y1, y)
                cells.add('%s%d' % ('abcd'[y * 4 // h], x * 4 // w + 1))
                out[y * row + i:y * row + i + 3] = b'\xff\x20\x20'
    write_png(diff_out, w, h, bytes(out))
    return ('%d pixels (%.2f%%), largest step %d, box x %d-%d y %d-%d, cells %s (rows a-d top to bottom, columns 1-4)'
            % (count, 100.0 * count / (w * h), maxstep, x0, x1, y0, y1, ' '.join(sorted(cells))))


def describe_wav(a, b, frames):
    with wave.open(a) as wa, wave.open(b) as wb:
        if (wa.getnchannels(), wa.getframerate()) != (wb.getnchannels(), wb.getframerate()):
            return 'format differs'
        rate, ch = wa.getframerate(), wa.getnchannels()
        sa = array.array('h', wa.readframes(wa.getnframes()))
        sb = array.array('h', wb.readframes(wb.getnframes()))
    n = min(len(sa), len(sb))
    first, count, step = None, 0, 0
    for i in range(n):
        if sa[i] != sb[i]:
            if first is None:
                first = i
            count += 1
            step = max(step, abs(sa[i] - sb[i]))
    parts = []
    if len(sa) != len(sb):
        parts.append('lengths %.2fs vs %.2fs' % (len(sa) / ch / rate, len(sb) / ch / rate))
    if first is not None:
        parts.append('first difference at %.3fs (frame ~%d), %d samples differ, largest step %d'
                     % (first / ch / rate, int(first / float(len(sa)) * frames), count, step))
    return ', '.join(parts) or 'same samples, different header'


def equivalent(dir_a, dir_b, name, f):
    """a file whose hashes differ that its own route still counts as the same: only a route that names a comparator for
    that file (route['same_as'] = {file: function(path_a, path_b, case)}; golden_areas' audio routes, for trace.txt).
    No other route has one, whatever else is imported: golden's and golden_extra's files are compared by hash only"""
    fn = ROUTES.get(name.split('-')[0], {}).get('same_as', {}).get(f)
    return bool(fn) and fn(os.path.join(dir_a, name, f), os.path.join(dir_b, name, f), name)


def compare(dir_a, dir_b, report_dir):
    ma = json.load(open(os.path.join(dir_a, 'manifest.json')))
    mb = json.load(open(os.path.join(dir_b, 'manifest.json')))
    ea, eb = ma['environment'], mb['environment']
    for k in ('rom_sha256', 'pack_root', 'pack_upscaled_4x', 'pack_music', 'sounds'):
        if ea.get(k) != eb.get(k):
            print('golden: WARNING %s changed between the runs (%s -> %s): differences may be the data, not the code;'
                  ' re-record the reference from the base build' % (k, ea.get(k), eb.get(k)))
    if ma.get('size') != mb.get('size'):
        print('golden: WARNING picture sizes differ (%s vs %s)' % (ma.get('size'), mb.get('size')))
    same = total = alike = 0
    bad = []
    for name in sorted(set(ma['cases']) | set(mb['cases'])):
        ca, cb = ma['cases'].get(name), mb['cases'].get(name)
        if not ca or not cb:
            bad.append((name, '', 'only in %s' % (dir_a if ca else dir_b)))
            continue
        for f in sorted(set(ca['files']) | set(cb['files'])):
            total += 1
            ha, hb = ca['files'].get(f), cb['files'].get(f)
            if ha == hb:
                same += 1
                continue
            if ha and hb and equivalent(dir_a, dir_b, name, f):
                same += 1
                alike += 1
                continue
            if not ha or not hb:
                bad.append((name, f, 'missing from %s' % (dir_b if ha else dir_a)))
            elif f.endswith('.png'):
                bad.append((name, f, describe_png(os.path.join(dir_a, name, f), os.path.join(dir_b, name, f),
                                                  os.path.join(report_dir, 'diffs', name, f))))
            else:
                bad.append((name, f, describe_wav(os.path.join(dir_a, name, f), os.path.join(dir_b, name, f),
                                                  ROUTES.get(name.split('-')[0], {}).get('frames', 0))))
    print('golden: %s (git %s) vs %s (git %s)' % (dir_a, ea.get('git'), dir_b, eb.get('git')))
    if not bad:
        if not alike:
            print('golden: IDENTICAL -- all %d files byte-identical across %d cases' % (total, len(ma['cases'])))
        else:
            print("golden: IDENTICAL -- all %d files the same across %d cases: %d byte-identical, %d the same by their "
                  "route's comparator (above), not byte for byte" % (total, len(ma['cases']), total - alike, alike))
        return 0
    print('golden: DIFFERENT -- %d of %d files differ:' % (len(bad), total))
    for name, f, why in bad:
        print('  %-11s %-18s %s' % (name, f, why))
    if FFMPEG is not None and any(f.endswith('.png') for _, f, _ in bad):
        print('golden: diff pictures in %s' % os.path.join(report_dir, 'diffs'))
    return 1


# ---- command line ------------------------------------------------------------------------
def main(argv):
    if not argv or argv[0] in ('-h', '--help', 'help'):
        print(__doc__)
        return 0
    cmd, rest = argv[0], argv[1:]
    opts = {'--bin': os.path.join(REPO, 'build/game/app/sm64ds'),
            '--dir': os.environ.get('GOLDEN_DIR') or os.path.join(WORK, 'golden'),
            '--only': '', '--jobs': '2', '--size': '960x540'}
    pos = []
    i = 0
    while i < len(rest):
        if rest[i] in opts and i + 1 < len(rest):
            opts[rest[i]] = rest[i + 1]
            i += 2
        else:
            pos.append(rest[i])
            i += 1
    cases = CASES
    if opts['--only']:
        want = opts['--only'].split(',')
        cases = [c for c in CASES if c[0] in want or case_name(*c) in want]
    jobs, size, top = int(opts['--jobs']), opts['--size'], opts['--dir']
    if cmd == 'list':
        for route, sset in CASES:
            r = ROUTES[route]
            print('%-11s %s, frames %d, a shot every %d from %d' % (case_name(route, sset), r['replay'] or 'scripted', r['frames'], r['every'], r['start']))
        return 0

    def run_and_check(binary, out):
        man = run_all(binary, out, cases, size, jobs)
        problems = sanity(out, man)
        for p in problems:
            print('golden: PROBLEM ' + p)
        return man, problems

    if cmd == 'record':
        out = os.path.join(top, 'ref')
        _, problems = run_and_check(opts['--bin'], out)
        print('golden: reference recorded in %s%s' % (out, '' if not problems else ' -- WITH PROBLEMS above'))
        return 2 if problems else 0
    if cmd == 'check':
        ref, out = os.path.join(top, 'ref'), os.path.join(top, 'last')
        if not os.path.isfile(os.path.join(ref, 'manifest.json')):
            sys.exit('golden: no reference in %s (run: golden.sh record)' % ref)
        _, problems = run_and_check(opts['--bin'], out)
        res = compare(ref, out, out)
        return 2 if problems else res
    if cmd == 'compare' and len(pos) == 2:
        a, b = os.path.join(top, 'a'), os.path.join(top, 'b')
        if game_slots.slots():   # (under a shared cap -- full_test.py -- both builds at once: the cap is the limit)
            with ThreadPoolExecutor(max_workers=2) as ex:
                fa, fb = ex.submit(run_and_check, pos[0], a), ex.submit(run_and_check, pos[1], b)
                (_, pa), (_, pb) = fa.result(), fb.result()
        else:
            _, pa = run_and_check(pos[0], a)
            _, pb = run_and_check(pos[1], b)
        res = compare(a, b, b)
        return 2 if (pa or pb) else res
    if cmd == 'diff' and len(pos) == 2:
        return compare(pos[0], pos[1], pos[1])
    print(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

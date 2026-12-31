#!/usr/bin/env python3
"""Gameplay sweep: every part of the game loads and plays, at every player count, with no trap, freeze or blank picture.

The matrix is port/tests/sweep_cases.json:
  adventure  every main course and every mission (through the course's real star select: SM64DS_STARSEL, with the
             earlier stars marked collected by SM64DS_STARS so the select's first free plate is that mission), the
             courses' inner parts, the secret and Bowser levels and the castle areas (SM64DS_WARP) -- each with 1, 2,
             3 and 4 players (co-op, SM64DS_COOP=n). Player one walks a square, jumps and turns the camera; the
             others walk and jump too (SM64DS_LOCAL_STICK / _PRESS). Then the pause's EXIT COURSE.
  vs         every VS course on the course select (the DS's four and the port's extra courses) in both modes (Star
             Search, Battle) with 2, 3 and 4 players; everyone walks and jumps; then the split pause's Quit VS.
  minigames  every row of the minigame list (SM64DS_MG) under Touchless mode, played with one fixed mix of inputs
             (A, B, the D-pad, the sticks, the touch pointer) long enough for most to reach their end page, then
             quit from its pause (Start, Down, A).
  assisted   the game state does the hard part (SM64DS_SPAWN / GOTO / FLAGS / COOP_ASK / COOP_LIVES), then a few
             presses finish it: a star put on player one and collected (back at the castle, the team's star), the
             cannon (opened, entered, aimed, fired, flown; then player 2's turn), the co-op start hall and its board
             (2-4 players), a player's lives running out ("Out until the next course").
  replay     real play: recorded sessions (DSPorts/test_replays, the json's "assets"), played to their end.
  fuzz       seeded random keys for every player (1-4) on a round of places: traps, freezes, blank pictures.
  coopgap    co-op gaps from the wifi co-op mod's list: an enemy by player 2 while player one is far (SM64DS_DIVERGE
             follows it every DS step).
  coopspots  co-op start spots: players 2-4 at the level's own spots by player one's entrance (2-4 players, a fixed
             overview camera in the shots), or beside player one where the level has none.
  coopcheck  the co-op checklist's items 2-6 by their traces (voices, caps, a prize's camera, eggs, cannons),
             with the DS's rule beside them where a switch gives it.

Each case passes when: the run exits cleanly (no trap, no OS_Terminate, no "stopped at frame"); the game is not frozen
(player one's position or the pictures change through the play window); every expected player shows up in the state
trace during play; the expected level is loaded; no play picture is blank; leaving returns to the castle / the title /
the minigame menu. Frame time (the game's step plus the 3D upload, as the live window builds it every frame) is
recorded for each case; slow cases are flagged in the report.

Every game launch goes through the internal-disk runner (no launch from the external drive: macOS asks the user to
allow it). The runner's cache is found with port-review-astra/local-test/setup.py (or --cache). The binary is copied
once into a local test app (internal.py prepare), so a rebuild during a run doesn't mix two builds.

  python3 -I port/tests/sweep.py run    [--only REGEX] [--jobs N] [--bin B] [--out D] [--size WxH] [--set k=v ...]
                                        [--cache C] [--no-upload] [--who NAME] [--no-lock]
                                        [--env SM64DS_X=v ...: a game switch for every case, after the case's own]
                                        [--again: run the chosen cases again into an existing --out]
  python3 -I port/tests/sweep.py list   [--only REGEX]
  python3 -I port/tests/sweep.py report D        (the report and contact sheets again from a run's folder)
  python3 -I port/tests/sweep.py rejudge D       (judge a run's kept logs again after a judge change, then report)
  python3 -I port/tests/sweep.py run --twice ... (each case twice with SM64DS_DIVERGE, the world every DS step:
                                        D/twice.md names the first DS step and the actors where the two runs part)

  --only    case names matching the regular expression (e.g. 'adv-bob-', 'vs-.*-3p', 'mg-0[0-9]')
  --jobs    games at a time (default 2; half as many while another session's test games run beside it; under
            port/tests/full_test.py, SM64DS_GAME_SLOTS caps the games of golden and the sweep together). The
            longest cases start first
  --out     the run's folder (default <DSPorts>/sweep/run-YYYYmmdd-HHMMSS, outside the repository)
  --who     who runs it, for the GPU turn file and log (default $SM64DS_GPU_WHO, else 'sweep.py')
  --upload-stride N  in play, the renderer's upload every N-th frame, not every frame (SM64DS_UPLOAD_STRIDE; a build
            without it uploads every frame). Never for the minigames: their Touchless pointer is placed from the last
            upload, so their play would change. Frame times then cover 1 frame in N
  --no-lock skip the GPU lock (only when you hold it yourself; SM64DS_GPU_LOCK_HELD=1 does the same)
  -h, --help this text. An unknown option or a stray argument is an error (exit 2): nothing runs.

GPU lock (DSPorts/sweep/GPU_RULES.md): 'run' takes the shared lock before its first game and gives it back when it
ends, also on Ctrl-C / SIGTERM / SIGHUP (its games are stopped first). It waits while the player's game is open, while
/tmp/sm64ds-gpu.next names another session (the name in that file matching --who: no wait for quiet), and until no
sm64ds has run for 25 s; then mkdir /tmp/sm64ds-gpu.lock. The run is logged in DSPorts/sweep/GPU_RUNS.log. A caller
that already holds the lock sets SM64DS_GPU_LOCK_HELD=1 (or --no-lock): no wait, no lock, no log line (theirs).

Output: D/report.md (a table: case, pass/fail, reason, shot, ms/frame), D/report.html (the same with pictures),
D/contact_<group>.png (one picture per case, numbered as in the report), D/cases/<case>/ (log.txt, shots as JPEG,
result.json). Exit status 0 all passed, 1 some failed. Never run it while the player's game is open: the sweep waits.
"""
import json, math, os, re, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
WORK = os.path.dirname(REPO)   # the folder holding the repo
sys.path.insert(0, HERE)
import golden as G  # noqa: E402  (PNG decode / write, ffmpeg)
import game_slots  # noqa: E402  (the games-at-once cap shared with golden.py: port/tests/full_test.py)

CASES_JSON = os.path.join(HERE, 'sweep_cases.json')
SETUP = os.path.join(WORK, 'port-review-astra', 'local-test', 'setup.py')
FATAL = re.compile(r'the game trapped|OS_Terminate|FATAL|stopped at frame|Segmentation fault|Abort trap|'
                   r'Invalid call_indirect|out of bounds memory', re.I)
CASTLE = {1, 2, 3, 4, 5, 50}
SLOW_MS = 16.7   # a case whose mean game + upload time passes one 60 fps frame is flagged slow

# ---- the cases ------------------------------------------------------------------------------------
def slug(name):
    return re.sub(r'[^a-z0-9]+', '', name.lower().split(':')[0].split('(')[0])[:10]


def walk_inputs(start, n_players, jump_key):
    """player one: a square walked (four sides of 120 frames), a jump every 60 frames, the camera turned; the others
    each a different way, jumping at other times. Returns (args, env)."""
    args = []
    dirs = [(0, 4096), (4096, 0), (0, -4096), (-4096, 0)]
    for i, (x, y) in enumerate(dirs):
        args += ['--stick', '%d,%d@%d+118' % (x, y, start + i * 120)]
    for f in range(start + 30, start + 480, 60):
        args += ['--press', '%s@%d+6' % (jump_key, f)]
    args += ['--camera', '2500@%d+120' % (start + 490), '--camera', '-2500@%d+60' % (start + 620)]
    stick, press = [], []
    for p in range(1, n_players):
        for i in range(4):
            x, y = dirs[(i + p) % 4]
            stick.append('%d:%d,%d,0@%d+118' % (p, x, y, start + i * 120))
        for f in range(start + 30 + 15 * p, start + 480, 60):
            press.append('%d:%s@%d+6' % (p, jump_key, f))
    env = {}
    if stick:
        env['SM64DS_LOCAL_STICK'] = ';'.join(stick)
        env['SM64DS_LOCAL_PRESS'] = ';'.join(press)
    return args, env


def adventure_cases(cfg):
    a = cfg['adventure']
    out = []
    go = a['boot']['go_at']
    boot_args = ['--press', '1@2950+3', '--press', '1@3000+3', '--press', '1@3100+3', '--press', '1@3200+3',
                 '--press', '1@3290+3']
    play = 3400
    # the pause (Start), EXIT COURSE (Down x3, A). The DS opens the pause's menu only when the player can leave
    # (dScStage_c's pause: func_02029408 and health, else the plain PAUSE page, state 0xb -- e.g. just hit by an
    # enemy), and ignores Start while a message is up or the player is stuck in the ground, so two more tries, each
    # Start, Down x3, A: if the first Start was ignored the second try leaves; if it opened the plain page, the second
    # try's Start closes it and the third try leaves. Once back at the castle a later try only pauses and unpauses
    # there (the exit is judged at the first castle level after the first try)
    quit_args = []
    for t in (4000, 4400, 4800):
        quit_args += ['--press', '0x8@%d+4' % t] + sum((['--press', '0x80@%d+4' % (t + d)] for d in (60, 120, 180)), []) + \
                     ['--press', '0x1@%d+4' % (t + 240)]
    groups = [('course', c, m) for c in a['courses'] for m in range(1, a['missions'] + 1)]
    groups += [('inner', c, 1) for c in a['inner']] + [('secret', c, 1) for c in a['secret']]
    groups += [('castle', c, 1) for c in a['castle']]
    for n in a['players']:
        for kind, c, m in groups:
            env = {'SM64DS_COOP': str(n)} if n > 1 else {}
            if kind == 'course':
                env['SM64DS_STARSEL'] = '%d@%d' % (c['sub'], go)
                env['SM64DS_STARS'] = 'all:%02x' % ((1 << m) - 2)   # (stars 1..m-1 collected: the select's plate m)
                name = 'adv-%s-s%d-%dp' % (slug(c['name']), m, n)
                title = '%s, star %d, %dP' % (c['name'], m, n)
            else:
                env['SM64DS_WARP'] = '%d@%d' % (c['sub'], go)
                name = 'adv-%s%d-%dp' % (slug(c['name']), c['sub'], n)
                title = '%s, %dP' % (c['name'], n)
            wargs, wenv = walk_inputs(play, n, '0x1')
            env.update(wenv)
            leave = kind != 'castle'   # (the castle's pause has no EXIT COURSE)
            out.append(dict(name=name, title=title, group='adventure', kind=kind, players=n, sub=c['sub'],
                            probe=c.get('probe', False), replay=a['boot']['replay'], save=a['boot']['save'], env=env,
                            args=boot_args + wargs + (quit_args if leave else []), frames=5400 if leave else 4100,
                            play=(play, play + 560), shots_from=play - 100, every=150, leave=leave))
    return out


def vs_cases(cfg):
    v = cfg['vs']
    out = []
    play = 2000
    for n in v['players']:
        for mode in v['modes']:
            for c in v['courses']:
                args = []
                for i in range(c['k']):   # (the course select is up by 1200, on its first course)
                    args += ['--press', '0x10@%d+4' % (1220 + 20 * i)]
                args += ['--press', '0x1@1450+6', '--press', '0x1@1900+6']
                wargs, wenv = walk_inputs(play, n, '0x2')   # (VS: B jumps, A is Yoshi's tongue)
                args += wargs + ['--press', '0x1@%d+4' % (play + 300)]
                env = {'SM64DS_PADS': str(n), 'SM64DS_VS_CHOICE': str(n - 1), 'SM64DS_SCENE': '6@700',
                       'SM64DS_VS_MODE': mode, 'SM64DS_VS_PAUSE': '%d,%d' % (play + 700, play + 760)}
                env.update(wenv)
                out.append(dict(name='vs-%s-%s-%dp' % (mode, slug(c['name']), n),
                                title='VS %s, %s, %dP' % ('Battle' if mode == 'battle' else 'Star Search', c['name'], n),
                                group='vs', kind=mode, players=n, sub=c['sub'], probe=False, replay=None, save=None,
                                env=env, args=args, frames=play + 1100, play=(play, play + 560), shots_from=1200,
                                every=150, leave=True))
    return out


def mg_inputs(start, end):
    """one mix for every minigame: A taps (the Touchless cursor's tap, most games' action), the D-pad round its picks,
    the stick leaning each way with A held and let go (the slingshots, curling, Pinball's spring), R (the slides),
    the touch pointer (R2) dragged, and the Bounce/Trampoline games' A, B and stick"""
    args = []
    f = start
    # (no B: a game that ends by itself goes back to the select, where B leaves for the title)
    seq = ['0x1', '0x10', '0x1', '0x80', '0x1', '0x20', '0x1', '0x40', '0x1', '0x100']
    i = 0
    while f < end:
        k = seq[i % len(seq)]
        args += ['--press', '%s@%d+6' % (k, f)]
        if i % 6 == 3:   # (A held while the stick pulls down then lets go: a fling)
            args += ['--press', '0x1@%d+40' % (f + 10), '--stick', '0,-4096@%d+30' % (f + 15)]
        if i % 6 == 5:   # (the pointer: R2 held while it moves)
            args += ['--press', '0x10000@%d+30' % (f + 10), '--pstick', '%d,%d@%d+30' % (600 if i % 12 == 5 else -600, 300, f + 10)]
        if i % 4 == 2:
            args += ['--stick', '%d,0@%d+40' % (4096 if i % 8 == 2 else -4096, f + 5)]
        f += 45
        i += 1
    return args


def mg_cases(cfg):
    out = []
    start, play_end = 900, 3900
    for row in range(cfg['minigames']['rows']):
        args = mg_inputs(start, play_end)
        # quit: the pause (Start), Quit (Down), A. (Once: back on the menu, more presses would start another game)
        args += ['--press', '0x8@%d+4' % MG_QUIT, '--press', '0x80@%d+4' % (MG_QUIT + 50), '--press', '0x1@%d+4' % (MG_QUIT + 100)]
        # then Down twice: on the select the cursor's halo comes up on a picture (it hides while the pointer leads)
        args += ['--press', '0x80@4250+4', '--press', '0x40@4300+4']
        out.append(dict(name='mg-%02d' % row, title='minigame row %d' % row, group='minigames', kind='mg', players=1,
                        sub=None, probe=False, replay=None, save=None,
                        env={'SM64DS_SCENE': '5@300', 'SM64DS_MG': '%d@500' % row, 'SM64DS_MG_CURSOR_LOG': '1',
                             'SM64DS_MG_ROWS': '1'},
                        args=['--set', 'touchless=1'] + args, frames=4400, play=(start, play_end), shots_from=600,
                        every=300, leave=True))
    return out


BOOT_ARGS = ['--press', '1@2950+3', '--press', '1@3000+3', '--press', '1@3100+3', '--press', '1@3200+3', '--press', '1@3290+3']
# (a course's arrival sign -- Bob-omb Battlefield's "talk to the Bob-omb Buddy" -- holds the world still until A
#  closes it: three presses, then an assisted case acts from 3500; where there is no sign they are jumps)
SIGN_ARGS = ['--press', '0x1@3330+6', '--press', '0x1@3380+6', '--press', '0x1@3430+6']
ASSETS = 'sweep-assets'   # (the runner cache's folder for the files the json's "assets" names)


def course_route(cfg, sub, go=2750):
    """the env that takes a boot to sublevel sub: its star select (main courses, star 1) or a warp"""
    if sub in {c['sub'] for c in cfg['adventure']['courses']}:
        return {'SM64DS_STARSEL': '%d@%d' % (sub, go), 'SM64DS_STARS': 'all:00'}
    return {'SM64DS_WARP': '%d@%d' % (sub, go)}


def place_name(cfg, sub):
    a = cfg['adventure']
    for c in a['courses'] + a['inner'] + a['secret'] + a['castle']:
        if c['sub'] == sub:
            return c['name']
    return 'sublevel %d' % sub


def adv_case(cfg, name, title, group, n, sub, env, args, frames, play, expect=(), still=False, every=60, shots_from=3300,
             replay=None, save=None):
    a = cfg['adventure']
    e = {'SM64DS_COOP_TRACE': '1'}
    if n > 1:
        e['SM64DS_COOP'] = str(n)
    e.update(env)
    return dict(name=name, title=title, group=group, kind=group, players=n, sub=sub, probe=False,
                replay=replay or a['boot']['replay'], save=save or a['boot']['save'], env=e,
                args=(BOOT_ARGS + SIGN_ARGS if replay is None else []) + args, frames=frames, play=play, shots_from=shots_from,
                every=every, leave=False, expect=list(expect), still=still)


def assisted_cases(cfg):
    """the game state does the hard part: a star put on player one (SM64DS_SPAWN: actor 178, param 1 -- star 1, kind 0, idle), the
    cannons opened (SM64DS_FLAGS' third word) and a player put on Bob-omb Battlefield's cannon lid (SM64DS_GOTO actor
    14), the co-op start board answered (SM64DS_COOP_ASK), a player's lives run out (SM64DS_COOP_LIVES + _DROP)"""
    s = cfg['assisted']
    out = []
    presses = sum((['--press', '0x1@%d+6' % f] for f in range(3700, 4900, 100)), [])   # (the star's messages, the save)
    stars = [(c['sub'], n) for c in cfg['adventure']['courses'] for n in s['star_players']]
    stars += [(x['sub'], x['players']) for x in s['star_extra']]
    for sub, n in stars:
        expect = [('castle_after', 3520, 'back at the castle after the star')]
        if n > 1:
            expect.append(('log', r'the star got by player', 'the star counted for the team (co-op trace)'))
        env = course_route(cfg, sub)
        env['SM64DS_SPAWN'] = '178,1,0,0,0@3520'   # (param: star 1, kind 0 -- an idle star; bits 4-7 are the kind, 0x40 = 4 launches)
        out.append(adv_case(cfg, 'ast-star-%s-%dp' % (slug(place_name(cfg, sub)), n),
                            '%s: a star put on player one, collected, %dP (assisted)' % (place_name(cfg, sub), n),
                            'assisted', n, sub, env, presses, 5300, (3460, 3520), expect, still=True))
    sub = s['cannon_sub']
    for n in (1, 2):
        env = course_route(cfg, sub)
        # (on the cannon itself, actor 207 #0 -- variant 2, sunk in its hole: touching it climbs the player in; it
        #  rises, turns and tilts, and the scope is up by ~3780). Mission 2: in mission 1 Bob-omb Battlefield stands a
        #  water-bomb turret (207, variant 0) in the cannon's hole, so no one can get in there (its collision pushes a
        #  player off), and a cannon entered past it by goto rises into the turret: the scope cut by its barrel. From
        #  mission 2 on the turret is gone, the Buddy opens the cannon and the scope is round (checked,
        #  DSPorts/sweep/cannon-scope-check)
        if 'SM64DS_STARS' in env:
            env['SM64DS_STARS'] = 'all:02'
        env.update(SM64DS_FLAGS='0|0|ffffffff', SM64DS_GOTO='207,0@3500')
        args = ['--stick', '0,4096@3820+40', '--press', '0x1@3900+6']   # (aim up, fire)
        expect = [('far', 3890, 4300, 1500, 'player one flew out of the cannon')]
        frames = 4400
        if n == 2:   # (then player 2 takes the same cannon: the camera's flight for their part)
            env['SM64DS_GOTO'] += ';p1:207,0@4300'
            env.update(SM64DS_LOCAL_STICK='1:0,4096,0@4620+40', SM64DS_LOCAL_PRESS='1:0x1@4700+6', SM64DS_ACTOR_DUMP='4950')
            expect.append(('dump_far', 191, 1, 4300, 1500, 'player 2 flew out of the cannon'))
            frames = 5100
        out.append(adv_case(cfg, 'ast-cannon-%s-%dp' % (slug(place_name(cfg, sub)), n),
                            '%s mission 2: into the cannon, aim, fire, land, %dP (assisted)' % (place_name(cfg, sub), n),
                            'assisted', n, sub, env, args, frames, (3460, 3890), expect, still=True, every=30, shots_from=3460))
    for n in s['hall_players']:   # (the co-op start: two or more controllers at the file's start -> the VS hall's board)
        env = {'SM64DS_COOP_UNLOCK': '1', 'SM64DS_PAD_GLYPHS': 'keys',
               'SM64DS_COOP_ASK': '%d:%s@1400' % (n, ','.join(str(i) for i in range(n)))}
        expect = [('log', r'the file starts in the hall', 'the file starting in the hall'),
                  ('log', r'start answered: %d players' % n, 'the board answered for %d' % n),
                  ('log', r'from the hall, the file starts', 'the hall handing over to the file'),
                  ('players_after', 2600, n, 'every player seated after the hall')]
        c = adv_case(cfg, 'ast-hall-%dp' % n, 'Co-op start: the hall, its board and 3D figures, %dP (assisted)' % n,
                     'assisted', 1, None, env, sum((['--stick', '%d,0@%d+60' % (x, f)] for x, f in ((4096, 2800), (-4096, 2900))), []),
                     3300, (2600, 3200), expect, still=True, every=100, shots_from=900,
                     replay='assets/hall_c2.inputs', save='assets/hall_start.sav')
        c['players'] = n
        c['env'].pop('SM64DS_COOP', None)
        out.append(c)
    # Co-op with controllers (SM64DS_TEST_PADS: scripted controllers through the same routing as real ones -- replays and
    # the per-player switches go around it): a player's save and session (7 plates on Bob-omb Battlefield, stars 1-4
    # and 6-7), two controllers at the file's start so the board asks, Two picked and both locked in on the pads; player 2
    # walks away (the moving line on), then takes the team into Bob-omb Battlefield -- the star select theirs: their pad
    # moves the cursor to 7 and picks it; then each pad walks its own player. (the 3D stars drawn a
    # slot and a half left of their numbers -- the moving line's slide left on outside play -- and neither pad moving a
    # player afterwards.) The 7-plate select is shot for the eye: every star under its number
    pads = ('0:right@2280+3;0:b@2310+3;0:b@2400+3;1:b@2400+3;0:b@2460+3;1:b@2460+3;'   # (Two, both locked in -- b: the DS's A)
            '1:lx=-1@2700+260;'                                                         # (player 2 away: two parts)
            '1:right@3120+3;1:right@3160+3;1:b@3220+3;'                                 # (their select: 5 -> 6 -> 7, picked)
            '0:ly=1@3700+150;1:ly=1@3900+150;0:lx=1@4100+100;1:lx=-1@4100+100')         # (each pad its own player)
    env = {'SM64DS_TEST_PADS': '2', 'SM64DS_TEST_PAD_INPUT': pads, 'SM64DS_STARSEL': '6@2980', 'SM64DS_STARSEL_BY': '2',
           'SM64DS_ACTOR_DUMP': '3650,4250'}
    expect = [('log', r'co-op: the adventure for 2', 'the board answered Two on the pads'),
              ('log', r'one player\'s 1 by player 2 -> controller of player 2', "the star select player 2's, on their controller"),
              ('log', r'coop line: .* held off', "the moving line's slide kept off the star select"),
              ('dump_moved', 191, 0, 3650, 4250, 300, "player 1's pad moving player 1"),
              ('dump_moved', 191, 1, 3650, 4250, 300, "player 2's pad moving player 2")]
    c = adv_case(cfg, 'ast-pads-starsel-2p', "Co-op on two controllers: player 2's star select (7 plates), then each pad its player (assisted)",
                 'assisted', 1, 6, env, [], 4300, (3500, 4250), expect, still=True, every=30, shots_from=2900,   # (play from 3500: the select's white fade before it)
                 replay='assets/user_2026-12-14_starsel_coop.inputs', save='assets/user_2026-12-14_starsel_coop.sav')
    c['players'] = 2
    c['env'].pop('SM64DS_COOP', None)
    out.append(c)
    # On two controllers: a recording to inside the castle (cut at 3600), then player 1
    # put before Bob-omb Battlefield's painting with player 2 left in the lobby (two parts), jumps in on pad 0 -- the
    # camera held level as he goes in (it went on down: the painting's crossing kept per player, split screen running
    # it once a part) -- picks star 7 on their own select, and in the course each pad moves its own player (his pads
    # went dead there; not reproduced -- the first landing's rumble, both pads at once, is the moment)
    pads = ('0:right@2200+3;0:b@2230+3;0:b@2300+3;1:b@2355+3;0:ly=1@3730+50;0:b@3752+3;'
            '0:right@4300+3;0:right@4340+3;0:b@4400+3;0:lx=1@5450+200;1:lx=-1@5750+200')
    # (SM64DS_COOP_ONE_VIEW=1 + SM64DS_COOP_SPOTS=0: the recording's walk to the castle door was made with player 2
    #  beside player 1 and only player 1's camera waking actors. With player 2's camera counting, the butterflies and
    #  flags player 2 sees fly and draw on the random numbers, Mip runs another way and bumps player 1 at step 3223; with
    #  player 2 on the grounds' own start spot the walk misses the door too. Each alone breaks it: both kept as recorded)
    env = {'SM64DS_TEST_PADS': '2', 'SM64DS_TEST_PAD_INPUT': pads, 'SM64DS_GOTO': '307,-300,0@3720', 'SM64DS_PAINT_TRACE': '1',
           'SM64DS_RUMBLE_TRACE': '1', 'SM64DS_ACTOR_DUMP': '5400,5700,6000',
           'SM64DS_COOP_ONE_VIEW': '1', 'SM64DS_COOP_SPOTS': '0'}
    expect = [('log', r'co-op: 2 parts .* at step 37[2-5]\d', 'two parts as player 1 jumps in'),
              ('log', r"one player's 1 by player 1 -> controller of player 1", "the star select player 1's"),
              ('log', r'^paintcam 3780: in 1 ', "player 1's camera held going into the painting"),
              ('nolog', r'^paintcam 37[6-9]\d: in 1 at -9', "player 2's camera not held with player 1's"),
              ('log', r'^pos 4[5-9]\d\d: .* level 6 ', 'in Bob-omb Battlefield'),
              ('dump_moved', 191, 0, 5400, 5700, 300, "player 1's pad moving player 1 in the course"),
              ('dump_moved', 191, 1, 5700, 6000, 300, "player 2's pad moving player 2 in the course")]
    c = adv_case(cfg, 'ast-pads-painting-2p', "Co-op on two controllers: player 1 into Bob-omb Battlefield's painting, player 2 behind (assisted)",
                 'assisted', 1, 6, env, [], 6100, (5400, 6050), expect, still=True, every=10, shots_from=3700,
                 replay='assets/user_1214_castle_head.inputs', save='assets/user_2026-12-14_starsel_coop.sav')
    c['players'] = 2
    c['env'].pop('SM64DS_COOP', None)
    out.append(c)
    # The co-op start on two controllers: the board's Two, player 1 locks in, then player 2 -- the last lock-in shown (its
    # tag, the figure's hand up) for a beat before the team sets off up the carpet (they walked off
    # on the press itself, the last pick never drawn). Shots every 5 frames over the lock-ins, for the eye
    pads = '0:right@2280+3;0:b@2310+3;0:b@2400+3;1:b@2520+3'
    expect = [('log_num', r'co-op: the adventure for 2 .* at step (\d+)', 2560, 2600, "the team setting off a beat after the last lock-in (step 2520)")]
    c = adv_case(cfg, 'ast-hall-pads-2p', 'Co-op start on two controllers: the last lock-in shown before the walk (assisted)',
                 'assisted', 1, None, {'SM64DS_TEST_PADS': '2', 'SM64DS_TEST_PAD_INPUT': pads}, [], 3300, (3000, 3280), expect,
                 still=True, every=5, shots_from=2380,
                 replay='assets/user_2026-12-14_starsel_coop.inputs', save='assets/user_2026-12-14_starsel_coop.sav')
    c['players'] = 2
    c['env'].pop('SM64DS_COOP', None)
    out.append(c)
    for n in (2, 4):   # (the last player's lives run out: out until the next course, the others play on)
        k = n - 1
        env = course_route(cfg, 6)
        env.update(SM64DS_COOP_LIVES='%d@3500=0' % k, SM64DS_COOP_DROP='%d@3520' % k)   # (no lives, then out of the world)
        wargs, _ = walk_inputs(3600, 1, '0x1')
        expect = [('log', r'player %d knocked out.*their lives 0' % n, 'player %d knocked out with no lives' % n),
                  ('nolog', r"player %d's bubble popped" % n, 'player %d brought back' % n),
                  ('state', 1, '', 3600, 'player one playing on')]
        out.append(adv_case(cfg, 'ast-livesout-%dp' % n,
                            "Bob-omb Battlefield: player %d's lives run out, the team plays on, %dP (assisted)" % (n, n),
                            'assisted', n, 6, env, wargs, 4300, (3500, 4100), expect, every=100))
        out[-1]['check_players'] = False   # (the player out of lives is hidden: no states of theirs)
    return out


def replay_cases(cfg):
    out = []
    for r in cfg['replays']['cases']:
        frames = r.get('frames')
        if not frames:
            last = [ln.split()[0] for ln in open(os.path.join(WORK, cfg['assets'][r['inputs']]), errors='replace')
                    if ln[:1].isdigit()]
            frames = int(last[-1]) + 300
        out.append(dict(name='rep-' + r['name'], title=r['title'], group='replay', kind='replay', players=1, sub=None,
                        probe=False, replay='assets/' + r['inputs'], save='assets/' + r['save'], env={}, args=r.get('args', []),
                        frames=frames, play=(600, frames), shots_from=600, every=max(300, frames // 60 // 60 * 60), leave=False))
    return out


def fuzz_cases(cfg):
    """random keys for every player from a fixed seed: the stick's four ways, A (jump), B (attack), the camera"""
    import random
    f = cfg['fuzz']
    out = []
    for r in range(f['rounds']):
        rng = random.Random(f['seed'] * 1000 + r)
        sub = f['places'][r % len(f['places'])]
        n = 1 + r % 4
        start, end = 3400, 3400 + f['frames']
        args, stick, press = [], [], []
        for p in range(n):
            t = start + rng.randint(0, 20)
            while t < end - 10:
                d = rng.randint(10, 40)
                what = rng.choice(['up', 'down', 'left', 'right', 'A', 'B', 'cam', 'upA'])
                xy = {'up': (0, 4096), 'down': (0, -4096), 'left': (-4096, 0), 'right': (4096, 0), 'upA': (0, 4096)}.get(what)
                cam = rng.choice([-2500, 2500]) if what == 'cam' else 0
                key = {'A': '0x1', 'B': '0x2', 'upA': '0x1'}.get(what)
                if p == 0:
                    if xy:
                        args += ['--stick', '%d,%d@%d+%d' % (xy[0], xy[1], t, d)]
                    if key:
                        args += ['--press', '%s@%d+%d' % (key, t, min(d, 8))]
                    if cam:
                        args += ['--camera', '%d@%d+%d' % (cam, t, d)]
                else:
                    if xy or cam:
                        stick.append('%d:%d,%d,%d@%d+%d' % (p, (xy or (0, 0))[0], (xy or (0, 0))[1], cam, t, d))
                    if key:
                        press.append('%d:%s@%d+%d' % (p, key, t, min(d, 8)))
                t += d + rng.randint(0, 10)
        env = course_route(cfg, sub)
        if stick:
            env['SM64DS_LOCAL_STICK'] = ';'.join(stick)
        if press:
            env['SM64DS_LOCAL_PRESS'] = ';'.join(press)
        out.append(adv_case(cfg, 'fuzz-%02d-%s-%dp' % (r, slug(place_name(cfg, sub)), n),
                            'Fuzz round %d (seed %d): %s, %dP' % (r, f['seed'], place_name(cfg, sub), n),
                            'fuzz', n, sub, env, args, end, (start, end), every=200))
    return out


def coopgap_cases(cfg):
    """an enemy that sleeps off screen: the DS decides with one camera (player one's). A Goomba far from the start;
    whoever stands by it, does it wake and walk? 1P (control: player one by it), 2P with player one by it, 2P with
    player 2 by it while player one stays at the start (the gap). Each enemy's place every DS step: SM64DS_DIVERGE"""
    g = cfg['coopgap']
    out = []
    for name, n, who, want in (('nobody-1p', 1, None, False), ('p1near-1p', 1, '', True), ('p1near-2p', 2, '', True),
                               ('p2near-2p', 2, 'p1:', True), ('p2near-1cam-2p', 2, 'p1:', False)):
        env = course_route(cfg, g['sub'])
        env['SM64DS_SLEEP_TRACE'] = '1'
        if '1cam' in name:   # (the DS's own rule: player one's camera alone decides -- co-op before the fix)
            env['SM64DS_COOP_ONE_VIEW'] = '1'
        if who is not None:   # (nobody-1p: the control -- no one by it; does it sleep at all?)
            env['SM64DS_GOTO'] = '%s%d,400,%d@3500' % (who, g['enemy'], g['nth'])
        expect = [('enemy_moves', g['enemy'], g['nth'], 3520, 4160, want)]
        if 'p2near' in name:   # (what only player 2's camera sees: the iron ball rolling down the path by them -- the
            w = g['woken']     #  Goomba wakes by nearness either way, the ball by being seen)
            expect.append(('enemy_still' if '1cam' in name else 'enemy_moves', w['actor'], w['nth'], 3520, 4160, True))
        always = ['--set', 'coop_screen=1']   # (sharing a picture keeps player 2 in it, so the Goomba can be off player 2's own)
        c = adv_case(cfg, 'gap-%s' % name,
                     'Co-op gap: a %s by %s, %dP (does it wake?)' % (g['enemy_name'], {None: 'nobody', '': 'player one'}.get(who, 'player 2'), n),
                     'coopgap', n, g['sub'], env, always if 'p2near' in name else [], 4200, (3500, 4160), expect, still=True, every=150)
        c['diverge'] = True
        out.append(c)
    return out


def coopspots_cases(cfg):
    """co-op start spots: each place at 2-4 players, arriving as the route does (a course through its star select, the
    castle by warp); the trace says whether players 2-4 took the level's own spots or the spread beside player 1, and a
    fixed overview camera (SM64DS_CAM from arrival) shows where everyone stands. SM64DS_COOP_SPOTS=0 (--env) gives
    the old placement for a before / after"""
    g = cfg['coopspots']
    out = []
    for pl in g['places']:
        for n in g['players']:
            env = course_route(cfg, pl['sub'])
            if pl['cam']:
                env.update(SM64DS_CAM=pl['cam'], SM64DS_CAM_FROM='3300')
            k = n - 1
            out.append(adv_case(cfg, 'spots-%s-%dp' % (slug(place_name(cfg, pl['sub'])), n),
                                'Co-op start spots: %s, %dP' % (place_name(cfg, pl['sub']), n),
                                'coopspots', n, pl['sub'], env, [], 3700, (3400, 3650), [spot_want(pl, n)], still=True, every=50, shots_from=3300))
    # arriving (one picture from the start, never split coming in; everyone drops in with player 1):
    # the game's own camera, shots every 10 steps from the arrival (2998 by the star select)
    for pl in g['arrive']:
        for n in g['players']:
            env = course_route(cfg, pl['sub'])
            env['SM64DS_COOP_TRACE'] = '1'
            expect = [spot_want(pl, n), ('log', r'arrived: one picture', 'one picture on arrival'),
                      ('nolog', r'co-op: [234] parts .* at step (299\d|3[0-2]\d\d)\b', 'never split while arriving'),
                      ('arrive_seen', n, 'everyone apart, seen and clear of the HUD')]
            out.append(adv_case(cfg, 'arrive-%s-%dp' % (slug(place_name(cfg, pl['sub'])), n),
                                'Co-op arrival: %s, %dP' % (place_name(cfg, pl['sub']), n),
                                'coopspots', n, pl['sub'], env, [], 3300, (3100, 3280), expect, still=True, every=10, shots_from=2990))
    return out


def spot_want(pl, n):
    """player n placed by the entrance (on one of the level's spots or beside player 1 -- coop.cpp's plan decides, player
    by player; the arrive cases' arrival check judges how they are seen)"""
    return ('log', r'entrance \d+: player %d (at the level|beside player 1)' % n, 'player %d placed' % n)


def coopcheck_cases(cfg):
    """the co-op checklist's items 2-6, each shown by its trace,
    with the DS's rule beside it where a switch gives it: player 2 as Luigi calling out (voices: the DS loads one
    character's voice group, SM64DS_COOP_DS_VOICES), player 2 robbed by Tall, Tall Mountain's Ukiki (caps: the save's
    character, SM64DS_COOP_DS_CAPS), a power flower opening by player 2 away in their own picture (the camera it
    faces), player 2 alone in Bob-omb Battlefield's cannon (drawn in player 1's picture), player 2 a Yoshi making eggs
    (their spots in the Yoshi's colour, SM64DS_COOP_DS_EGGS). Player 2 acts by SM64DS_LOCAL_PRESS (DS keys)"""
    g = cfg['coopgap']
    far = 'p1:%d,400,%d@3500' % (g['enemy'], g['nth'])   # (player 2 away by the far Goomba: their own picture)
    acts = ';'.join('1:%x@%d+4' % (k, f) for i, f in enumerate(range(3560, 4100, 30)) for k in [(0x1, 0x2, 0x100)[i % 3]])
    out = []

    def turning(start, key):
        """player 2 turning round in eight steps (a short push of the stick each) and the key (DS keys: 0x1 punch / grab)
        after each: something beside them is faced and caught on one of the eight"""
        sticks, presses = [], []
        for i in range(8):
            f = start + 60 * i
            a = math.radians(45 * i)
            sticks.append('1:%d,%d,0@%d+6' % (round(4096 * math.sin(a)), round(4096 * math.cos(a)), f))
            presses.append('1:%x@%d+4' % (key, f + 14))
        return {'SM64DS_LOCAL_STICK': ';'.join(sticks), 'SM64DS_LOCAL_PRESS': ';'.join(presses)}

    def case(name, title, sub, env, want, frames=4200, every=100, args=()):
        e = course_route(cfg, sub)
        e.update(env)
        c = adv_case(cfg, 'chk-%s-2p' % name, 'Co-op checklist: %s, 2P' % title, 'coopcheck', 2, sub, e, list(args), frames,
                     (3500, frames - 40), want, still=True, every=every)
        out.append(c)

    for ds in (False, True):
        tag = '-ds' if ds else ''
        env = {'SM64DS_COOP_CHARS': '1', 'SM64DS_WAVEARC_TRACE': '1', 'SM64DS_SEQARC_TRACE': '1', 'SM64DS_LOCAL_PRESS': acts}
        # (player 2 stays by player 1 at the start: their voices inside the DS's hearing range of the camera -- far
        #  off, the range test drops them first, whoever's voice it is)
        if ds:
            env['SM64DS_COOP_DS_VOICES'] = '1'
        case('voice-luigi' + tag, "player 2 as Luigi calling out%s" % (' (the DS rule)' if ds else ''), g['sub'], env,
             [('log', r'wavearc \d+: (bank|wave archive) \d+ not loaded', "player 2's voice refused (the DS's one voice group)")] if ds else
             [('log', r'voice group 0x31 beside 0x30', "Luigi's voice group loaded beside Mario's"),
              ('nolog', r'wavearc \d+: (bank|wave archive) \d+ not loaded', 'no voice refused')])
        # (Tall, Tall Mountain's one Ukiki in mission 1, the cap thief (267 = 0x10b), by the path: player 2 dropped on him
        #  and punching / grabbing -- he takes the cap of the player holding him)
        env = {'SM64DS_COOP_CHARS': '1', 'SM64DS_CAP_TRACE': '1', 'SM64DS_GOTO': 'p1:267,0@3500', 'SM64DS_ACTOR_DUMP': '3600,3800,4000'}
        env.update(turning(3560, 0x1))
        if ds:
            env['SM64DS_COOP_DS_CAPS'] = '1'
        case('cap-ukiki' + tag, "Ukiki takes player 2's (Luigi's) cap%s" % (' (the DS rule)' if ds else ''), 22, env,
             [('log', r'cap \d+: lost for player 1 \(character 0' if ds else r'cap \d+: lost for player 2 \(character 1',
               "the lost cap marked on %s" % ("Mario's (player 1's) save bit" if ds else "Luigi's (player 2's)"))], frames=4400)
        # (player 2 a Yoshi -- red, their VS colour -- standing on their start spot by player 1 (one shared picture: the
        #  egg in the shots), facing the spot's way (Bob-omb Battlefield's spot 1: yaw 0x4000, +x); a Goomba put just in
        #  front (SM64DS_SPAWN by player 2), the tongue catches it, R swallows it: the egg follows them. Three tries)
        tries = (3600, 3720, 3840)
        env = {'SM64DS_COOP_CHARS': '3', 'SM64DS_ACTOR_DUMP': '3700,3820,3940',
               'SM64DS_CAM': '-7300,500,6300,-6700,0,5700,45', 'SM64DS_CAM_FROM': '3590',   # (a fixed camera on player 2's spot)
               'SM64DS_SPAWN': ';'.join('p1:200,ffff,150,0,0@%d' % (f - 10) for f in tries),
               'SM64DS_LOCAL_PRESS': ';'.join('1:1@%d+4;1:100@%d+6' % (f, f + 34) for f in tries)}
        if ds:
            env['SM64DS_COOP_DS_EGGS'] = '1'
        case('egg-yoshi' + tag, "player 2 a red Yoshi's eggs%s" % (' (the DS rule)' if ds else ''), g['sub'], env,
             [('log', r"egg: player 2's, spots in colour %s" % ('0' if ds else '[1-7]'), "player 2's egg %s" % ('green' if ds else 'in their colour'))],
             every=10)   # (an egg lives half a second here: the next turn's tongue throws it)
    case('flower-p2', 'a power flower opening by player 2 away', g['sub'],
         {'SM64DS_GOTO': far, 'SM64DS_SPAWN': 'p1:306,0,0,0,150@3800'},
         [('log', r"prize towards player 2's camera", "the flower facing player 2's camera")],
         args=('--set', 'coop_screen=1'))   # (player 2's own camera: a shared one keeps both in view)
    # Co-op's music and messages: (a) music -- player 1 (Mario) takes a power flower (the balloon's music), player 2
    # (Luigi) one 300 steps later (vanish's): the latest plays, and as one ends the other's still running comes back
    case('music-p2', "player 2's power-up after player 1's", g['sub'],
         {'SM64DS_COOP_CHARS': '1', 'SM64DS_SPAWN': 'p0:306,0,0,0,0@3600;p1:306,0,0,0,0@3900'},
         [('log', r'music 0x[0-9a-f]+ for player 1 ', "player 1's power-up music"),
          ('log', r'music 0x[0-9a-f]+ for player 2 \(the latest\)', "player 2's after it, the latest"),
          ('log', r"player 1's music ended, player 2's plays on|player 2's music ended: player 1's 0x[0-9a-f]+ again",
           "one ending, the other's still running plays")], frames=5600,
         args=sum((['--press', '1@%d+3' % f] for f in (3660, 3720, 3780, 3960, 4020, 4080)), []))   # (A: the first flower's how-to message, which pauses the game)
    # (b) shakes -- player 2 ground-pounds beside player 1 (both cameras in reach), then walks off ahead for 4 s and
    # pounds again (their own camera only; walked, not moved by SM64DS_GOTO: a split camera does not catch up with a
    # jump across the level)
    gp = '1:2@%d+4;1:100@%d+6;1:2@%d+4;1:100@%d+6' % (3600, 3614, 3920, 3934)
    case('groundpound-p2', 'player 2 ground-pounding near and far from player 1', g['sub'],
         {'SM64DS_LOCAL_PRESS': gp, 'SM64DS_LOCAL_STICK': '1:0,4096,0@3660+240'},
         [('log', r"coop 36\d\d: shake \(reach 1400\) \d+ from player 1's camera: shaken", "near: player 1's picture shakes"),
          ('log', r"coop 36\d\d: shake \(reach 1400\) \d+ from player 2's camera: shaken", "near: player 2's too"),
          ('log', r"coop 39\d\d: shake \(reach 1400\) \d+ from player 2's camera: shaken", "far: player 2's picture shakes"),
          ('log', r"coop 39\d\d: shake \(reach 1400\) \d+ from player 1's camera: too far", "far: player 1's does not")],
         frames=4100, every=20)
    # (c) the sleep zoom -- player 2 left idle dozes off while player 1 keeps moving: player 2's camera zooms, never
    # player 1's
    walk = sum((['--stick', '%d,0@%d+20' % (4096 if i % 2 else -4096, f)] for i, f in enumerate(range(3600, 7600, 240))), [])
    case('sleep-p2', 'player 2 dozing off while player 1 moves', g['sub'], {},
         [('log', r"player 2's camera: sleep zoom on", "player 2's camera zooms"),
          ('nolog', r"player 1's camera: sleep zoom on", "player 1's never")], frames=7700, every=300, args=walk)
    sub = cfg['assisted']['cannon_sub']
    env = {'SM64DS_FLAGS': '0|0|ffffffff', 'SM64DS_GOTO': 'p1:207,0@3500'}
    if sub in {c['sub'] for c in cfg['adventure']['courses']}:
        env['SM64DS_STARS'] = 'all:02'
    case('cannon-p2', "player 2 alone in the cannon", sub, env,
         [('log', r"player 2's cannon hidden in player 2's picture", "hidden in the rider's picture"),
          ('nolog', r"player 2's cannon hidden in player 1's picture", "never hidden in player 1's")], frames=4000)
    return out


def all_cases():
    cfg = json.load(open(CASES_JSON))
    return (adventure_cases(cfg) + vs_cases(cfg) + mg_cases(cfg) + assisted_cases(cfg) + replay_cases(cfg) + fuzz_cases(cfg) +
            coopgap_cases(cfg) + coopspots_cases(cfg) + coopcheck_cases(cfg))


# ---- the runner -----------------------------------------------------------------------------------
class Runner:
    def __init__(self, cache, binary, size, sets, upload, envs=None):
        self.cache = cache
        roms = sorted(f for f in os.listdir(os.path.join(cache, 'roms')) if f.lower().endswith('.nds'))
        if not roms:
            sys.exit('sweep: no ROM in the runner cache %s' % cache)
        self.rom = os.path.join(cache, 'roms', roms[0])
        self.replays = os.path.join(cache, 'test_replays')
        self.exe = subprocess.run(['/usr/bin/python3', '-I', os.path.join(cache, 'internal.py'), 'prepare', binary],
                                  capture_output=True, text=True, check=True).stdout.strip()
        if not os.path.isfile(self.exe) or self.exe.startswith('/Volumes/'):
            sys.exit('sweep: the runner did not give a local test app (%r)' % self.exe)
        self.size, self.sets, self.upload, self.envs = size, sets, upload, envs or {}
        self.scratch = tempfile.mkdtemp(prefix='sweep-', dir=cache)
        self.assets = os.path.join(cache, ASSETS)
        sync_assets(self.assets)
        self.live, self.stopping, self.stride = set(), False, 1   # (the games running now: stopped on a signal)

    def stop(self):
        self.stopping = True
        for p in list(self.live):
            try:
                p.kill()
            except OSError:
                pass

    def path_of(self, name):
        """a case's replay / save: 'assets/x' from the cache's sweep-assets, else the cache's test_replays"""
        if name.startswith('assets/'):
            return os.path.join(self.assets, name[7:])
        return os.path.join(self.replays, name)

    def close(self):
        shutil.rmtree(self.scratch, ignore_errors=True)
        app = self.exe.split('/Test.app/')[0]
        if app.startswith(self.cache) and app != self.cache:
            shutil.rmtree(app, ignore_errors=True)

    def run(self, case, out_dir):
        wait_for_user_game()
        w = os.path.join(self.scratch, case['name'])
        shutil.rmtree(w, ignore_errors=True)
        os.makedirs(w)
        env = {k: v for k, v in os.environ.items() if not k.startswith('SM64DS_')}
        env.update(SM64DS_ROM=self.rom, SM64DS_PACK_DIR=os.path.join(self.cache, 'textures'), SM64DS_ASSET_ROOT=self.cache,
                   SM64DS_VOICE_DIR='', SM64DS_PACK_TRACE='1', SM64DS_POS_TRACE='30', SM64DS_STATE_TRACE='1',
                   SM64DS_RECORD=os.path.join(w, 'record.inputs'), SM64DS_SHOT_FROM=str(case['shots_from']),
                   SM64DS_STEP_TIME=str(case['play'][0]))
        if self.upload:
            env['SM64DS_UPLOAD_EVERY'] = str(case['play'][0])
            if self.stride > 1 and case['group'] != 'minigames':   # (the minigames' pointer reads the last upload)
                env['SM64DS_UPLOAD_STRIDE'] = str(self.stride)
        save = os.path.join(w, 'run.sav')   # (a fresh copy each run: the game writes into it)
        if case['save']:
            shutil.copyfile(self.path_of(case['save']), save)
        if case.get('diverge'):
            env['SM64DS_DIVERGE'] = os.path.join(w, 'diverge.log')
        env['SM64DS_SAVE'] = save
        env.update(case['env'])
        env.update(self.envs)
        args = [self.exe]
        args += ['--set', 'coop_screen=0', '--set', 'coop_split2=1', '--set', 'vs_split2=1', '--set', 'touchless=0']   # (Touchless Auto, its old default; Shared when close, two players above and below, as the cases were made; the game's defaults are Always split, side by side; a case's own --set comes after and wins)
        if case['replay']:
            args += ['--replay', self.path_of(case['replay'])]
        args += case['args'] + ['--frames', str(case['frames']), '--size', self.size, '--audio', '0',
                                '--shot', os.path.join(w, 'shot.png'), '--shot-every', str(case['every'])]
        for kv in self.sets:
            args += ['--set', kv]
        t0 = time.time()
        with game_slots.slot(), open(os.path.join(w, 'log.txt'), 'w') as log:
            if self.stopping:
                raise SystemExit('stopped')
            t0 = time.time()   # (the game's own time: not the wait for a slot)
            p = subprocess.Popen(args, env=env, stdout=log, stderr=subprocess.STDOUT, cwd=w)
            self.live.add(p)
            try:
                code = p.wait(timeout=max(600, case['frames'] * 0.06))   # (a long replay: ~0.06 s a frame at worst)
            except subprocess.TimeoutExpired:
                p.kill(); p.wait()
                code = 'timeout'
            finally:
                self.live.discard(p)
        res = judge(case, w, code)
        res['seconds'] = round(time.time() - t0, 1)
        res['command'] = ' '.join(['%s=%s' % (k, v) for k, v in sorted(case['env'].items())] +
                                  (['SM64DS_SAVE=<fresh copy of %s>' % case['save']] if case['save'] else []) +
                                  ['sm64ds'] + [os.path.basename(a) if a.startswith(self.scratch) or a.startswith(self.replays) or a.startswith(self.assets)
                                                else a for a in args[1:]])
        keep(case, w, os.path.join(out_dir, 'cases', case['name']), res)
        shutil.rmtree(w, ignore_errors=True)
        return res


def sync_assets(dest):
    """copy the json's "assets" (paths under DSPorts) into the runner cache when new or changed: replays and saves are
    read from the internal disk, like everything else a run uses"""
    os.makedirs(dest, exist_ok=True)
    for name, rel in json.load(open(CASES_JSON)).get('assets', {}).items():
        if name.startswith('_'):
            continue
        src, dst = os.path.join(WORK, rel), os.path.join(dest, name)
        if not os.path.isfile(src):
            print('sweep: asset %s missing (%s)' % (name, src), flush=True)
            continue
        if not os.path.isfile(dst) or os.path.getsize(dst) != os.path.getsize(src) or G.sha256(dst) != G.sha256(src):
            shutil.copyfile(src, dst)


def wait_for_user_game():
    """the player's own game open (an sm64ds not started from the runner cache): wait, never test beside it"""
    while True:
        p = subprocess.run(['pgrep', '-fl', 'sm64ds'], capture_output=True, text=True).stdout
        users = [ln for ln in p.splitlines() if '/MacOS/sm64ds' in ln and 'SM64DS-Batch' not in ln]
        if not users:
            return
        print('sweep: the game is open (%s) -- waiting' % users[0].split()[0], flush=True)
        time.sleep(60)


def others_running():
    """another session's test games running beside this run (not ours, not started under SM64DS_GAME_FAMILY)"""
    return game_slots.foreign_games()


# ---- the shared GPU lock (DSPorts/sweep/GPU_RULES.md) ---------------------------------------------
GPU_LOCK = '/tmp/sm64ds-gpu.lock'
GPU_NEXT = '/tmp/sm64ds-gpu.next'
GPU_LOG = os.path.join(WORK, 'sweep', 'GPU_RUNS.log')
GPU_QUIET = 25   # (the rules: no sm64ds for 20 s before taking the lock, 25 s between one's own runs)


def any_game_running():
    """any sm64ds at all (the player's or a test run): pgrep -x by name, and /MacOS/sm64ds for test apps"""
    if subprocess.run(['pgrep', '-x', 'sm64ds'], capture_output=True).returncode == 0:
        return True
    p = subprocess.run(['pgrep', '-fl', 'MacOS/sm64ds'], capture_output=True, text=True).stdout
    return any('/MacOS/sm64ds' in ln for ln in p.splitlines())


def gpu_lock_take(who):
    """wait for the GPU turn, then mkdir the lock; returns the time it was taken"""
    said, quiet_since, beat = None, None, 0.0
    def say(why):
        nonlocal said, beat
        if why != said or time.time() - beat > 60:
            print('sweep: GPU lock: %s' % why, flush=True)
            said, beat = why, time.time()
    while True:
        wait_for_user_game()
        try:
            nxt = open(GPU_NEXT).read().strip()
        except OSError:
            nxt = ''
        mine = bool(nxt) and who.lower() in (nxt.lower(), *nxt.lower().split())
        if nxt and not mine:
            say('the next turn is %r (%s) -- waiting until it is gone (give --who %s if that is you)' % (nxt, GPU_NEXT, nxt))
            quiet_since = None; time.sleep(5); continue
        if not mine:   # (the turn holder takes the lock as soon as it is free; everyone else waits for quiet)
            if any_game_running():
                say('a game is running -- waiting for %d s with none' % GPU_QUIET)
                quiet_since = None; time.sleep(2); continue
            quiet_since = quiet_since or time.time()
            if time.time() - quiet_since < GPU_QUIET:
                time.sleep(1); continue
        try:
            os.mkdir(GPU_LOCK)
            print('sweep: GPU lock taken (%s)' % GPU_LOCK, flush=True)
            return time.time()
        except FileExistsError:
            try:
                age = ' for %d s' % (time.time() - os.stat(GPU_LOCK).st_mtime)
            except OSError:
                age = ''
            say('%s is held%s -- waiting' % (GPU_LOCK, age))
            quiet_since = None; time.sleep(5)


def gpu_lock_give(t0, label, binary):
    """rmdir the lock (ours) and log the run: start, end, what, binary"""
    try:
        os.rmdir(GPU_LOCK)
        print('sweep: GPU lock given back', flush=True)
    except OSError as e:
        print('sweep: GPU lock: could not remove %s (%s)' % (GPU_LOCK, e), flush=True)
    try:
        with open(GPU_LOG, 'a') as f:
            f.write('%s\t%s\t%s\t%s\n' % (time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(t0)),
                                         time.strftime('%Y-%m-%d %H:%M:%S'), label, binary))
    except OSError as e:
        print('sweep: could not log the run in %s (%s)' % (GPU_LOG, e), flush=True)


# ---- judging a run -------------------------------------------------------------------------------
POS = re.compile(r'^pos (\d+): (-?\d+) (-?\d+) (-?\d+) level (\d+) area')
POS_W = re.compile(r'^pos (\d+): -?\d+ -?\d+ -?\d+ air \d water (\d)')
STATE = re.compile(r'^battle (\d+): player (\d) state (\w+)')
PAUSED = re.compile(r'^pos (\d+): .* level \d+ .* paused (\d+)')
KNOCKED_OUT = ('Dead', 'BurnLava', 'Fall')   # player one's last state before the quit: a co-op bubble if it never came back
STEP = re.compile(r'^step (\d+): game ([\d.]+) ms, upload ([\d.]+) ms')
MGCUR = re.compile(r'^MGCUR (\d+) halo (\d) at (\d+),(\d+) id (-?\d+) ptr (-?\d+),(-?\d+) pm \d end (\d)')
MG_QUIT = 4000   # the minigames' pause quit: Start, Down, A
MG_ROW = re.compile(r'^mg row (\d+): scene (0x[0-9a-f]+) (\S+)')
MENU_PICKS = {(0x58 + c * 0x30, 0x3c + r * 0x48) for c in range(3) for r in range(2)} | {(0x78 + c * 0x30, 0x5c) for c in range(3)}


POS_ANY = re.compile(r'^pos (\d+): (-?\d+) (-?\d+) (-?\d+) ')
DUMP = re.compile(r'^actor (\d+) id (\d+) \S+ at (-?\d+) (-?\d+) (-?\d+) ')
GOTO_AT = re.compile(r'^goto \d+: actor \d+ #\d+ at (-?\d+) (-?\d+) (-?\d+)')


def dist(a, b):
    return sum((x - y) ** 2 for x, y in zip(a, b)) ** 0.5


def expect_checks(case, w, lines, pos, states, res, fails, notes):
    """an assisted / gap case's own expectations (case['expect']): what the game must show"""
    for e in case['expect']:
        kind, what = e[0], e[-1]
        if kind == 'castle_after':
            c = [p for p in pos if p[0] > e[1] and p[2] in CASTLE]
            res['left_at'] = c[0][0] if c else None
            if not c:
                fails.append('not %s (level %s at the end)' % (what, pos[-1][2] if pos else None))
        elif kind == 'log':
            hit = [ln for ln in lines if re.search(e[1], ln)]
            if not hit:
                fails.append('no %s' % what)
        elif kind == 'nolog':
            hit = [ln for ln in lines if re.search(e[1], ln)]
            if hit:
                fails.append('%s (%s)' % (what, hit[0].strip()[:80]))
        elif kind == 'arrive_seen':   # (co-op arrival: coop.cpp's arrival check -- everyone apart, seen, clear of the HUD)
            rx = re.compile(r'arrival check: player (\d) at (-?\d+) (-?\d+), nearest player \d+ (\d+) apart, screen (\S+) (\S+), '
                            r'seen (\d+)%, covered (\d+)% \(by player (\d)\), under the HUD (\d+)%')
            got = {}
            for ln in lines:
                m = rx.search(ln)
                if m:
                    got[int(m.group(1))] = m
            res.setdefault('arrival', {})
            for pl in range(1, e[1] + 1):
                m = got.get(pl)
                if not m:
                    fails.append('no arrival check for player %d' % pl)
                    continue
                gap, seen, cov, by, hud = int(m.group(4)), int(m.group(7)), int(m.group(8)), int(m.group(9)), int(m.group(10))
                res['arrival'][pl] = dict(x=int(m.group(2)), z=int(m.group(3)), gap=gap, screen=[float(m.group(5)), float(m.group(6))], seen=seen, covered=cov, by=by, hud=hud)
                if gap < 60:
                    fails.append('player %d %d from another (under 60)' % (pl, gap))
                if seen < 95:
                    fails.append('player %d only %d%% in the picture' % (pl, seen))
                if cov > 25:
                    fails.append('player %d %d%% covered by player %d' % (pl, cov, by))
                if hud > 10:
                    fails.append('player %d %d%% under the HUD' % (pl, hud))
        elif kind == 'far':
            pp = [(int(m.group(1)), (int(m.group(2)), int(m.group(3)), int(m.group(4)))) for m in map(POS_ANY.match, lines) if m]
            win = [q for q in pp if e[1] <= q[0] <= e[2]]
            far = max((dist(win[0][1], q[1]) for q in win), default=0)
            res['far'] = round(far)
            if far < e[3]:
                fails.append('not %s (player one went %d units, wanted %d)' % (what, far, e[3]))
        elif kind == 'dump_far':   # (an SM64DS_ACTOR_DUMP of actor e[1], its e[2]-th, against the first goto's place)
            d = [(int(m.group(3)), int(m.group(4)), int(m.group(5))) for m in map(DUMP.match, lines) if m and int(m.group(2)) == e[1]]
            g = [(int(m.group(1)), int(m.group(2)), int(m.group(3))) for m in map(GOTO_AT.match, lines) if m]
            if len(d) <= e[2] or not g:
                fails.append('no %s (no actor dump / goto)' % what)
            else:
                far = dist(d[e[2]], g[0])
                res['dump_far'] = round(far)
                if far < e[4]:
                    fails.append('not %s (%d units from the cannon, wanted %d)' % (what, far, e[4]))
        elif kind == 'dump_moved':   # (actor e[1]'s e[2]-th between the SM64DS_ACTOR_DUMPs at frames e[3] and e[4]: at least e[5] units)
            at = {}
            for m in map(DUMP.match, lines):
                if m and int(m.group(2)) == e[1]:
                    at.setdefault(int(m.group(1)), []).append((int(m.group(3)), int(m.group(4)), int(m.group(5))))
            a, b = at.get(e[3], []), at.get(e[4], [])
            if len(a) <= e[2] or len(b) <= e[2]:
                fails.append('no %s (no actor dumps at %d and %d)' % (what, e[3], e[4]))
            else:
                far = dist(a[e[2]], b[e[2]])
                res.setdefault('moved', {})[str(e[2])] = round(far)
                if far < e[5]:
                    fails.append('not %s (%d units, wanted %d)' % (what, far, e[5]))
        elif kind == 'log_num':   # (a log line's number -- the regex's group 1 -- between e[2] and e[3])
            hit = [int(m.group(1)) for m in (re.search(e[1], ln) for ln in lines) if m]
            if not hit:
                fails.append('no %s' % what)
            elif not e[2] <= hit[0] <= e[3]:
                fails.append('not %s (%d, wanted %d-%d)' % (what, hit[0], e[2], e[3]))
        elif kind == 'state':
            if not [s for s in states if s[1] == e[1] and s[0] > e[3] and s[2].startswith(e[2])]:
                fails.append('no %s (no state after %d)' % (what, e[3]))
        elif kind == 'enemy_moves':
            moved = enemy_moved(os.path.join(w, 'diverge.log'), e[1], e[2], e[3], e[4])
            res['enemy_moved'] = moved
            if moved is None:
                fails.append('no SM64DS_DIVERGE log to follow the enemy')
            elif e[5] and moved < 30:
                fails.append('the enemy never moved (%d units in %d frames): asleep' % (moved, e[4] - e[3]))
            else:
                notes.append('the enemy moved %d units%s' % (moved, '' if e[5] else ' (nobody near it)'))
        elif kind == 'enemy_still':   # (actor e[1]'s e[2]-th kept asleep: under 30 units between frames e[3] and e[4])
            moved = enemy_moved(os.path.join(w, 'diverge.log'), e[1], e[2], e[3], e[4])
            if moved is None:
                fails.append('no SM64DS_DIVERGE log to follow actor %d' % e[1])
            elif moved >= 30:
                fails.append('actor %d #%d moved %d units: awake' % (e[1], e[2], moved))
            else:
                notes.append('actor %d #%d still (%d units): asleep' % (e[1], e[2], moved))


def enemy_moved(path, actor, nth, f0, f1):
    """the nth actor with that id at the first DS step from frame f0, followed by nearness: how far it got from there"""
    import gzip
    if os.path.isfile(path):
        f = open(path, errors='replace')
    elif os.path.isfile(path + '.gz'):   # (a kept run's: rejudge)
        f = gzip.open(path + '.gz', 'rt', errors='replace')
    else:
        return None
    frame_of, steps = {}, {}
    for ln in f:
        q = ln.split()
        if not q or any(not t.lstrip('-').isdigit() for t in q[1:]):
            continue
        if q[0] == 'P' and len(q) > 11:
            frame_of[int(q[1])] = int(q[11])
        elif q[0] == 'A' and len(q) >= 6 and int(q[2]) == actor:
            steps.setdefault(int(q[1]), []).append((int(q[3]), int(q[4]), int(q[5])))
    seq = sorted((frame_of.get(st, -1), xs) for st, xs in steps.items())
    seq = [(f, xs) for f, xs in seq if f0 <= f <= f1]
    if not seq or len(seq[0][1]) <= nth:
        return None
    start = cur = seq[0][1][nth]
    far = 0
    for f, xs in seq[1:]:
        cur = min(xs, key=lambda x: dist(x, cur))
        far = max(far, dist(cur, start))
    return round(far)


def blank(path):
    if G.FFMPEG is None:
        return None
    w, h, px = G.decode(path, (160, 90))
    counts = {}
    for i in range(0, len(px), 3):
        k = px[i:i + 3]
        counts[k] = counts.get(k, 0) + 1
    top = max(counts.values()) / float(w * h)
    if max(px) < 24 or top > 0.90 or len(counts) < 32:
        return 'brightest %d, one colour %.0f%%, %d colours' % (max(px), top * 100, len(counts))
    return None


def judge(case, w, code):
    lines = open(os.path.join(w, 'log.txt'), errors='replace').read().splitlines()
    p0, p1 = case['play']
    fails, notes = [], []
    if code == 'timeout':   # (a hang: the log's last frame line says where it stopped)
        fr = [int(m.group(1)) for m in map(re.compile(r'^sm64ds: frame (\d+):').match, lines) if m]
        fails.append('hung: no frame after %s (killed at the time limit)' % (fr[-1] if fr else '?'))
    elif code != 0:
        fails.append('exit %s' % code)
    fatal = [ln for ln in lines if FATAL.search(ln)]
    if fatal:
        fails.append('fatal: %s' % fatal[0].strip()[:120])
    # frame time over the play window: the game's step + the upload (the live window's per-frame work)
    ms = [float(m.group(2)) + float(m.group(3)) for m in map(STEP.match, lines) if m and p0 <= int(m.group(1)) < p1]
    ms_pair = [ms[i] + ms[i + 1] for i in range(0, len(ms) - 1, 2)]   # (the DS steps every other frame: a pair = 1/30 s)
    mean = sum(ms) / len(ms) if ms else None
    worst = sorted(ms_pair)[int(len(ms_pair) * 0.95)] / 2 if ms_pair else None
    pos = [(int(m.group(1)), (int(m.group(2)), int(m.group(3)), int(m.group(4))), int(m.group(5)))
           for m in map(POS.match, lines) if m]
    states = [(int(m.group(1)), int(m.group(2)), m.group(3)) for m in map(STATE.match, lines) if m]
    in_play = [p for p in pos if p0 <= p[0] <= p1]
    levels_play = sorted({p[2] for p in in_play})
    res = dict(name=case['name'], title=case['title'], group=case['group'], players=case['players'], probe=case['probe'],
               ms_mean=round(mean, 2) if mean is not None else None, ms_p95=round(worst, 2) if worst is not None else None,
               levels=levels_play)
    if case['group'] in ('adventure', 'vs', 'assisted', 'fuzz', 'coopgap', 'coopspots', 'coopcheck'):
        if not in_play:
            fails.append('no player in play (no position trace %d-%d)' % (p0, p1))
        else:
            if case['sub'] is not None and case['sub'] not in levels_play:
                fails.append('level %s loaded, expected %d' % ('/'.join(map(str, levels_play)), case['sub']))
            moved = len({p[1] for p in in_play}) > 1
            if not moved and not case.get('still'):   # (an assisted case may hold player one still on purpose)
                fails.append('frozen or stuck: player one did not move %d-%d' % (p0, p1))
        seen = sorted({s[1] for s in states if p0 <= s[0] <= p1 + 100})
        res['players_seen'] = seen
        missing = [k for k in range(1, case['players'] + 1) if k not in seen] if case.get('check_players', not case.get('still')) else []
        def last_state(k, before):
            ks = [s[2] for s in states if s[1] == k and s[0] < before]
            return ks[-1] if ks else ''
        knocked = [k for k in missing if case['players'] > 1 and last_state(k, p0).startswith(KNOCKED_OUT + ('Hurt',))]
        if knocked:   # (knocked out before play: the co-op bubble floats, with no state of its own)
            notes.append('player%s %s knocked out before play (%s): in the co-op bubble' % (
                's' if len(knocked) > 1 else '', ','.join(map(str, knocked)), ', '.join(last_state(k, p0) for k in knocked)))
            missing = [k for k in missing if k not in knocked]
        wet = [int(m.group(2)) for m in map(POS_W.match, lines) if m and p0 <= int(m.group(1)) <= p1]
        if missing and wet and sum(wet) * 2 >= len(wet):   # (swimming: the state trace has no swim states)
            notes.append('player%s %s not seen in the state trace (in water: swim states are not traced)' %
                         ('s' if len(missing) > 1 else '', ','.join(map(str, missing))))
        elif missing:
            fails.append('player%s %s never changed state in play' % ('s' if len(missing) > 1 else '', ','.join(map(str, missing))))
        extra = [k for k in seen if k > case['players']]
        if extra:
            fails.append('unexpected player %s' % ','.join(map(str, extra)))
        if case['leave']:
            after = [p for p in pos if p[0] > p1 + 60]
            if case['group'] == 'adventure':
                castle = [p for p in after if p[2] in CASTLE]
                res['left_to'] = castle[0][2] if castle else None
                res['left_at'] = castle[0][0] if castle else None
                if not castle:
                    paused = [(int(m.group(1)), int(m.group(2))) for m in map(PAUSED.match, lines) if m and int(m.group(1)) > p1]
                    first = next((f for f, v in paused if v), None)
                    last1 = [s for s in states if s[1] == 1 and s[0] < p1 + 40]
                    last1 = last1[-1] if last1 else None
                    hurt = [s[0] for s in states if s[1] == 1 and s[2] == 'Hurt' and p1 - 120 <= s[0] <= p1 + 60]
                    if first is not None and all(v for f, v in paused if f >= first):
                        fails.append('stuck paused from %d to the end: Start never closed the plain PAUSE page%s' %
                                     (first, ' (player one hurt at %d)' % hurt[-1] if hurt else ''))
                    elif case['players'] > 1 and first is None and last1 and last1[2].startswith(KNOCKED_OUT):
                        res['blocked'] = True
                        notes.append('EXIT COURSE not possible: player one knocked out (%s at %d) and floating in the co-op '
                                     'bubble, which ignores Start' % (last1[2], last1[0]))
                    else:
                        fails.append('EXIT COURSE did not reach the castle (level %s at the end)' % (after[-1][2] if after else None))
            else:
                quit_ok = any('VS: quit from the pause' in ln for ln in lines) and any('split screen ended' in ln for ln in lines)
                res['left_to'] = 'title' if quit_ok else None
                if not quit_ok:
                    fails.append('Quit VS not done (no "quit from the pause" / "split screen ended")')
    elif case['group'] == 'replay':   # (a player's own session: it plays to its end)
        last = [int(m.group(1)) for m in map(re.compile(r'^sm64ds: (\d+) frames').match, lines) if m]
        res['reached'] = last[-1] if last else None
        if not last and code == 0:
            fails.append('did not play to its end (%d frames)' % case['frames'])
        res['levels'] = sorted({p[2] for p in pos})
    else:   # minigames
        cur = [(int(m.group(1)), int(m.group(2)), (int(m.group(3)), int(m.group(4))), (int(m.group(6)), int(m.group(7))), int(m.group(8)))
               for m in map(MGCUR.match, lines) if m]
        rows = {int(m.group(1)): '%s %s' % (m.group(2), m.group(3)) for m in map(MG_ROW.match, lines) if m}
        row = int(case['name'].split('-')[1])
        res['mg_scene'] = rows.get(row)
        if res['mg_scene']:
            res['title'] = 'minigame row %d (%s)' % (row, res['mg_scene'])
        play = [c for c in cur if p0 <= c[0] <= p1]
        res['reached_end'] = any(c[4] for c in cur if c[0] >= p0)
        if not play:
            fails.append('no minigame cursor trace in play')
        # back on the minigame menu: the cursor's halo on one of the select's pictures near the end
        back_at = [c[0] for c in cur if c[0] >= MG_QUIT + 100 and c[1] and c[2] in MENU_PICKS]
        back = bool(back_at)
        res['back_at'] = back_at[0] if back_at else None
        res['left_to'] = 'menu' if back else None
        before = [c for c in cur if c[0] < MG_QUIT]
        if not back and before and before[-1][4]:   # (the end page's Start opens Options: the pause's Quit can't run)
            notes.append('ended on its own before the quit (its end page up at %d): the scripted pause quit cannot leave '
                         'from there, so the way back was not tried' % MG_QUIT)
        elif not back:
            fails.append('not back on the minigame menu after quitting')
        if not res['reached_end']:
            notes.append('no end page reached in %d frames' % (p1 - p0))
    if case.get('expect'):
        expect_checks(case, w, lines, pos, states, res, fails, notes)
    # the pictures: play pictures not blank, and not all one picture (a frozen game)
    shots = sorted(f for f in os.listdir(w) if re.match(r'shot_f\d+\.png$', f))
    play_shots = [f for f in shots if p0 <= int(f[6:11]) <= p1]
    blanks, fades = [], []
    deaths = [s[0] for s in states if s[2].startswith('Dead')]   # (a fall into a pit or a knock-out: the DS's fade)
    flashes = []
    bl = [blank(os.path.join(w, f)) for f in play_shots]
    for i, (f, b) in enumerate(zip(play_shots, bl)):
        if b and any(d <= int(f[6:11]) <= d + 300 for d in deaths):
            fades.append(f)
        elif b and case['group'] in ('minigames', 'replay') and 0 < i < len(bl) - 1 and not bl[i - 1] and not bl[i + 1]:
            flashes.append(f)   # (one blank shot between good ones: a minigame's white or black change of screen)
        elif b:
            blanks.append('%s (%s)' % (f, b))
    if fades:
        notes.append('dark picture after a death (%s): the fade' % ', '.join(fades))
    if flashes:
        notes.append('one blank shot between good ones (%s): a change of screen' % ', '.join(flashes))
    if blanks:
        fails.append('blank picture: %s' % blanks[0] + (' (+%d more)' % (len(blanks) - 1) if len(blanks) > 1 else ''))
    if len(play_shots) >= 2:
        digests = {G.sha256(os.path.join(w, f)) for f in play_shots}
        if len(digests) == 1:
            fails.append('frozen picture: every play shot identical')
    if not play_shots:
        fails.append('no pictures in play')
    if mean is not None and mean > SLOW_MS:
        notes.append('slow: %.1f ms a frame' % mean)
    res['ok'] = not fails
    res['reason'] = '; '.join(fails)
    res['notes'] = '; '.join(notes)
    res['play_shots'] = play_shots
    res['exit'] = code
    return res


def keep(case, w, dest, res):
    """the log, and the pictures as JPEG (the PNGs are judged in the work folder): every play shot and the last"""
    shutil.rmtree(dest, ignore_errors=True)
    os.makedirs(dest)
    shutil.copyfile(os.path.join(w, 'log.txt'), os.path.join(dest, 'log.txt'))
    if os.path.isfile(os.path.join(w, 'diverge.log')):   # (the world every DS step: kept packed)
        import gzip
        with open(os.path.join(w, 'diverge.log'), 'rb') as a, gzip.open(os.path.join(dest, 'diverge.log.gz'), 'wb') as b:
            shutil.copyfileobj(a, b)
    keepers = [f for f in sorted(os.listdir(w)) if re.match(r'shot(_f\d+)?\.png$', f)]
    kept = []
    for f in keepers:
        j = f[:-4] + '.jpg'
        subprocess.run([G.FFMPEG or 'ffmpeg', '-loglevel', 'error', '-y', '-i', os.path.join(w, f), '-q:v', '4',
                        os.path.join(dest, j)], check=False)
        kept.append(j)
    mid = res['play_shots'][len(res['play_shots']) // 2] if res['play_shots'] else (keepers[-1] if keepers else None)
    res['shot'] = os.path.join('cases', case['name'], mid[:-4] + '.jpg') if mid else None
    res['shots'] = kept
    with open(os.path.join(dest, 'result.json'), 'w') as f:
        json.dump(res, f, indent=1)


def twice_report(out, cases):
    """each case's two runs, compared DS step by DS step (port/tools/diverge.py, no tolerance): the same input must
    give the same world"""
    import gzip
    lines = ['# The same case twice: the first DS step where the world parts', '',
             'port/tools/diverge.py with no tolerance (--pos 0.01 --actor 0.5) on SM64DS_DIVERGE logs (player one every '
             'DS step, every actor each step). "same" = every common step agrees.', '',
             '| case | result | first place they part |', '|---|---|---|']
    tmp = tempfile.mkdtemp(prefix='twice-')
    for c in cases:
        a, b = (os.path.join(out, 'cases', n, 'diverge.log.gz') for n in (c['name'], c['name'] + '~b'))
        if not (os.path.isfile(a) and os.path.isfile(b)):
            lines.append('| %s | no logs | |' % c['name'])
            continue
        pa, pb = os.path.join(tmp, 'a.log'), os.path.join(tmp, 'b.log')
        for src, dst in ((a, pa), (b, pb)):
            with gzip.open(src, 'rb') as x, open(dst, 'wb') as y:
                shutil.copyfileobj(x, y)
        r = subprocess.run([sys.executable, '-I', os.path.join(REPO, 'port/tools/diverge.py'), pa, pb, '--pos', '0.01',
                            '--actor', '0.5', '--max', '3'], capture_output=True, text=True)
        txt = r.stdout
        first = [ln for ln in txt.splitlines() if ln.startswith('player diverges')]
        acts = txt.split('actors apart', 1)[1].strip().splitlines()[1:4] if 'actors apart' in txt else []
        same = not first and not acts
        lines.append('| %s | %s | %s |' % (c['name'], 'same' if same else 'PART',
                                           '; '.join([first[0] if first else ''] + [' '.join(x.split()) for x in acts]).strip('; ')))
        with open(os.path.join(out, 'cases', c['name'], 'twice.txt'), 'w') as f:
            f.write(txt)
    shutil.rmtree(tmp, ignore_errors=True)
    open(os.path.join(out, 'twice.md'), 'w').write('\n'.join(lines) + '\n')


def rejudge(out, cases):
    """judge a run's kept logs again with this script's judge (after the judge changes); the picture checks need the
    PNGs, which only the work folder had, so their verdicts are carried over from the stored result"""
    pic = lambda t: [x for x in t.split('; ') if x and 'picture' in x]
    nopic = lambda t: [x for x in t.split('; ') if x and 'picture' not in x]
    for case in cases:
        d = os.path.join(out, 'cases', case['name'])
        p = os.path.join(d, 'result.json')
        if not os.path.isfile(p):
            continue
        old = json.load(open(p))
        new = judge(case, d, old.get('exit', 0))
        fails, notes = nopic(new['reason']) + pic(old['reason']), nopic(new['notes']) + pic(old['notes'])
        for k in ('left_to', 'left_at', 'blocked', 'players_seen', 'levels', 'reached_end', 'back_at'):
            if k in new:
                old[k] = new[k]
            else:
                old.pop(k, None) if k == 'blocked' else None
        old.update(ok=not fails, reason='; '.join(fails), notes='; '.join(notes))
        with open(p, 'w') as f:
            json.dump(old, f, indent=1)


# ---- the report ----------------------------------------------------------------------------------
DIGITS = ['111101101101111', '010110010010111', '111001111100111', '111001111001111', '101101111001001',
          '111100111001111', '111100111101111', '111001010010010', '111101111101111', '111101111001111']


def draw_number(img, W, x0, y0, n, scale=3, colour=b'\xff\xff\xff'):
    s = str(n)
    bw = (len(s) * 4 + 1) * scale
    for y in range(7 * scale):
        for x in range(bw):
            i = ((y0 + y) * W + x0 + x) * 3
            img[i:i + 3] = b'\x00\x00\x00'
    for k, ch in enumerate(s):
        bits = DIGITS[int(ch)]
        for r in range(5):
            for c in range(3):
                if bits[r * 3 + c] == '1':
                    for yy in range(scale):
                        for xx in range(scale):
                            i = ((y0 + scale + r * scale + yy) * W + x0 + scale + (k * 4 + c) * scale + xx) * 3
                            img[i:i + 3] = colour


def contact_sheet(out, results, path, cols=8, tw=240, th=135):
    rows = (len(results) + cols - 1) // cols
    W, H = cols * tw, rows * th
    img = bytearray(W * H * 3)
    for k, (num, r) in enumerate(results):
        x0, y0 = (k % cols) * tw, (k // cols) * th
        if r.get('shot') and G.FFMPEG:
            try:
                _, _, px = G.decode(os.path.join(out, r['shot']), (tw - 4, th - 4))
                for y in range(th - 4):
                    i = ((y0 + 2 + y) * W + x0 + 2) * 3
                    img[i:i + (tw - 4) * 3] = px[y * (tw - 4) * 3:(y + 1) * (tw - 4) * 3]
            except subprocess.CalledProcessError:
                pass
        if not r['ok']:   # a red frame round a failed case
            for y in range(th):
                for x in range(tw):
                    if x < 2 or y < 2 or x >= tw - 2 or y >= th - 2:
                        i = ((y0 + y) * W + x0 + x) * 3
                        img[i:i + 3] = b'\xff\x20\x20'
        draw_number(img, W, x0 + 4, y0 + 4, num, colour=b'\xff\xff\xff' if r['ok'] else b'\xff\x60\x60')
    G.write_png(path, W, H, bytes(img))


def report(out):
    results = []
    for name in sorted(os.listdir(os.path.join(out, 'cases'))):
        p = os.path.join(out, 'cases', name, 'result.json')
        if os.path.isfile(p):
            results.append(json.load(open(p)))
    order = {c['name']: i for i, c in enumerate(all_cases())}
    results.sort(key=lambda r: order.get(r['name'], 1 << 30))
    meta = json.load(open(os.path.join(out, 'run.json'))) if os.path.isfile(os.path.join(out, 'run.json')) else {}
    numbered = list(enumerate(results, 1))
    groups = {}
    for num, r in numbered:
        groups.setdefault(r['group'], []).append((num, r))
    md = ['# Gameplay sweep %s' % meta.get('when', ''), '',
          'Binary %s (sha256 %s), git %s. Size %s%s. Frame time = the game step + the 3D upload a frame%s, over the play '
          'window; p95 over 1/30 s pairs.' % (meta.get('binary', '?'), meta.get('binary_sha256', '?')[:12], meta.get('git', '?'),
                                              meta.get('size', '?'), ((', --set ' + ' '.join(meta['sets'])) if meta.get('sets') else '') +
                                              ((', --env ' + ' '.join('%s=%s' % kv for kv in sorted(meta['env'].items()))) if meta.get('env') else ''),
                                              '' if meta.get('upload', True) else ' (upload off: game only)'), '']
    if meta.get('games_cap') or meta.get('jobs', 1) > 1:   # (games side by side share the cores: a frame takes longer)
        md += ['Several games at once (%s): ms/frame and the "slow" notes are under that load, not a performance '
               'measure; time a case alone (--jobs 1, both GPU slots) for that.' % (
                   'cap %s' % meta['games_cap'].rsplit(':', 1)[-1] if meta.get('games_cap') else '--jobs %d' % meta['jobs']), '']
    for g, rs in groups.items():
        npass = sum(1 for _, r in rs if r['ok'])
        md.append('- **%s**: %d/%d passed (contact sheet `contact_%s.png`)' % (g, npass, len(rs), g))
    fails = [(n, r) for n, r in numbered if not r['ok']]
    md += ['', 'Repeat one case: `/usr/bin/python3 -I port/tests/sweep.py run --only \'^CASE$\' --out <a fresh folder>` (through '
           'the internal-disk runner, as here); `cases/CASE/result.json` has its full command line and `log.txt` its traces.']
    blocked = [(n, r) for n, r in numbered if r['ok'] and r.get('blocked')]
    if blocked:
        md += ['', '## Exit not possible (%d)' % len(blocked), '', 'Played without trouble, but player one was knocked '
               'out into the co-op bubble before the quit, and the bubble ignores Start (the design), so EXIT COURSE was not '
               'tried. Counted as passed.', '']
        md += ['- #%d `%s` %s: %s' % (n, r['name'], r['title'], r['notes']) for n, r in blocked]
    md += ['', '## Failures (%d)' % len(fails), '']
    for n, r in fails:
        md.append('- #%d `%s` %s: %s' % (n, r['name'], r['title'], r['reason']))
    slow = sorted([(r['ms_mean'], n, r) for n, r in numbered if r.get('ms_mean')], key=lambda t: -t[0])[:15]
    md += ['', '## Slowest (mean ms a frame)', ''] + ['- #%d `%s` %.2f ms (p95 %.2f)' % (n, r['name'], m, r['ms_p95'] or 0) for m, n, r in slow]
    for g, rs in groups.items():
        md += ['', '## %s' % g, '', '| # | case | result | reason / notes | shot | ms/frame (p95) |', '|---|---|---|---|---|---|']
        for n, r in rs:
            md.append('| %d | %s | %s | %s | %s | %s |' % (
                n, r['title'] + (' (probe)' if r.get('probe') else ''), 'pass' if r['ok'] else '**FAIL**',
                (r['reason'] + ('; ' if r['reason'] and r['notes'] else '') + r['notes']).replace('|', '/'),
                '[%s](%s)' % (os.path.basename(r['shot']), r['shot']) if r.get('shot') else '-',
                '%.2f (%.2f)' % (r['ms_mean'], r['ms_p95'] or 0) if r.get('ms_mean') is not None else '-'))
        contact_sheet(out, rs, os.path.join(out, 'contact_%s.png' % g))
    with open(os.path.join(out, 'report.md'), 'w') as f:
        f.write('\n'.join(md) + '\n')
    html = ['<!DOCTYPE html><meta charset="utf-8"><title>Gameplay sweep</title><style>body{font:13px -apple-system,sans-serif;'
            'background:#111;color:#ddd}div.c{display:inline-block;width:250px;margin:3px;vertical-align:top}'
            'img{width:240px;border:3px solid #333}.f img{border-color:#e33}.f{color:#f88}</style>',
            '<h1>Gameplay sweep %s</h1>' % meta.get('when', '')]
    for g, rs in groups.items():
        html.append('<h2>%s</h2>' % g)
        for n, r in rs:
            html.append('<div class="c%s"><a href="cases/%s/log.txt"><img src="%s"></a><br>#%d %s<br>%s %s</div>' % (
                '' if r['ok'] else ' f', r['name'], r.get('shot') or '', n, r['title'],
                'pass' if r['ok'] else 'FAIL: ' + r['reason'], ('%.1f ms' % r['ms_mean']) if r.get('ms_mean') else ''))
    with open(os.path.join(out, 'report.html'), 'w') as f:
        f.write('\n'.join(html))
    return results


# ---- command line --------------------------------------------------------------------------------
def usage_error(why):
    print('sweep: %s (python3 -I port/tests/sweep.py --help for the usage; nothing was run)' % why, file=sys.stderr)
    return 2


def main(argv):
    if not argv or any(a in ('-h', '--help') for a in argv) or argv[0] == 'help':
        print(__doc__)
        return 0
    cmd, rest = argv[0], argv[1:]
    if cmd not in ('run', 'list', 'report', 'rejudge'):
        return usage_error('unknown command %r' % cmd)
    opts = {'--only': '', '--jobs': '2', '--upload-stride': '1', '--bin': os.path.join(REPO, 'build/game/app/sm64ds'), '--out': '',
            '--size': '640x360', '--cache': os.environ.get('SM64DS_BATCH_CACHE', ''),
            '--who': os.environ.get('SM64DS_GPU_WHO', '')}
    sets, envs, pos, upload, again, twice = [], {}, [], True, False, False
    lock = os.environ.get('SM64DS_GPU_LOCK_HELD', '') not in ('1', 'yes', 'true')
    i = 0
    while i < len(rest):
        a = rest[i]
        if a == '--env':   # (an SM64DS_ switch for every case)
            if i + 1 >= len(rest) or '=' not in rest[i + 1]:
                return usage_error('--env needs SM64DS_X=v')
            k, v = rest[i + 1].split('=', 1); envs[k] = v; i += 2
        elif a in opts or a == '--set':
            if i + 1 >= len(rest) or rest[i + 1].startswith('--'):
                return usage_error('%s needs a value' % a)
            if a == '--set':
                sets.append(rest[i + 1])
            else:
                opts[a] = rest[i + 1]
            i += 2
        elif a == '--again':
            again = True; i += 1
        elif a == '--twice':
            twice = True; i += 1
        elif a == '--no-upload':
            upload = False; i += 1
        elif a == '--no-lock':
            lock = False; i += 1
        elif a.startswith('-'):
            return usage_error('unknown option %r' % a)
        else:
            pos.append(a); i += 1
    if cmd in ('report', 'rejudge'):
        if len(pos) != 1:
            return usage_error('%s takes one run folder' % cmd)
    elif pos:
        return usage_error('%s takes no arguments: %s' % (cmd, ' '.join(pos)))
    if not re.fullmatch(r'[1-9]\d*', opts['--jobs']):
        return usage_error('--jobs %r is not a number of games' % opts['--jobs'])
    if not re.fullmatch(r'[1-9]\d*', opts['--upload-stride']):
        return usage_error('--upload-stride %r is not a number of frames' % opts['--upload-stride'])
    if not re.fullmatch(r'\d+x\d+', opts['--size']):
        return usage_error('--size %r is not WxH' % opts['--size'])
    if opts['--only']:
        try:
            re.compile(opts['--only'])
        except re.error as e:
            return usage_error('--only %r: %s' % (opts['--only'], e))
    cases = all_cases()
    if opts['--only']:
        rx = re.compile(opts['--only'])
        cases = [c for c in cases if rx.search(c['name'])]
    if twice:   # (each case and its twin '<name>~b', both with the world logged every DS step)
        import copy
        cases = [dict(copy.deepcopy(c), diverge=True, **({'name': c['name'] + k} if k else {})) for c in cases
                 for k in ('', '~b')]
    if cmd == 'list':
        for c in cases:
            print('%-28s %s' % (c['name'], c['title']))
        print('%d cases' % len(cases))
        return 0
    if cmd == 'rejudge':
        rejudge(pos[0], cases)
        rs = report(pos[0])
        print('sweep: %d/%d passed -> %s' % (sum(r['ok'] for r in rs), len(rs), os.path.join(pos[0], 'report.md')))
        return 0
    if cmd == 'report':
        rs = report(pos[0])
        print('sweep: %d/%d passed -> %s' % (sum(r['ok'] for r in rs), len(rs), os.path.join(pos[0], 'report.md')))
        return 0
    if not cases:
        return usage_error('no case matches --only %r' % opts['--only'])
    out = opts['--out'] or os.path.join(WORK, 'sweep', time.strftime('run-%Y%m%d-%H%M%S'))
    if os.path.exists(os.path.join(out, 'run.json')) and not again:
        sys.exit('sweep: %s already holds a run (give a fresh --out, or --again to run cases there again)' % out)
    os.makedirs(os.path.join(out, 'cases'), exist_ok=True)
    cache = opts['--cache'] or subprocess.run(['/usr/bin/python3', '-I', SETUP], capture_output=True, text=True,
                                              check=True).stdout.strip()
    if not cache or cache.startswith('/Volumes/') or not os.path.isfile(os.path.join(cache, 'internal.py')):
        sys.exit('sweep: no internal-disk runner cache (%r)' % cache)
    binary = opts['--bin']
    if not os.path.isfile(binary):
        sys.exit('sweep: no binary at %s' % binary)
    if again:   # (the first run's details kept; the cases run again noted)
        meta = json.load(open(os.path.join(out, 'run.json')))
        meta.setdefault('again', []).append({'when': time.strftime('%Y-%m-%d %H:%M:%S'), 'only': opts['--only'],
                                             'cases': len(cases), 'binary_sha256': G.sha256(binary)})
        json.dump(meta, open(os.path.join(out, 'run.json'), 'w'), indent=1)
    else:
      with open(os.path.join(out, 'run.json'), 'w') as f:
        json.dump({'binary': os.path.abspath(binary), 'binary_sha256': G.sha256(binary), 'git': G.git_state(),
                   'when': time.strftime('%Y-%m-%d %H:%M:%S'), 'size': opts['--size'], 'sets': sets, 'env': envs, 'upload': upload,
                   'cases': len(cases), 'jobs': int(opts['--jobs']), 'upload_stride': int(opts['--upload-stride']), 'games_cap': os.environ.get(game_slots.ENV, '')}, f, indent=1)
    runner = Runner(cache, binary, opts['--size'], sets, upload, envs)
    runner.stride = int(opts['--upload-stride'])
    jobs = int(opts['--jobs'])
    who = opts['--who'] or 'sweep.py'
    label = 'sweep%s%s (%d cases, %d at a time) -> %s [%s]' % (' --only ' + opts['--only'] if opts['--only'] else '',
                                                             ' --twice' if twice else '', len(cases), jobs, out, who)
    import signal
    def on_signal(sig, frame):   # (Ctrl-C, SIGTERM, SIGHUP: stop the games, then the finally gives the lock back)
        runner.stop()
        raise SystemExit(128 + sig)
    for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, on_signal)
    taken = None
    try:
        if lock:
            taken = gpu_lock_take(who)
        else:
            print('sweep: GPU lock held by the caller (SM64DS_GPU_LOCK_HELD / --no-lock): not taken here', flush=True)
        return run_cases(runner, cases, jobs, out, twice)
    finally:
        runner.stop()
        runner.close()
        if taken is not None:
            gpu_lock_give(taken, label, os.path.abspath(binary))


def expected_seconds(c):
    """a case's rough length, for the order only (fitted to measured timings, one game at a time): the frames
    before play run fastest, the play window uploads the 3D every frame, each shot costs its picture"""
    p0 = min(c['play'][0], c['frames'])
    shots = max(0, (c['frames'] - c['shots_from']) // max(1, c['every']))
    return 2.0 + p0 / 450.0 + (c['frames'] - p0) * (0.0075 if c['group'] == 'minigames' else 0.0055) + shots * 0.05


def run_cases(runner, cases, jobs, out, twice):
    print('sweep: %d cases, %d at a time -> %s' % (len(cases), jobs, out), flush=True)
    done = [0]
    t0 = time.time()

    import threading
    gate = threading.Condition()
    active = [0]

    def one(c):
        with gate:   # (another session's test games running beside this run: half as many at a time)
            while active[0] >= (max(1, jobs // 2) if others_running() else jobs) and not runner.stopping:
                gate.wait(30)
            if runner.stopping:   # (stopped: the cases still queued are not started)
                raise SystemExit('stopped')
            active[0] += 1
        try:
            r = runner.run(c, out)
        finally:
            with gate:
                active[0] -= 1
                gate.notify_all()
        done[0] += 1
        print('  [%d/%d %4.0fs] %-28s %s%s' % (done[0], len(cases), time.time() - t0, c['name'], 'ok  ' if r['ok'] else 'FAIL',
                                              '' if r['ok'] else '  ' + r['reason']), flush=True)
        return r

    # the longest first (with several at a time, a long case started last is the run's tail); the report keeps the
    # matrix's order
    order = sorted(cases, key=lambda c: -expected_seconds(c))
    with ThreadPoolExecutor(max_workers=jobs) as ex:
        results = list(ex.map(one, order))
    rs = report(out)
    if twice:
        twice_report(out, [c for c in cases if not c['name'].endswith('~b')])
    n_ok = sum(r['ok'] for r in results)
    print('sweep: %d/%d passed -> %s' % (n_ok, len(results), os.path.join(out, 'report.md')))
    return 0 if n_ok == len(results) else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

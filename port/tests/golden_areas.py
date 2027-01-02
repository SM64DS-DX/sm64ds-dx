#!/usr/bin/env python3
"""Targeted golden suites for the runtime's areas (port/game/rt/), one per area that golden.py's
and golden_extra.py's cases don't reach well enough. Same commands and checks as golden.py (record / check /
compare / diff / list), plus each case's trace.txt: the lines its area's own trace switch prints (so a check also
shows the area's code ran, and ran the same), compared like the pictures and the audio.

  --suite text   the message box's running text: SM64DS_MSG has player one spoken to in Bob-omb Battlefield,
                 A pressed every 40 frames. msg2b (Yoshi's tongue advice: 5 lines, scrolled up a line at a time
                 as A pages on, 20 scrolls) under 'txt' (the DS look + hi-res sharp text and the pack: the host
                 redraws the glyphs from the records) and 'ds'; msg0 (the letter: 6 lines at once) under 'txt'.
                 Trace: SM64DS_TEXT_TRACE's textline / textscroll lines. (Not 'rt': with its render thread and
                 interpolated 60, a shot every 10 frames is not repeatable on the lit 3D models.)

  --suite rumble controller rumble and the impact effects (game_rumble / game_fx: the host's controllers and bursts),
                 traced by SM64DS_RUMBLE_TRACE / _FX_TRACE / _FLIGHT_TRACE, under 'fxs' (the DS look + hi-res, the
                 pack and Graphics -> impact effects: the host draws the bursts). pound: coins set to 5 (a coin
                 rumble), B then R in the air (a ground pound: its rumble and shockwave), plus the course entry's
                 landings; fxtest: SM64DS_FX_TEST pushes effect kinds 1-11 at player one, one every 10 frames (the
                 queue and the host's drawing of each); roll: golden_extra's Modern roll into the Goomba under
                 'fxm2' (a Hurt: its rumble and the hit count the 2D hit flash reads). Not covered: a star or key
                 collected (sm64ds_rumble_star / _got_key; SM64DS_SPAWN's star is not collected by walking into it)
                 and a coin actor's sparkle (sm64ds_fx).
  --suite mg     the minigames' own handling (rt/minigames.cpp): touchless (Touchless mode On: the D-pad's cursor
                 and A, mg_pad) through the minigame menu into a game (the ladder game) and on in it, and real taps
                 on the touch screen with Touchless Off (row 11's tile game, SM64DS_MG), both under 'txt' + the
                 setting; traced by SM64DS_MG_CURSOR_LOG (the cursor, halo and press, each frame).
  --suite vsmap  VS on an adventure map (rt/vs_course.cpp), split screen, two players: golden.py's vs route (2 pads,
                 the VS lobby, the course select) with SM64DS_VS_LEVEL loading an adventure map instead, player one
                 running a square and jumping from 1950. star13 (the cavern, Star Search: everyone put on its floor,
                 the cameras brought behind them), star6 (Bob-omb Battlefield), star7 (Whomp's Fortress: their walls),
                 battle3 (the courtyard in Battle mode, SM64DS_VS_MODE: the pit floor raised in its collision, lives,
                 the clock), under 'txt'. Traced by SM64DS_VS_STARS_TRACE / _FLOOR_TRACE / SM64DS_BATTLE_TRACE, the
                 wasm heap addresses in those lines masked (a moved function or variable may shift them; nothing
                 reads them). Not here: Battle on the cavern -- it traps at frame 1823 (Invalid call_indirect, a known
                 fault).
  --suite link   the multiplayer link's per-round packet extras and state check (sm64ds_link_ext_fill / _check,
                 state_check): the default one-game split screen runs its players through the link layer
                 (netlink_local), so golden.py's vs route reaches them. vs2 (2 players), player one running and
                 jumping from 1950, under 'txt'; traced by
                 SM64DS_LINK_TRACE (every 60th round and each handshake: keys, flags, each player's check). Not here:
                 LAN between two machines or processes (hidden in the game; its packets are the same code), and
                 three players: one of three identical vs3 runs froze the match at ~2400 (the clock stopped, no
                 more link rounds, one picture) -- not repeatable, so no reference.
  --suite audio  the sound's placement and the acoustics (the audio area: sound owners and positions, the space
                 sampled around the listener, footsteps by surface, the music players), traced by SM64DS_SNDPOS_TRACE /
                 _SOUND_OWNER_TRACE / _SPACE_TRACE / _STEP_TRACE / _MUSIC_TRACE, under 'aud' ('txt' + Quality sound,
                 native effects, reverb, ambient sound, headphones, spatial): golden.py's bob (the course), castle (the
                 grounds, the hall, rooms) and vs (two players: each one's sounds placed in their own picture). The
                 music lines' player handles (heap addresses) masked; the player's own address compared as one
                 relocation (music_player_same: bytes, one delta for every non-null player, a null player exact,
                 the rest equal; port/tests/golden_mask_test.py); the audio.wav compared as in every suite.
  --suite touchless  Touchless mode (one screen, the pad for the touch screen: touchless, hud): tlboot -- from the
                 start save, A every 50 frames from the title through the file select into the castle grounds, then
                 Start (the pause page), Down, A, Start: SM64DS_TITLE_TRACE / _MENU_TRACE / _HOLD_TRACE / _HUD_TRACE and
                 the pause page's lines; hbob -- golden.py's bob under Touchless with SM64DS_HUD_TRACE / _RADIO_TRACE.
                 Both under 'tlo' ('txt' + touchless 1).
  --suite native the native frame rates (native: the sub-steps between DS steps, DS-exact's redraws): golden.py's
                 bob under 'n60' / 'n120' ('txt' + framerate 2 / 3: native 60 / 120) and 'x120' (framerate 5:
                 DS-exact 120), traced by SM64DS_NATIVE_TRACE=3150,3300 (each update's cadence and sub-step).
  --suite nativex  the native paths the native suite leaves out: bob under 'x60' (framerate 4: DS-exact 60); bob
                 with the testing switches SM64DS_NATIVE_FIRST (a DS step's work on its first sub-step, 'n120'),
                 SM64DS_EXACT_REDRAW ('x120': every frozen sub-step drawn), SM64DS_NATIVE_EXACT (DS-exact forced, 'n60'),
                 SM64DS_NATIVE_TRY / _OFF (the converted set changed: 0x12 added; the camera, 0x22, 0x26 taken out, 'n60');
                 coop and vs (two players: each one's picture drawn by game_vs_view, native's held pass) under 'n60'.
                 Traced by SM64DS_NATIVE_TRACE (bob and coop 3150,3300; vs 1950,2100).
  --suite view   the game's view for the host (view: the clipper widened for 16:9, the draw distance, actors drawn
                 before they first behave): golden.py's bob and castle under 'vw0' ('txt' at 4:3, Draw distance 1x)
                 and 'vw3' ('txt' 16:9, 8x), traced by SM64DS_UNPLACED_LOG (each actor drawn before it behaves; none
                 does on these routes, so the trace is empty: the 4:3 and 16:9 pictures show the clipper's two views).
  --suite vsgroup  VS's own flow on the DS's Castle Grounds (vs_flow, vs_play, vs_colours, battle, split_cam's
                 rematch): match -- golden.py's vs route played to the end (the 30 clock, the Super Star, the results
                 hall), A from 7500: player one picks Continue for everyone and a second match starts (9600 frames);
                 battle -- the same in Battle mode (SM64DS_VS_MODE): starts, spots, lives, the players' states. Player
                 one runs and jumps from 1950, A (the tongue) every 100 frames from 3700 in Battle. Under 'txt',
                 traced by SM64DS_VS_STARS_TRACE / SM64DS_BATTLE_TRACE and the VS lines (colours, choices); heap
                 addresses masked.
  --suite camera the cameras and the controls around them (camera, controls, coop, split_cam, split_view): golden.py's
                 coop (two players on the bob route: the group, the shared screen, each one's camera) and bob, player
                 one running a square and jumping from 3320, under 'txt', traced by the camera's own switches (mode,
                 hold, free turn, clear, guard, drift, water, aim) and coop's (group, near, camera yaw, view, HUD
                 shift, dive); heap addresses masked.
  --suite hud    the HUD's OAM marks and VS with no radio (hud): hvs -- golden.py's vs with SM64DS_HUD_TRACE /
                 _RADIO_TRACE (the no-radio lobby's steps, the HUD's marks); hcoop -- coop's HUD per part; hradio -- vs
                 with SM64DS_RADIO=1 (the ROM's own radio steps: the no-radio host's early return). Under 'txt'.
  --suite tlpages  the pause by pad (touchless): tlq -- as tlboot to the castle's pause under 'tlo', then EXIT, the
                 exit/save prompt (Down, Up) and DON'T SAVE, its are-you-sure answered by a tap (menu_tap, the
                 touch-only pages' frame); tcm, topt -- golden.py's bob under 'txt' (Touchless's pause has CONTINUE and
                 EXIT alone), paused at 3400, CONTROLLER MODES or OPTIONS picked and driven (Up/Down, Left/Right, A,
                 B) and left. SM64DS_MENU_TRACE's pause lines show the pages' states (8, 0xa, 0xd-0x11).
  --suite vscol  VS's Yoshi colours (vs_colours): golden.py's vs with the host's colour page picked by script
                 (SM64DS_VS_CHOICE_DELAY 30, SM64DS_VS_COLOURS): vcol two players, pink and purple (4,6); vcol3 three,
                 orange, light blue and red (7,5,1); SM64DS_VS_PAL_DUMP's palettes as applied. Under 'txt'.
  --suite vsplay VS's own play (vs_play): arena -- golden.py's vs on Bowser's arena (SM64DS_VS_LEVEL 36: its Bob-ombs,
                 shells, rim, stars), the two players walking a square, jumping, A (the tongue) every 40 frames; tng6 --
                 the same on Bob-omb Battlefield (6: its VS mission stars); SM64DS_VS_STARS_TRACE and _TONGUE_TRACE,
                 pointers masked. Under 'txt'.
  --suite splitcam split screen as one game, a camera per player (split_cam): sc -- vsgroup's local match to its
                 results, the rematch taken (A); scq -- QUIT VS picked (B, then A): the rematch answer, the quit
                 confirm, the fade to the title; VS traces. Under 'txt'.
  --suite camstick the right stick on the camera (camera): cstick -- camera's bob route standing still, the right
                 stick turning right and left, tilting up and down and both from 3320 (--camera X,Y), under 'txt'.
  --suite splitview a picture per player (split_view): svf -- splitcam's local match, player 2 put under the course:
                 their fall circle closing in their own picture, then opening as they drop back in. Under 'txt'.
  --suite shape  a 16:10 window on Widescreen's Fill, one player (wide_shape): s16bob -- the title, the file select, the
                 castle grounds, Bob-omb Battlefield, its pause; s16vs -- VS practice paused. Under 'tl2'.
  --suite battle VS Battle (battle): bt -- vsgroup's battle route with battle's test switches: a cannon and a launcher
                 token, Bob-omb and Bullet Bill ammo, eggs with shells inside, player two hit for all its power three
                 times (knocked out, back in a bubble, out: the match over), X and A pressed through; battle, egg and
                 tint traces. Under 'txt'.

  python3 port/tests/golden_areas.py record --suite S --dir D [--only ...] [--jobs N] [--bin B]
"""
import difflib, hashlib, json, os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import golden as G  # noqa: E402


def msg_route(mid, presses_from=3480, gap=40, n=10):
    b = G.ROUTES['bob']
    p = []
    for k in range(n):
        p += ['--press', '1@%d+3' % (presses_from + k * gap)]
    return dict(b, env=dict(b['env'], SM64DS_MSG='%s@3400' % mid, SM64DS_TEXT_TRACE='1'), args=b['args'] + p,
                frames=presses_from + n * gap + 20, every=10, start=3400, blank_ok=[], trace=('textline', 'textscroll', 'msg '))


G.SETS['txt'] = dict(G.SETS['ds'], hires=1, texpack=1, sharp_text=1, filter2d=3, widescreen=1)

G.SETS['fxs'] = dict(G.SETS['ds'], hires=1, texpack=1, impact_fx=1, widescreen=1)
G.SETS['fxm2'] = dict(G.SETS['fxs'], movement=2)
_FXTR = dict(SM64DS_RUMBLE_TRACE='1', SM64DS_FX_TRACE='1', SM64DS_FLIGHT_TRACE='1')
_FXPRE = ('rumble ', 'fx ', 'flight ')


def fx_routes():
    b = G.ROUTES['bob']
    roll = ['--stick', '-4096,0@3420+150', '--stick', '400,4096@3570+300',
            '--press', '0x100@3560+140', '--press', '0x2@3566+3', '--press', '0x2@3586+3']   # (golden_extra's bobroll)
    return {
        'pound': dict(b, env=dict(b['env'], SM64DS_COINS='5@3480', **_FXTR),
                      args=b['args'] + ['--press', '2@3460+3', '--press', '0x100@3476+3'],
                      frames=3640, every=10, start=3440, blank_ok=[], trace=_FXPRE),
        'fxtest': dict(b, env=dict(b['env'], SM64DS_FX_TEST=';'.join('%d@%d' % (k, 3700 + 10 * k) for k in range(1, 12)), **_FXTR),
                       frames=3900, every=10, start=3700, blank_ok=[], trace=_FXPRE),
        'roll': dict(b, env=dict(b['env'], **_FXTR), args=b['args'] + roll,
                     frames=3760, every=10, start=3560, blank_ok=[], trace=_FXPRE),
    }


G.SETS['mgt'] = dict(G.SETS['txt'], touchless=1)
G.SETS['mgo'] = dict(G.SETS['txt'], touchless=2)


def mg_routes():
    def P(mask, f, d=3):
        return ['--press', '0x%x@%d+%d' % (mask, f, d)]
    pad = P(0x10, 700) + P(0x10, 760) + P(0x80, 820) + P(0x1, 900) + P(0x1, 1100) + P(0x1, 1300)
    for f in range(1500, 3000, 60):
        pad += P([0x10, 0x80, 0x20, 0x40][(f // 60) % 4], f) + P(0x1, f + 20)
    taps = P(0x1, 700) + P(0x1, 800)
    pts = [(64, 48), (192, 48), (128, 96), (64, 144), (192, 144), (128, 160)]
    for i, f in enumerate(range(900, 3000, 30)):
        taps += ['--tap', '%d,%d@%d+4' % (pts[i % 6] + (f,))]
    return {
        'tlmenu': dict(replay=None, save=None, env={'SM64DS_SCENE': '5@300', 'SM64DS_MG_CURSOR_LOG': '1'}, args=pad,
                       frames=3000, every=100, start=400, blank_ok=[], trace=('MGCUR',), no3d=True),
        'tap11': dict(replay=None, save=None, env={'SM64DS_SCENE': '5@300', 'SM64DS_MG': '11@500', 'SM64DS_MG_CURSOR_LOG': '1'},
                      args=taps, frames=3000, every=100, start=600, blank_ok=[], trace=('MGCUR',), no3d=True),
    }


def vsmap_routes():
    def route(lvl, battle=False):
        r = dict(G.ROUTES['vs'])
        env = dict(r['env'], SM64DS_VS_LEVEL=str(lvl), SM64DS_VS_STARS_TRACE='1', SM64DS_FLOOR_TRACE='1',
                   SM64DS_BATTLE_TRACE='1')
        if battle:
            env['SM64DS_VS_MODE'] = 'battle'
        args = list(r['args'])
        dirs = [(0, 127), (127, 0), (0, -127), (-127, 0)]
        for i, f in enumerate(range(1950, 3500, 60)):
            args += ['--stick', '%d,%d@%d+58' % (dirs[i % 4] + (f,)), '--press', '0x2@%d+8' % (f + 30)]
        return dict(replay=None, save=None, env=env, args=args, frames=3600, every=300, start=900, blank_ok=[],
                    trace=('vslevel', 'vscave', 'kcl', 'vsstars', 'battle'), mask=r'0x[0-9a-f]{5,}')
    return {'star13': route(13), 'star6': route(6), 'star7': route(7), 'battle3': route(3, True)}


def link_routes():
    def route(players):
        r = dict(G.ROUTES['vs'])
        env = dict(r['env'], SM64DS_LINK_TRACE='1', SM64DS_PADS=str(players), SM64DS_VS_CHOICE=str(players - 1))
        args = list(r['args'])
        dirs = [(0, 127), (127, 0), (0, -127), (-127, 0)]
        for i, f in enumerate(range(1950, 3000, 60)):
            args += ['--stick', '%d,%d@%d+58' % (dirs[i % 4] + (f,)), '--press', '0x2@%d+8' % (f + 30)]
        return dict(replay=None, save=None, env=env, args=args, frames=3000, every=300, start=900, blank_ok=[],
                    trace=('link',))
    return {'vs2': route(2), 'vs3': route(3)}


G.SETS['aud'] = dict(G.SETS['txt'], audio_quality=2, native_effects=1, reverb=1, ambient_sound=2, sound_mode=2, spatial=1)


# A music record's player field: 'music N: handle 0x* player XXXXXXXX', at a line's start or after '| ', the eight hex
# digits followed by a space or the line's end (so not 'multiplayer ..', not the start of a longer hex string)
MUSIC_PLAYER = re.compile(rb'(?:^|\| )music \d+: handle 0x\* player ([0-9a-f]{8})(?= |$)', re.M)


def music_player_same(pa, pb, case):
    """two audio traces that differ only by where the music player sits in the guest's heap: compared as bytes, every
    player field paired in order and at the same byte offset on both sides, a null player exact on both sides, every
    non-null one moved by ONE delta, not 0 (so the same player stays the same and two stay two; identical traces never
    come here), and the bytes between the fields equal"""
    ta, tb = open(pa, 'rb').read(), open(pb, 'rb').read()
    ma, mb = list(MUSIC_PLAYER.finditer(ta)), list(MUSIC_PLAYER.finditer(tb))
    a, b = [m.group(1) for m in ma], [m.group(1) for m in mb]
    deltas, moved, why = set(), 0, None
    if len(a) != len(b):
        why = 'player fields %d / %d' % (len(a), len(b))
    elif len(ta) != len(tb) or [m.span(1) for m in ma] != [m.span(1) for m in mb]:
        why = 'the player fields not at the same byte offsets'
    else:
        for x, y in zip(a, b):
            vx, vy = int(x, 16), int(y, 16)
            if (vx == 0) != (vy == 0):
                why = 'a null player on one side only (%s / %s)' % (x.decode(), y.decode())
                break
            if vx:
                deltas.add(vy - vx)
                moved += 1
        if why is None:
            if not moved:
                why = 'no non-null player field to relocate'
            elif len(deltas) != 1:
                why = '%d different relocations (%s)' % (len(deltas), ', '.join('%+#x' % d for d in sorted(deltas)))
            elif deltas == {0}:
                why = 'the only relocation is 0 (the same players: not a relocation)'
            else:   # the bytes between the fields (same offsets on both sides, checked above)
                cuts = [0] + [x for m in ma for x in m.span(1)] + [len(ta)]
                if any(ta[cuts[k]:cuts[k + 1]] != tb[cuts[k]:cuts[k + 1]] for k in range(0, len(cuts), 2)):
                    why = 'other bytes differ'
    d = next(iter(deltas)) if len(deltas) == 1 and why is None else None
    print('golden: %s trace.txt %s (player fields %d / %d, non-null %d / %d)' % (
        case, 'the same but for the music player relocated by %+#x' % d if why is None else 'still differs: ' + why,
        len(a), len(b), sum(int(x, 16) != 0 for x in a), sum(int(y, 16) != 0 for y in b)))
    return why is None


def audio_routes():
    out = {}
    for name in ('bob', 'castle', 'vs'):
        r = dict(G.ROUTES[name])
        r['env'] = dict(r['env'], SM64DS_SNDPOS_TRACE='1', SM64DS_SOUND_OWNER_TRACE='1', SM64DS_SPACE_TRACE='1',
                        SM64DS_STEP_TRACE='1', SM64DS_MUSIC_TRACE='1')
        r['trace'] = ('sound ', 'sndpos', 'space', 'step', 'other step', 'music')
        r['mask'] = r'(?<=handle )[0-9a-f]{8}|0x[0-9a-f]{5,}'
        # the music player's heap address (a moved variable changes the data size, so the heap base): compared as one
        # relocation at compare time (music_player_same), the references stay as recorded
        r['same_as'] = {'trace.txt': music_player_same}
        out['a' + name] = r
    return out


G.SETS['tlo'] = dict(G.SETS['txt'], touchless=1)
G.SETS['tl2'] = dict(G.SETS['tlo'], widescreen=2)   # (Fill, the game's default)


def touchless_routes():
    args = []
    for f in range(400, 2400, 50):
        args += ['--press', '0x1@%d+4' % f]
    args += ['--press', '0x8@2600+4', '--press', '0x80@2700+4', '--press', '0x1@2760+4', '--press', '0x8@2900+4']
    boot = dict(replay=None, save='start.sav', env={'SM64DS_MENU_TRACE': '1', 'SM64DS_HOLD_TRACE': '1',
                'SM64DS_TITLE_TRACE': '1', 'SM64DS_HUD_TRACE': '1'}, args=args, frames=3200, every=200, start=200,
                blank_ok=[200], trace=('menu', 'hold', 'title', 'hud', 'pause'))   # (200: the boot's white)
    hb = dict(G.ROUTES['bob'])
    hb['env'] = dict(hb['env'], SM64DS_HUD_TRACE='1', SM64DS_RADIO_TRACE='1')
    hb['trace'] = ('hud', 'radio')
    return {'tlboot': boot, 'hbob': hb}



def tlpages_routes():
    # (the pause by pad: tlq, Touchless mode, as tlboot to the castle's pause, then EXIT, the exit/save prompt driven
    # (Down, Up), and DON'T SAVE (its are-you-sure answered by a tap); tcm and topt, Touchless off (Touchless's pause has
    # CONTINUE and EXIT alone), pause on Bob-omb Battlefield (the bob route) and pick CONTROLLER MODES or OPTIONS, then
    # drive that page -- Up/Down, Left/Right, A, B -- and leave it)
    base = touchless_routes()['tlboot']

    def presses(f, keys):
        out = []
        for k in keys:
            out += ['--press', '%s@%d+4' % (k, f)]; f += 60
        return out, f
    q, f = presses(2700, ['0x80', '0x1', '0x80', '0x80', '0x40', '0x80', '0x1'])
    tlq = dict(base, args=list(base['args'][:-6]) + q, frames=3100)   # (tlboot's presses through START at 2600; to the
    # are-you-sure's tap, 3099, before the quit's fade)

    def course(pick):
        r = dict(G.ROUTES['bob'])
        r['env'] = dict(r['env'], SM64DS_MENU_TRACE='1', SM64DS_HOLD_TRACE='1')
        r['trace'] = ('menu', 'hold', 'pause')
        a, f = presses(3400, ['0x8'] + pick + ['0x1', '0x80', '0x80', '0x20', '0x10', '0x40', '0x1', '0x2', '0x2', '0x8'])
        r['args'] = list(r.get('args', [])) + a
        r['frames'] = f + 200
        return r
    return {'tlq': tlq, 'tcm': course(['0x80']), 'topt': course(['0x80', '0x80'])}



def vscol_routes():
    # (VS's Yoshi colours (vs_colours): the host's colour page picked by script (SM64DS_VS_CHOICE_DELAY: the board's
    # pages answered, SM64DS_VS_COLOURS the colours), the palettes as applied traced (SM64DS_VS_PAL_DUMP): vcol --
    # golden.py's vs, two players, pink and purple (4,6); vcol3 -- three players, orange, light blue and red (7,5,1))
    def route(pads, cols):
        r = dict(G.ROUTES['vs'])
        r['env'] = dict(r['env'], SM64DS_PADS=str(pads), SM64DS_VS_CHOICE=str(pads - 1), SM64DS_VS_CHOICE_DELAY='30',
                        SM64DS_VS_COLOURS=cols, SM64DS_VS_PAL_DUMP='1', SM64DS_VS_FIG_TRACE='1')
        r['trace'] = ('vspal', 'figs')
        return r
    return {'vcol': route(2, '4,6'), 'vcol3': route(3, '7,5,1')}


def vsplay_routes():
    # (VS's own play (vs_play): arena -- golden.py's vs on Bowser's arena (SM64DS_VS_LEVEL 36: its Bob-ombs, shells and
    # rim) with the stars' trace, the two players walking a square and jumping, A (the tongue) every 40 frames; tng6 --
    # the same on Bob-omb Battlefield (6: its VS mission stars) with the tongue's trace)
    def route(lvl):
        r = dict(G.ROUTES['vs'])
        env = dict(r['env'], SM64DS_VS_LEVEL=str(lvl), SM64DS_VS_STARS_TRACE='1', SM64DS_TONGUE_TRACE='1')
        args = list(r['args'])
        dirs = [(0, 127), (127, 0), (0, -127), (-127, 0)]
        for i, f in enumerate(range(1950, 3500, 60)):
            args += ['--stick', '%d,%d@%d+58' % (dirs[i % 4] + (f,)), '--press', '0x2@%d+8' % (f + 30)]
        for f in range(1970, 3500, 40):
            args += ['--press', '0x1@%d+4' % f]
        return dict(replay=None, save=None, env=env, args=args, frames=3600, every=300, start=900, blank_ok=[],
                    trace=('vsstars', 'vsbombs', 'vsshells', 'vslevel', 'tongue'), mask=r'0x[0-9a-f]{5,}')
    return {'arena': route(36), 'tng6': route(6)}



G.SETS['n60'] = dict(G.SETS['txt'], framerate=2)
G.SETS['n120'] = dict(G.SETS['txt'], framerate=3)
G.SETS['x120'] = dict(G.SETS['txt'], framerate=5)


def native_routes():
    r = dict(G.ROUTES['bob'])
    r['env'] = dict(r['env'], SM64DS_NATIVE_TRACE='3150,3300')   # (from,to: each update in play on the course)
    r['trace'] = ('ntick',)
    return {'nbob': r}


G.SETS['x60'] = dict(G.SETS['txt'], framerate=4)


def nativex_routes():
    def route(base, trace, **env):
        r = dict(G.ROUTES[base])
        r['env'] = dict(r['env'], SM64DS_NATIVE_TRACE=trace, **env)
        r['trace'] = ('ntick',)
        return r
    return {'nbob': native_routes()['nbob'],
            'nfbob': route('bob', '3150,3300', SM64DS_NATIVE_FIRST='1'),
            'nrbob': route('bob', '3150,3300', SM64DS_EXACT_REDRAW='1'),
            'nebob': route('bob', '3150,3300', SM64DS_NATIVE_EXACT='1'),
            'nobob': route('bob', '3150,3300', SM64DS_NATIVE_TRY='0x12', SM64DS_NATIVE_OFF='camera,0x22,0x26'),
            'ncoop': route('coop', '3150,3300'),
            'nvs': route('vs', '1950,2100')}


def hud_routes():
    def route(base, trace, **env):
        r = dict(G.ROUTES[base])
        r['env'] = dict(r['env'], **env)
        r['trace'] = trace
        return r
    return {'hvs': route('vs', ('hud', 'radio'), SM64DS_HUD_TRACE='1', SM64DS_RADIO_TRACE='1'),
            'hcoop': route('coop', ('hud',), SM64DS_HUD_TRACE='1'),
            'hradio': route('vs', ('hud', 'radio'), SM64DS_HUD_TRACE='1', SM64DS_RADIO_TRACE='1', SM64DS_RADIO='1')}


G.SETS['vw0'] = dict(G.SETS['txt'], widescreen=0, draw_distance=0)
G.SETS['vw3'] = dict(G.SETS['txt'], draw_distance=3)


def view_routes():
    out = {}
    for name in ('bob', 'castle'):
        r = dict(G.ROUTES[name])
        r['env'] = dict(r['env'], SM64DS_UNPLACED_LOG='1')
        r['trace'] = ('unplaced',)
        out['v' + name] = r
    return out


def vsgroup_routes():
    def route(battle, frames, a_from):
        r = dict(G.ROUTES['vs'])
        env = dict(r['env'], SM64DS_VS_STARS_TRACE='1', SM64DS_BATTLE_TRACE='1')
        if battle:
            env['SM64DS_VS_MODE'] = 'battle'
        args = list(r['args'])
        dirs = [(0, 127), (127, 0), (0, -127), (-127, 0)]
        for i, f in enumerate(range(1950, 3600, 60)):
            args += ['--stick', '%d,%d@%d+58' % (dirs[i % 4] + (f,)), '--press', '0x2@%d+8' % (f + 30)]
        for f in range(a_from, frames, 100):
            args += ['--press', '0x1@%d+4' % f]
        return dict(replay=None, save=None, env=env, args=args, frames=frames, every=300, start=900,
                    blank_ok=[] if battle else [7800],   # (7800: the fade from the results to the next match)
                    trace=('vs', 'battle', 'sm64ds: VS'), mask=r'0x[0-9a-f]{5,}')
    return {'match': route(False, 9600, 7500), 'battle': route(True, 6000, 3700)}


def battle_routes():
    # (VS Battle (battle): bt -- vsgroup's battle route with battle's own test switches: a cannon and a launcher token
    # beside player one (SM64DS_BATTLE_TOKEN), Bob-omb and Bullet Bill ammo (SM64DS_BATTLE_AMMO), eggs with green shells
    # inside (SM64DS_EGGS), player two hit for all its power three times -- lives lost, back in a bubble, out, the match
    # over (SM64DS_BATTLE_HIT) -- and X (the item) and A (use it) pressed through; the battle, egg and tint traces)
    r = dict(vsgroup_routes()['battle'])
    r['env'] = dict(r['env'], SM64DS_BATTLE_TOKEN='1,2,0@2050;2,-2,0@2350', SM64DS_BATTLE_AMMO='1,3,0@2150;2,0,3@2450',
                    SM64DS_EGGS='3@2600:1', SM64DS_BATTLE_HIT='1:8@2700;1:8@3500;1:8@4300', SM64DS_EGG_TRACE='1',
                    SM64DS_TINT_TRACE='1')
    args = list(r['args'])
    for f in range(2200, 4800, 300):   # (each 200 frames before a shot: the host's item pop-up is gone by then -- 27
        args += ['--press', '0x400@%d+4' % f]   # frames in a test run, timed by the game's frames)
    r['args'] = args
    r['frames'] = 5200
    r['blank_ok'] = [5100]   # (player two out at ~4690: the match over, the fade to the results)
    r['trace'] = ('vs', 'battle', 'sm64ds: VS', 'egg', 'tint')
    return {'bt': r}


def splitcam_routes():
    # (split screen as one game, a camera per player (split_cam): sc -- vsgroup's local match to its results, the rematch
    # taken (A); scq -- the same, QUIT VS picked (B, then A): the rematch answer, the quit confirm, the fade to the title;
    # the VS traces)
    out = {}
    for name, quit in (('sc', False), ('scq', True)):
        r = dict(vsgroup_routes()['match'])
        r['env'] = dict(r['env'], SM64DS_VS_TRACE='1')
        args = list(r['args'])
        if quit:   # (vsgroup's A presses from 7500 dropped: B then A on the results' buttons)
            out_args = []
            i = 0
            while i < len(args):
                if args[i] == '--press' and i + 1 < len(args) and args[i + 1].startswith('0x1@') and int(args[i + 1][4:].split('+')[0]) >= 7500:
                    i += 2
                    continue
                out_args.append(args[i])
                i += 1
            args = out_args
            for f in range(7500, 9600, 100):
                args += ['--press', '0x2@%d+4' % f, '--press', '0x1@%d+4' % (f + 40)]
        r['args'] = args
        out[name] = r
    return out


def camstick_routes():
    # (the right stick on the camera (camera, split_view's game_cam): cstick -- camera's bob route, player one standing,
    # the right stick turning right, left, tilting up, down and both at once from 3320 (--camera X,Y), traced by the
    # camera's own switches (pitch, mode, free turn, hold, clear))
    r = dict(camera_routes()['cbob'])
    args = [a for a in G.ROUTES['bob']['args']]
    for xy, f in (('2500,0', 3320), ('-2500,0', 3400), ('0,3000', 3480), ('0,-3000', 3560), ('1800,1800', 3640)):
        args += ['--camera', '%s@%d+60' % (xy, f)]
    r['args'] = args
    r['frames'] = 3760
    r['trace'] = r['trace'] + ('pitch',)
    return {'cstick': r}


def coopx_routes():
    # (the co-op adventure (coop): cx -- golden.py's coop route (two players on Bob-omb Battlefield), players 2-3 as
    # Luigi and Wario (SM64DS_COOP_CHARS); a third player drops in (SM64DS_COOP_JOIN), player 2 runs off and jumps
    # (SM64DS_COOP_STICK / _KEYS), falls out of the world (SM64DS_COOP_DROP), player 3 is knocked down (SM64DS_COOP_HURT)
    # and leaves (SM64DS_COOP_LEAVE); traced by coop's own switches (seats, groups, near, bubbles, figures, HUD shift))
    T = ['SM64DS_COOP_TRACE', 'SM64DS_GROUP_TRACE', 'SM64DS_NEAR_TRACE', 'SM64DS_BUBBLE_TRACE', 'SM64DS_FIG_TRACE',
         'SM64DS_HUD_SHIFT_TRACE', 'SM64DS_CAMYAW_TRACE']
    r = dict(G.ROUTES['coop'])
    r['env'] = dict(r['env'], SM64DS_COOP_CHARS='1,2', SM64DS_COOP_JOIN='3000',
                    SM64DS_COOP_STICK='1:4096,0@3060+200;1:0,4096@3260+120', SM64DS_COOP_KEYS='1:0x1@3120+8;1:0x1@3300+8',
                    SM64DS_COOP_DROP='1@3500', SM64DS_COOP_HURT='2@3700', SM64DS_COOP_LEAVE='2@4000',
                    **{t: '1' for t in T})
    r['frames'] = 4300
    r['every'] = 100
    r['start'] = 2900
    r['trace'] = ('coop', 'group', 'near', 'bubble', 'fig', 'hudshift', 'camyaw', 'sm64ds: co-op')
    r['mask'] = r'0x[0-9a-f]{5,}'
    return {'cx': r}


def presentx_routes():
    # (the hand-over to the host (present, with mg_trace): pmg -- Loves Me Not (row 3) under Touchless, the
    # D-pad stepping the halo and A picking, with SM64DS_MG_TRACE: mg_trace's sprites near the halo, the top screen's 3D
    # layer hidden (SM64DS_HIDE_LAYERS_A=0x01: one model there poses a little differently with the guest's memory layout
    # alone -- 512 unused bytes of static data change it -- so its pictures are no gate for a move); pbob -- golden.py's
    # bob route with present's own traces of the POWER meter, the star row and cutscenes (SM64DS_POWER_TRACE /
    # _STAR_ROW_TRACE / _CUT_TRACE); pcastle -- golden.py's castle recording with SM64DS_PAINT_TRACE: present's painting
    # gate each frame (no route here goes into a painting: in_painting stays 0))
    keys = []
    for f in range(900, 2900, 100):   # (the D-pad steps the halo right, then A picks)
        keys += ['--press', '0x10@%d+3' % f, '--press', '0x1@%d+3' % (f + 50)]
    m = dict(replay=None, save=None, env={'SM64DS_SCENE': '5@300', 'SM64DS_MG': '3@500', 'SM64DS_MG_CURSOR_LOG': '1',
                                          'SM64DS_MG_TRACE': '1', 'SM64DS_HIDE_LAYERS_A': '0x01'},
             args=keys, frames=3000, every=100, start=600, trace=('MGCUR', 'mgtrace'))
    b = dict(G.ROUTES['bob'])
    b['env'] = dict(b['env'], SM64DS_POWER_TRACE='1', SM64DS_STAR_ROW_TRACE='1', SM64DS_CUT_TRACE='1', SM64DS_PAINT_TRACE='1')
    b['trace'] = ('power trace', 'star row', 'cut', 'paint')
    c = dict(G.ROUTES['castle'])
    c['env'] = dict(c['env'], SM64DS_PAINT_TRACE='1')
    c['trace'] = ('paint',)
    return {'pmg': m, 'pbob': b, 'pcastle': c}


def splitview_routes():
    # (split screen as one game, a picture per player (split_view): svf -- splitcam's local match, player 2 put far under
    # the course (SM64DS_PLACE) so they fall out: their own fall circle closing in their picture, then opening as they
    # drop back in (sm64ds_vs_fall_wipe, vs_fall_wipe_level); game_cam's flags each frame, as every route)
    r = dict(splitcam_routes()['sc'])
    r['env'] = dict(r['env'], SM64DS_PLACE='p1:0,-15000,0,0@2500')
    r['frames'] = 3300
    r['every'] = 30
    r['start'] = 2880
    return {'svf': r}


def camera_routes():
    T = ['SM64DS_COOP_TRACE', 'SM64DS_GROUP_TRACE', 'SM64DS_NEAR_TRACE', 'SM64DS_CAMYAW_TRACE', 'SM64DS_VIEW_TRACE',
         'SM64DS_VS_TRACE', 'SM64DS_CAM_MODE_TRACE', 'SM64DS_CAM_HOLD_TRACE', 'SM64DS_PITCH_TRACE', 'SM64DS_UW_TRACE',
         'SM64DS_DIVE_TRACE', 'SM64DS_BUBBLE_TRACE', 'SM64DS_HELD_TRACE', 'SM64DS_AIM_TRACE', 'SM64DS_CAM_CLEAR_TRACE',
         'SM64DS_HUD_SHIFT_TRACE']
    out = {}
    for name in ('coop', 'bob'):
        r = dict(G.ROUTES[name])
        r['env'] = dict(r['env'], **{t: '1' for t in T})
        args = list(r['args'])
        dirs = [(0, 127), (127, 0), (0, -127), (-127, 0)]
        for i, f in enumerate(range(3320, 3580, 40)):
            args += ['--stick', '%d,%d@%d+38' % (dirs[i % 4] + (f,)), '--press', '0x2@%d+6' % (f + 20)]
        r['args'] = args
        r['trace'] = ('aim', 'cam', 'coop', 'dive', 'near', 'group', 'hud', 'view', 'uwsurf')
        r['mask'] = r'0x[0-9a-f]{5,}'
        out['c' + name] = r
    return out


def shape_routes():
    # (a 16:10 window on Widescreen's Fill (wide_shape), one player: s16bob -- the title, the file select, the castle
    #  grounds, Bob-omb Battlefield and its pause; s16vs -- VS practice, where the counters come from a frozen 2D picture)
    import golden_extra  # noqa: F401 (its vspause)
    bob = dict(G.ROUTES['bob'])
    bob.update(args=list(bob['args']) + ['--press', '8@3420+3'], frames=3560, size='1280x800')
    return {'s16bob': bob, 's16vs': dict(G.ROUTES['vspause'], size='1280x800')}


SUITES = {
    'text': ({'msg2b': msg_route('2b'), 'msg0': msg_route('0', n=3)},
             [('msg2b', 'txt'), ('msg2b', 'ds'), ('msg0', 'txt')]),
    'rumble': (fx_routes(), [('pound', 'fxs'), ('fxtest', 'fxs'), ('roll', 'fxm2')]),
    'mg': (mg_routes(), [('tlmenu', 'mgt'), ('tap11', 'mgo')]),
    'vsmap': (vsmap_routes(), [('star13', 'txt'), ('star6', 'txt'), ('star7', 'txt'), ('battle3', 'txt')]),
    'link': (link_routes(), [('vs2', 'txt')]),
    'audio': (audio_routes(), [('abob', 'aud'), ('acastle', 'aud'), ('avs', 'aud')]),
    'touchless': (touchless_routes(), [('tlboot', 'tlo'), ('hbob', 'tlo')]),
    'shape': (shape_routes(), [('s16bob', 'tl2'), ('s16vs', 'tl2')]),
    'tlpages': (tlpages_routes(), [('tlq', 'tlo'), ('tcm', 'txt'), ('topt', 'txt')]),
    'vscol': (vscol_routes(), [('vcol', 'txt'), ('vcol3', 'txt')]),
    'vsplay': (vsplay_routes(), [('arena', 'txt'), ('tng6', 'txt')]),
    'battle': (battle_routes(), [('bt', 'txt')]),
    'splitcam': (splitcam_routes(), [('sc', 'txt'), ('scq', 'txt')]),
    'splitview': (splitview_routes(), [('svf', 'txt')]),
    'camstick': (camstick_routes(), [('cstick', 'txt')]),
    'coopx': (coopx_routes(), [('cx', 'txt')]),
    'presentx': (presentx_routes(), [('pmg', 'mgt'), ('pbob', 'txt'), ('pcastle', 'txt')]),
    'native': (native_routes(), [('nbob', 'n60'), ('nbob', 'n120'), ('nbob', 'x120')]),
    'hud': (hud_routes(), [('hvs', 'txt'), ('hcoop', 'txt'), ('hradio', 'txt')]),
    'nativex': (nativex_routes(), [('nbob', 'x60'), ('nfbob', 'n120'), ('nrbob', 'x120'), ('nebob', 'n60'), ('nobob', 'n60'),
                                   ('ncoop', 'n60'), ('nvs', 'n60')]),
    'view': (view_routes(), [('vbob', 'vw0'), ('vbob', 'vw3'), ('vcastle', 'vw0'), ('vcastle', 'vw3')]),
    'vsgroup': (vsgroup_routes(), [('match', 'txt'), ('battle', 'txt')]),
    'camera': (camera_routes(), [('ccoop', 'txt'), ('cbob', 'txt')]),
}


def use_suite(name):
    routes, cases = SUITES[name]
    G.ROUTES.update(routes)
    G.CASES[:] = cases


_run_case = G.run_case


def run_case(binary, out, route, sset, size):
    """golden.py's run, then the route's trace lines from its log into trace.txt (a file the comparison covers)"""
    name, info = _run_case(binary, out, route, sset, size)
    pre = G.ROUTES[route].get('trace')
    if pre:
        d = os.path.join(out, name)
        with open(os.path.join(d, 'stderr.log'), errors='replace') as f:
            lines = [ln for ln in f if ln.startswith(pre)]
        if G.ROUTES[route].get('mask'):   # (values that may move without a change in behaviour: heap addresses)
            lines = [re.sub(G.ROUTES[route]['mask'], '0x*', ln) for ln in lines]
        with open(os.path.join(d, 'trace.txt'), 'w') as f:
            f.writelines(lines)
        info['files']['trace.txt'] = G.sha256(os.path.join(d, 'trace.txt'))
        info['trace_lines'] = len(lines)
        with open(os.path.join(d, 'case.json'), 'w') as f:
            json.dump(info, f, indent=1)
    return name, info


G.run_case = run_case

_describe_wav = G.describe_wav


def describe(a, b, frames):
    if a.endswith('.txt'):
        la, lb = open(a).read().split('\n'), open(b).read().split('\n')
        d = [ln for ln in difflib.unified_diff(la, lb, lineterm='', n=0) if ln[:1] in '+-' and ln[:3] not in ('+++', '---')]
        return 'trace differs: %d lines (%s)' % (len(d), ' | '.join(d[:4]))
    return _describe_wav(a, b, frames)


G.describe_wav = describe

# A minigame draws no 3D course textures, so it prints no 'pack hits' line: for a no3d route the pack check is the
# 2D tile pack's load line in its log instead (as golden_extra.py's minigame cases)
_sanity = G.sanity


def sanity(out, man):
    def loaded_2d(name):
        with open(os.path.join(out, name, 'stderr.log'), errors='replace') as f:
            return any('2D tile pack' in ln and ' tiles in ' in ln for ln in f)
    return [p for p in _sanity(out, man)
            if not ('no pack hits' in p and G.ROUTES.get(p.split(':')[0].split('-')[0], {}).get('no3d')
                    and loaded_2d(p.split(':')[0]))]


G.sanity = sanity

if __name__ == '__main__':
    argv = sys.argv[1:]
    if '--suite' not in argv:
        sys.exit('golden_areas: give --suite (%s)' % ', '.join(sorted(SUITES)))
    i = argv.index('--suite')
    use_suite(argv[i + 1])
    del argv[i:i + 2]
    if argv and argv[0] in ('record', 'check', 'compare') and '--dir' not in argv:
        sys.exit('golden_areas: give --dir (never golden.py\'s own reference folder)')
    sys.exit(G.main(argv))

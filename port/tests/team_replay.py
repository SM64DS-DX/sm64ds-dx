#!/usr/bin/env python3
"""Every player's recording replays exactly: a co-op and a VS session played by scripted controllers through the live
window's own path (SM64DS_LIVE_TEST: its clock, polls and boards, no window), recorded, then replayed from the recording
alone -- every player's exact position compared at every step, every actor and the save at the end. Then replayed again
drawn as a trailer is (1920x1080, ray tracing, no texture pack): the same again.

  team_replay.py SM64DS_BINARY OUT_DIR --start RECORDING.inputs --save START.sav [--only coop|join|vs] [--quick] [--dump N]

RECORDING: player 1 from the title to a new adventure's start (its first 2280 steps are used), START.sav its save.
SM64DS_ROM and the pack's variables as for any run (port/docs/TESTING.md).
"""
import argparse, os, shutil, subprocess, sys

PAD = {1: 'b', 2: 'a', 4: 'options', 8: 'menu', 0x10: 'right', 0x20: 'left', 0x40: 'up', 0x80: 'down', 0x100: 'r', 0x200: 'l', 0x400: 'y', 0x800: 'x'}

def as_pad(path, upto):
    """a recording's buttons as controller 0's script"""
    ev = [l.split() for l in open(path) if l[:1].isdigit()]
    out = []
    for i, p in enumerate(ev):
        at, keys = int(p[0]), int(p[1], 16)
        if at >= upto:
            break
        end = min(int(ev[i + 1][0]) if i + 1 < len(ev) else at + 1, upto)
        names = [n for b, n in PAD.items() if keys & b]
        if names and end > at:
            out.append('0:%s@%d+%d' % (','.join(names), at, end - at))
    return ';'.join(out)

# the board (Two, both locked in), both walk about, player 2 switches character, a third joins, a pause, player 2 leaves
COOP = ('0:right@2280+6;0:b@2340+6;0:right@2430+6;0:b@2470+6;1:left@2480+6;1:b@2560+6;0:ly=1@3000+200;1:lx=-0.8,ly=0.5@3000+300;'
        '1:b@3100+8;1:rx=0.7@3150+90;0:lx=1@3250+120;0:b@3300+6;1:options@3400+8;1:ly=1@3500+150;2:menu@3700+6;2:lx=1@3800+200;'
        '2:b@3850+8;0:menu@4050+6;0:menu@4120+6;1:options@4250+160;0:ly=-1@4300+150;1:lx=-1@4500+100;2:ly=1@4500+100')
# Solo picked; a second controller joins part-way, they run apart, player 2 falls out of the world (SM64DS_COOP_DROP: a
# bubble, popped by player 1), player 2 leaves
JOIN = ('0:b@2310+6;0:ly=1@3000+150;1:menu@3300+6;0:lx=1@3400+300;1:lx=-1@3400+300;0:b@3500+8;1:b@3560+8;0:lx=-1@3950+250;'
        '1:lx=1@4000+300;0:ly=1@4350+120;1:ly=1@4400+120;1:options@4700+160;0:lx=1@4900+150')
# Two, Battle, the colours, a course, the match
VS = ('0:right@1000+6;0:b@1060+6;0:right@1120+6;0:b@1180+6;1:right@1240+6;0:b@1300+6;1:b@1330+6;0:b@1600+6;0:b@2050+6;'
      '0:ly=1@2400+300;1:lx=1@2400+200;1:b@2500+8;0:b@2550+8;1:ly=-1,rx=0.5@2700+300;0:x@2800+8;0:lx=-1@2900+200;1:y@3000+20;'
      '1:lx=-1,ly=1@3100+300;0:rx=-1@3200+100')

def run(binary, out, name, steps, pads, script, save, env, dump=0, quick=False, most=0):
    steps = min(steps, most) if most else steps
    d = os.path.join(out, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    rec = os.path.join(d, 'rec.inputs')
    base = dict(os.environ, SM64DS_POS_TRACE_ALL='1', SM64DS_ACTOR_DUMP=','.join(str(f) for f in range(steps, 0, -dump)) if dump else str(steps), **env)
    common = [binary, '--audio', '0', '--set', 'dyn_res=0']
    def go(log, args, **more):
        with open(os.path.join(d, log), 'w') as f:
            code = subprocess.run(common + args, env=dict(base, **more), stdout=f, stderr=subprocess.STDOUT, timeout=600).returncode
        with open(os.path.join(d, log), errors='replace') as f:
            return code, [l for l in f if l.startswith(('all ', 'actor ')) and int(l.split()[1]) <= steps]   # (a late picture's steps run past the end)
    if save:
        shutil.copyfile(save, os.path.join(d, 'live.sav'))
    r1, live = go('live.log', ['--size', '640x360', '--shot', os.path.join(d, 'x.png')], SM64DS_LIVE_TEST=str(steps), SM64DS_RECORD=rec, SM64DS_TEST_PADS=str(pads),
                  SM64DS_TEST_PAD_INPUT=script, SM64DS_SAVE=os.path.join(d, 'live.sav'))
    lines = open(rec).read().splitlines()
    held = sum(int(l.split()[3]) for l in lines if l.startswith('# held'))
    def replay(tag, args):
        sav = os.path.join(d, tag + '.sav')
        if os.path.exists(os.path.join(d, 'rec.sav')):
            shutil.copyfile(os.path.join(d, 'rec.sav'), sav)
        code, got = go(tag + '.log', ['--replay', rec, '--frames', str(steps + held), '--shot', os.path.join(d, tag + '.png')] + args, SM64DS_SAVE=sav)
        saves = [open(p, 'rb').read() if os.path.exists(p) else None for p in (sav, os.path.join(d, 'live.sav'))]
        return code, got, saves[0] == saves[1]
    acts = {l.split()[4] for l in lines if l.startswith('# do')}
    players = {l.split()[2] for l in live if l.startswith('all ')}
    print('%s: played %d steps (exit %d), %d players, acts %s' % (name, steps, r1, len(players), ' '.join(sorted(acts))), flush=True)
    ok = r1 == 0 and len(players) >= 2 and 'in' in acts
    for tag, args in (('replay', ['--size', '640x360', '--shot-every', '200']),
                      ('trailer', ['--size', '1920x1080', '--shot-every', '40', '--set', 'shadows=3', '--set', 'ao=2', '--set', 'reflections=2', '--set', 'texpack=0'])):
        if quick and tag == 'trailer':
            continue
        code, got, same_save = replay(tag, args)
        first = next(((a, b) for a, b in zip(live, got) if a != b), None)
        good = code == 0 and got == live and same_save
        ok &= good
        print('  %s %s: %d lines%s' % ('pass' if good else 'FAIL', tag, len(got),
              '' if good else '; exit %d, played %d, save %s, first difference: %s' % (code, len(live), 'same' if same_save else 'DIFFERENT', first)), flush=True)
    return ok

if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('binary'); ap.add_argument('out'); ap.add_argument('--start', required=True); ap.add_argument('--save', required=True)
    ap.add_argument('--only', choices=['coop', 'join', 'vs'])
    ap.add_argument('--dump', type=int, default=0, help='every actor each N steps too (to find where a replay parts)')
    ap.add_argument('--quick', action='store_true', help='the plain replay only')
    ap.add_argument('--steps', type=int, default=0, help='stop each session there')
    a = ap.parse_args()
    more = {'most': a.steps, 'dump': a.dump, 'quick': a.quick}
    good = True
    start = as_pad(a.start, 2280) + ';'
    if a.only in (None, 'coop'):
        good &= run(a.binary, a.out, 'coop', 4800, 3, start + COOP, a.save, {}, **more)
    if a.only in (None, 'join'):
        good &= run(a.binary, a.out, 'join', 5200, 2, start + JOIN, a.save, {'SM64DS_COOP_DROP': '1@3900', 'SM64DS_COOP_TRACE': '1'}, **more)
    if a.only in (None, 'vs'):
        good &= run(a.binary, a.out, 'vs', 3800, 2, VS, None, {'SM64DS_SCENE': '6@700'}, **more)
    sys.exit(0 if good else 1)

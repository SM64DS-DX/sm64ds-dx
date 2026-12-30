#!/usr/bin/env python3
"""Extra golden cases: the routes and settings golden.py's eight cases leave out. Same commands, options and checks as golden.py (record / check /
compare / diff / list); only the cases differ. Use its own --dir, never golden.py's reference folder.

  movement   Controls -> Movement N64 (m1) and Modern 3D (m2) on the bob and castle routes, and Modern
             3D under the 'sm' set (DS-exact 120: the movement hooks take a sub-step's share)
  dso        Display -> Play as on the DS on (ds_original=1: the DS preset and the DS rows), bob + castle
  roll       Modern 3D's roll by the stick on Bob-omb Battlefield (bobroll-m2)
  vs-rtm2    VS with Movement Modern 3D: VS bypasses the modes, so it must equal golden's vs-rt
  vspause    VS Practice (Star Search) on one screen in Touchless mode: Start pauses, B continues -- the
             pause as its own buttons along the foot, never the DS's boxed touch screen
  minigames  the minigame menu (SM64DS_SCENE=5), one game started by row (SM64DS_MG), A pressed every
             150 frames: 8 the Bob-omb sorting room, 11 Hide and Boo Seek, 16 curling -- under
             ds_original and under 'rt' (the high-res path and the minigames' 3D figures)

  python3 port/tests/golden_extra.py record --dir D [--only ...] [--jobs N] [--bin B]
"""
import os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import golden as G  # noqa: E402

G.SETS.update({
    'dso': dict(ds_original=1, dyn_res=0),
    'm1': dict(G.SETS['ds'], movement=1),
    'm2': dict(G.SETS['ds'], movement=2),
    'smm2': dict(G.SETS['sm'], movement=2),
})


def mg_route(row):
    presses = []
    for f in range(900, 3600, 150):
        presses += ['--press', '0x1@%d+6' % f]
    return dict(replay=None, save=None, env={'SM64DS_SCENE': '5@300', 'SM64DS_MG': '%d@500' % row},
                args=presses, frames=3600, every=150, start=600)


G.ROUTES.update({'mg8': mg_route(8), 'mg11': mg_route(11), 'mg16': mg_route(16)})

# Modern 3D's roll by the analogue stick: the bob route, then in the course the stick left along the
# path, up a little right toward the Goombas by the bridge, R held (the crouch) and B: a slide kick, then the roll
# (curled ~3610-3690, into the first Goomba's place; it does not pop it), shots every 10 frames through it
_bob = G.ROUTES['bob']
G.ROUTES['bobroll'] = dict(_bob, args=_bob['args'] + [
    '--stick', '-4096,0@3420+150', '--stick', '400,4096@3570+300',
    '--press', '0x100@3560+140', '--press', '0x2@3566+3', '--press', '0x2@3586+3'],
    frames=3760, every=10, start=3560, blank_ok=[])

# VS with Movement Modern 3D: VS bypasses the movement modes (move_mode: gGameMode 1), so vs-rtm2 must equal vs-rt
G.SETS['rtm2'] = dict(G.SETS['rt'], movement=2)

# VS Practice on one screen, Touchless (the pause once showed the DS's touch screen boxed over the
# course): Practice alone, Star Search, Start at 2400 opens the pause, B at 2600 continues -- shots across both
G.SETS['rttl'] = dict(G.SETS['rt'], touchless=1, layout=4)
G.ROUTES['vspause'] = dict(replay=None, save=None,
                           env={'SM64DS_PADS': '1', 'SM64DS_VS_CHOICE': '0', 'SM64DS_VS_MODE': 'star', 'SM64DS_SCENE': '6@700'},
                           args=['--press', '0x1@1450+6', '--press', '0x1@1900+6', '--press', '0x8@2400+4', '--press', '0x2@2600+4'],
                           frames=2700, every=50, start=2400)

G.CASES[:] = [('bob', 'm1'), ('bob', 'm2'), ('castle', 'm2'), ('bob', 'smm2'),
              ('bob', 'dso'), ('castle', 'dso'),
              ('mg11', 'dso'), ('mg16', 'dso'), ('mg8', 'rt'), ('mg11', 'rt'),
              ('bobroll', 'm2'), ('vs', 'rtm2'), ('vspause', 'rttl')]

# A minigame draws no 3D course textures, so it prints no 'pack hits' line: its pack check is the 2D
# tile pack's load line in its log instead
_sanity = G.sanity


def sanity(out, man):
    def loaded_2d(name):
        with open(os.path.join(out, name, 'stderr.log'), errors='replace') as f:
            return any('2D tile pack' in ln and ' tiles in ' in ln for ln in f)
    return [p for p in _sanity(out, man)
            if not (p.startswith('mg') and 'no pack hits' in p and loaded_2d(p.split(':')[0]))]


G.sanity = sanity

if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] in ('record', 'check', 'compare') and '--dir' not in sys.argv:
        sys.exit('golden_extra: give --dir (never golden.py\'s own reference folder)')
    sys.exit(G.main(sys.argv[1:]))

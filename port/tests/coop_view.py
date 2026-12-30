#!/usr/bin/env python3
"""Two-player co-op: was each player in the picture, and how fast did the pictures move?

  coop_view.py LOG [--side] [--list]

LOG is a run's stderr with SM64DS_COOP_VIEW_TRACE=1 (a replay needs no pictures). For every step it works out where each
player is in the window: the shared picture, or their own half of the split one (above and below; --side: side by
side), slid as the renderer's lineStep slides it. It reports the steps a player was out of sight, for how long at a
time, how fast each half's camera turned and travelled beyond what its player did, and how often the screen changed
shape. Walls are not looked at: only the picture's edges.
"""
import math
import sys


def load(path):
    steps = {}
    with open(path, errors="replace") as f:
        for line in f:
            if not line.startswith("cv "):
                continue
            a = line.split()
            if len(a) != 21:
                continue
            steps.setdefault(int(a[1]), {})[int(a[2])] = [float(x) for x in a[3:]]
    return steps


# fields: 0 group 1 fuse 2-4 place 5 age 6-8 look 9-11 camera 12 fov 13 aspect 14 up 15 native 16 play 17 sublevel
def project(v, p, fov, aspect):
    f = [v[0] - v[3], v[1] - v[4], v[2] - v[5]]
    n = math.sqrt(sum(x * x for x in f))
    if n < 1:
        return None
    f = [x / n for x in f]
    rl = math.hypot(f[0], f[2])
    if rl < 1e-6:
        return None
    r = [f[2] / rl, 0, -f[0] / rl]
    u = [r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]]
    d = [p[0] - v[3], p[1] + 50 - v[4], p[2] - v[5]]
    z = sum(a * b for a, b in zip(d, f))
    if z <= 0:
        return (9.0, 9.0)
    tv = math.tan(fov * 2 * math.pi / 65536)
    th = tv * aspect / 4096
    return (-(d[0] * r[0] + d[2] * r[2]) / (z * th), sum(a * b for a, b in zip(d, u)) / (z * tv))


def past(k, step, side, half):
    """how far player k's middle is past the edge of what the window shows of half `half`'s picture (<= 0: in sight)"""
    me = step[k]
    lead = int(step[half][0])
    if lead not in step or step[lead][5] > 8:
        return None
    s = project(step[lead][6:12], me[2:5], me[12], me[13])
    if s is None:
        return None
    x, y = s
    if int(step[1][0]) == 0:   # one picture
        return max(abs(x), abs(y)) - 1
    fuse = step[1][1]
    if side:
        a = 0.25 * (1 - fuse) + (0.0 if half == 0 else 0.5) * fuse
        t = (x + 1) / 2
        return max((a - t) * 2, (t - a - 0.5) * 2, abs(y) - 1)
    t = (1 + y) / 2                        # down the picture (y grows downward)
    a = 0.4 * (1 - fuse) + (0.0 if half == 0 else 0.5) * fuse
    return max((a - t) * 2, (t - a - 0.5) * 2, abs(x) - 1)


def seen(k, step, side):
    """the same for player k anywhere in the window: their own half, or -- as the halves part and join -- the other"""
    a = past(k, step, side, k)
    if a is None or a <= 0 or int(step[1][0]) == 0:
        return a
    b = past(k, step, side, 1 - k)
    return a if b is None else min(a, b)


def report(steps, side=False, lst=False):
    ks = sorted(steps)
    n = out = cuts = away = 0
    runs, changes, turns = [], [], {0: [], 1: []}
    trav = {0: [], 1: []}
    run = {0: None, 1: None}
    prev = None
    for i in ks:
        s = steps[i]
        if 0 not in s or 1 not in s or not s[0][16] or not s[0][14] or not s[1][14]:
            for k in (0, 1):
                if run[k]:
                    runs.append((k, run[k][0], run[k][1], run[k][2]))
                run[k] = None
            prev = None
            continue
        n += 1
        bad = False
        away += any((past(k, s, side, k) or 0) > 0 for k in (0, 1))
        for k in (0, 1):
            e = seen(k, s, side)
            if e is not None and e > 0:
                bad = True
                run[k] = (run[k][0], i, max(run[k][2], e)) if run[k] else (i, i, e)
            elif run[k]:
                runs.append((k, run[k][0], run[k][1], run[k][2]))
                run[k] = None
        out += bad
        if prev and i - prev[0] <= 3:
            q, per = prev[1], 2 / (i - prev[0])   # (a DS step: two of the counter's at native 60)
            if (s[1][0] == 0) != (q[1][0] == 0):
                changes.append(i)
            for k in (0, 1):
                if i in changes and (s[1][1] == 0 or q[1][1] == 0) and max(s[1][1], q[1][1]) < 0.9:
                    cuts += k   # (one camera for another, under a cross-fade: not a move)
                    continue
                L, M = int(s[k][0]), int(q[k][0])
                a, b = s[L][6:12], q[M][6:12]
                fa = [a[j] - a[j + 3] for j in range(3)]
                fb = [b[j] - b[j + 3] for j in range(3)]
                na, nb = math.sqrt(sum(x * x for x in fa)), math.sqrt(sum(x * x for x in fb))
                if na < 1 or nb < 1:
                    continue
                c = max(-1, min(1, sum(x * y for x, y in zip(fa, fb)) / na / nb))
                turns[k].append((math.degrees(math.acos(c)) * per, i))
                mv = [a[3 + j] - b[3 + j] - (s[k][2 + j] - q[k][2 + j]) for j in range(3)]
                trav[k].append((math.sqrt(sum(x * x for x in mv)) * per, i))
        prev = (i, s)
    for k in (0, 1):
        if run[k]:
            runs.append((k, run[k][0], run[k][1], run[k][2]))
    print(f"steps in play, both up: {n}; a player out of sight: {out} ({100 * out / max(1, n):.1f}%), not in their own half: {away} ({100 * away / max(1, n):.1f}%)")
    long = [r for r in runs if r[2] - r[1] >= 14]   # (steps count 60 to the second)
    print(f"times out of sight: {len(runs)}, of them a quarter second or more: {len(long)}; longest {max((r[2] - r[1] + 1 for r in runs), default=0)} steps")
    gaps = [b - a for a, b in zip(changes, changes[1:])]
    print(f"screen changed shape: {len(changes)} times; within 2 s of the last: {sum(g < 120 for g in gaps)}; by a cross-fade between two cameras: {cuts}")
    for k in (0, 1):
        t = sorted(x for x, _ in turns[k])
        m = sorted(x for x, _ in trav[k])
        if t:
            print(f"player {k + 1}'s picture: turned more than 6 degrees in a DS step {sum(x > 6 for x in t)} times, 15: {sum(x > 15 for x in t)}, "
                  f"most {t[-1]:.0f}; travelled more than 100 units of its own {sum(x > 100 for x in m)} times, 300: {sum(x > 300 for x in m)}, most {m[-1]:.0f}")
    if lst:
        for k, a, b, e in sorted(long, key=lambda r: r[1]):
            print(f"  player {k + 1} out {a}-{b} ({b - a + 1} steps), by up to {min(e, 9):.2f}")
        print("  shape changes:", " ".join(map(str, changes)))
        for k in (0, 1):
            print(f"  player {k + 1}'s biggest turns:", " ".join(f"{i}:{x:.0f}" for x, i in sorted(turns[k], reverse=True)[:14]))
            print(f"  player {k + 1}'s biggest moves:", " ".join(f"{i}:{x:.0f}" for x, i in sorted(trav[k], reverse=True)[:14]))


if __name__ == "__main__":
    report(load(sys.argv[1]), "--side" in sys.argv, "--list" in sys.argv)

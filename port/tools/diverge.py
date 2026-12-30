#!/usr/bin/env python3
"""Compare two SM64DS_DIVERGE logs -- the same input at 30 fps and natively (60/120) -- DS step by DS
step, and report where the native run's outcome departs from the DS's.

    python3 port/tools/diverge.py run30.log run60.log [--pos 8] [--actor 24] [--max 20]

Player one: a different state, a different sublevel, or a place further apart than --pos units
(the native sub-steps are not exact for every motion, so small drift is allowed). Every actor
(each 15th step): by id, matched to the nearest of its kind, further apart than --actor units.
Each divergence is reported once where it starts (then the runs are compared again once they
agree again), with the steps either side.
"""
import argparse
import collections
import sys

STATES = {14: "walk/idle", 15: "idle", 19: "fall", 34: "slide", 35: "slide(b)", 44: "stuck in ground", 45: "land", 46: "?46"}


def load(path):
    P, A = {}, collections.defaultdict(list)
    frame_of = {}
    lines = [l.split() for l in open(path, errors="replace")]
    # a log with each row's refresh: a row without it is one whose end was split off in the writing
    # (keyed by its DS step it would land on another row's refresh)
    by_refresh = any(q and q[0] == "P" and len(q) > 11 for q in lines)
    for q in lines:
        if not q or any(not t.lstrip("-").isdigit() for t in q[1:]):
            continue   # (a line cut short where a run stopped)
        if by_refresh and q[0] == "P" and len(q) <= 11:
            continue
        if q[0] == "P" and len(q) >= 11:
            # keyed by the refresh the DS step ended on when the log has it (real time: the DS step
            # counters can differ by how menus and loads were counted), else by the DS step
            step = int(q[11]) if len(q) > 11 else int(q[1])
            if len(q) > 11:
                frame_of[int(q[1])] = step
            P[step] = dict(sub=int(q[2]), x=int(q[3]) / 4096, y=int(q[4]) / 4096, z=int(q[5]) / 4096,
                           horz=int(q[6]) / 4096, vy=int(q[7]) / 4096, ang=int(q[8]), state=int(q[9]), work=int(q[10]),
                           frame=int(q[11]) if len(q) > 11 else -1)
        elif q[0] == "A" and len(q) >= 6:
            A[frame_of.get(int(q[1]), int(q[1]))].append((int(q[2]), int(q[3]), int(q[4]), int(q[5])))
    return P, A


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--pos", type=float, default=8.0)
    ap.add_argument("--actor", type=float, default=24.0)
    ap.add_argument("--max", type=int, default=20)
    o = ap.parse_args()
    Pa, Aa = load(o.a)
    Pb, Ab = load(o.b)
    steps = sorted(set(Pa) & set(Pb))
    print(f"{len(steps)} common DS steps (by refresh when logged) ({len(Pa)} / {len(Pb)})")
    out = 0
    diverged = False
    for s in steps:
        a, b = Pa[s], Pb[s]
        d = ((a["x"] - b["x"]) ** 2 + (a["y"] - b["y"]) ** 2 + (a["z"] - b["z"]) ** 2) ** 0.5
        why = []
        if a["sub"] != b["sub"]:
            why.append(f"sublevel {a['sub']} vs {b['sub']}")
        if a["state"] != b["state"]:
            why.append(f"state {a['state']}({STATES.get(a['state'], '')}) vs {b['state']}({STATES.get(b['state'], '')})")
        if d > o.pos:
            why.append(f"apart {d:.1f}")
        if why and not diverged:
            diverged = True
            out += 1
            print(f"\nplayer diverges at step {s}: " + ", ".join(why))
            for t in range(max(steps[0], s - 3), s + 4):
                if t in Pa and t in Pb:
                    pa, pb = Pa[t], Pb[t]
                    print(f"  {t}: 30 st{pa['state']:3d} w{pa['work']} ({pa['x']:.0f},{pa['y']:.1f},{pa['z']:.0f}) vy {pa['vy']:.1f} h {pa['horz']:.1f}"
                          f" | nat st{pb['state']:3d} w{pb['work']} ({pb['x']:.0f},{pb['y']:.1f},{pb['z']:.0f}) vy {pb['vy']:.1f} h {pb['horz']:.1f}")
            if out >= o.max:
                break
        elif not why and diverged:
            diverged = False
            print(f"  (agree again from step {s})")
    # actors
    bad = collections.Counter()
    first = {}
    for s in sorted(set(Aa) & set(Ab)):
        if Pa.get(s, {}).get("sub") != Pb.get(s, {}).get("sub"):
            continue
        by_b = collections.defaultdict(list)
        for i, x, y, z in Ab[s]:
            by_b[i].append((x, y, z))
        for i, x, y, z in Aa[s]:
            c = by_b.get(i)
            if not c:
                continue
            dd = min(((x - p[0]) ** 2 + (y - p[1]) ** 2 + (z - p[2]) ** 2) ** 0.5 for p in c)
            if dd > o.actor:
                bad[i] += 1
                first.setdefault(i, (s, dd, (x, y, z)))
    if bad:
        print("\nactors apart (id: steps apart, first step, distance, place at 30):")
        for i, n in bad.most_common(30):
            s, dd, p = first[i]
            print(f"  {i}: {n}  from {s}  {dd:.0f}  {p}")
    else:
        print("\nactors: all within tolerance")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""golden_mask_test.py <baseline>: the audio suite's relocation compare (golden_areas.music_player_same), and that no
other suite is touched by it. Reads the baseline's recorded references (<baseline>/golden/ref, extra12/ref,
areas/<suite>/ref); writes only copies, in a temporary folder. Launches nothing.

  1. Fixtures on a real recorded audio trace (abob-aud): the same trace with every non-null music player moved by
     +0x80 must compare the same, with the delta printed; each deliberate fault must differ: two different
     relocations, two players swapped, an unrelated 'player' field (multiplayer ...), a longer hex token, a newline
     only, a null player made non-null and the reverse, no non-null player at all, another byte, a marker collision
     (the GPT reviewer's: two records, ref 'player 00100000' then a literal 'player *', the candidate the reverse moved +0x80:
     the same bytes once blanked, one delta), and the identical trace fed straight in (a relocation of 0). The last
     two passed d895a1f's comparator. 12 fixtures.
  2. Isolation, with golden_areas and golden_extra both imported (one golden module, as in a run): golden.compare on a
     copy of one case of golden, of extra12, of a non-audio area suite and of the audio suite, each with one file
     changed (its manifest hash too), must report DIFFERENT; the audio case's trace relocated alone must be IDENTICAL;
     a non-audio route's case given the audio trace and its relocation must report DIFFERENT (no comparator there).
     7 cases.
  3. Before both: only the audio suite's three routes have a comparator, of every suite's routes loaded. 1 check.
20 checks in all. Exit 0 only if every one is as expected.
"""
import hashlib, json, os, pathlib, shutil, sys, tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import golden as G  # noqa: E402
import golden_areas as A  # noqa: E402
import golden_extra  # noqa: E402,F401  (its routes, in the same golden module)

assert A.G is G and golden_extra.G is G
for _routes, _cases in A.SUITES.values():   # every suite's routes at once: the widest a process could load
    G.ROUTES.update(_routes)
WITH_COMPARATOR = sorted(r for r, v in G.ROUTES.items() if 'same_as' in v)


def relocate(t, d, skip=()):
    """every non-null music player field moved by d (the i-th field: by skip[i] instead, if given)"""
    out, last, i = [], 0, 0
    for m in A.MUSIC_PLAYER.finditer(t):
        v = int(m.group(1), 16)
        if v:
            nv = v + dict(skip).get(i, d)
            out += [t[last:m.start(1)], b'%08x' % nv]
            last = m.end(1)
        i += 1
    return b''.join(out) + t[last:]


def fields(t):
    return [(m.start(1), m.group(1)) for m in A.MUSIC_PLAYER.finditer(t)]


def fixtures(ref):
    f = fields(ref)
    nonnull = [k for k, (_, v) in enumerate(f) if v != b'00000000']
    null = [k for k, (_, v) in enumerate(f) if v == b'00000000']
    r = relocate(ref, 0x80)
    out = {'pass_relocated_+0x80': (ref, r, True)}
    out['fail_two_relocations'] = (ref, relocate(ref, 0x80, skip=[(nonnull[-1], 0x40)]), False)
    # two different players exchanged (each one's own delta then differs)
    vals = [f[k][1] for k in nonnull]
    i = nonnull[0]
    j = next(k for k in nonnull if f[k][1] != f[i][1])
    rf = fields(r)
    sw = bytearray(r)
    sw[rf[i][0]:rf[i][0] + 8], sw[rf[j][0]:rf[j][0] + 8] = rf[j][1], rf[i][1]
    out['fail_swapped_players'] = (ref, bytes(sw), False)
    out['fail_unrelated_player_field'] = (ref + b'multiplayer 0938a360\n', r + b'multiplayer 0938a3e0\n', False)
    # a longer hex token whose first eight digits moved by the same delta: a regex taking those eight would pass it
    p = f[i][0]
    longer_ref = ref[:p + 8] + b'ff' + ref[p + 8:]
    lr = relocate(longer_ref, 0x80)
    out['fail_longer_hex_token'] = (longer_ref, lr[:p] + b'%08x' % (int(f[i][1], 16) + 0x80) + lr[p + 8:], False)
    # a carriage return at the end of a line with no music record (the player fields unchanged)
    nl = next(k for k in range(len(r)) if r[k:k + 1] == b'\n' and not r[r.rfind(b'\n', 0, k) + 1:k].startswith(b'music'))
    out['fail_newline_only'] = (ref, r[:nl] + b'\r' + r[nl:], False)
    q = fields(r)[null[0]][0]
    out['fail_null_to_nonnull'] = (ref, r[:q] + b'0938a3e0' + r[q + 8:], False)
    q = fields(r)[nonnull[0]][0]
    out['fail_nonnull_to_null'] = (ref, r[:q] + b'00000000' + r[q + 8:], False)
    nulls = A.MUSIC_PLAYER.sub(lambda m: m.group(0)[:m.start(1) - m.start(0)] + b'00000000', ref)
    out['fail_no_nonnull_player'] = (nulls, nulls.replace(b'sndpos', b'sndpoz', 1), False)
    k = r.index(b'sndpos')
    out['fail_other_byte'] = (ref, r[:k] + b'S' + r[k + 1:], False)
    # marker collision (the GPT reviewer's): two records after the trace, ref 'player 00100000' then a literal 'player *', the
    # candidate (relocated by +0x80) the reverse -- paired in order and blanked to '*', both sides are the same bytes
    # with one +0x80 delta (d895a1f's comparator passed it)
    rec = b'music 9: handle 0x* player %s\n'
    out['fail_marker_collision'] = (ref + rec % b'00100000' + rec % b'*', r + rec % b'*' + rec % b'00100080', False)
    out['fail_identical_zero_delta'] = (ref, ref, False)
    assert len(vals) > 1
    return out


def sha(path):
    return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()


def copy_case(src_dir, name, dst_dir):
    man = json.load(open(os.path.join(src_dir, 'manifest.json')))
    os.makedirs(dst_dir, exist_ok=True)
    shutil.copytree(os.path.join(src_dir, name), os.path.join(dst_dir, name))
    for f in os.listdir(os.path.join(dst_dir, name)):
        os.chmod(os.path.join(dst_dir, name, f), 0o644)
    m = dict(man, cases={name: man['cases'][name]})
    json.dump(m, open(os.path.join(dst_dir, 'manifest.json'), 'w'), indent=1)
    return m


def change(dst_dir, name, f, data):
    p = os.path.join(dst_dir, name, f)
    pathlib.Path(p).write_bytes(data)
    m = json.load(open(os.path.join(dst_dir, 'manifest.json')))
    m['cases'][name]['files'][f] = sha(p)
    json.dump(m, open(os.path.join(dst_dir, 'manifest.json'), 'w'), indent=1)


def main():
    base = pathlib.Path(sys.argv[1])
    bad = 0
    ok = WITH_COMPARATOR == ['abob', 'acastle', 'avs']
    bad += not ok
    print('%s routes with a comparator, of %d loaded: %s (expected the audio suite\'s three only)' % (
        'ok   ' if ok else 'WRONG', len(G.ROUTES), ', '.join(WITH_COMPARATOR)))
    aref = base / 'areas' / 'audio' / 'ref'
    ref = (aref / 'abob-aud' / 'trace.txt').read_bytes()
    with tempfile.TemporaryDirectory(prefix='golden_mask_') as d:
        for name, (ta, tb, want) in fixtures(ref).items():
            pa, pb = os.path.join(d, 'a.txt'), os.path.join(d, 'b.txt')
            pathlib.Path(pa).write_bytes(ta)
            pathlib.Path(pb).write_bytes(tb)
            got = A.music_player_same(pa, pb, name)
            ok = got == want and (ta != tb or name == 'fail_identical_zero_delta')
            bad += not ok
            print('%s %-28s expected %s, got %s' % ('ok   ' if ok else 'WRONG', name, 'SAME' if want else 'DIFFER',
                                                  'SAME' if got else 'DIFFER'))
        # isolation: each suite's case still caught with every suite's module loaded
        def first(ref_dir, pred=lambda n: True):
            man = json.load(open(os.path.join(ref_dir, 'manifest.json')))
            return sorted(n for n in man['cases'] if pred(n))[0]

        def check(label, ref_dir, name, f, mutate, want):
            a, b = os.path.join(d, label, 'a'), os.path.join(d, label, 'b')
            copy_case(str(ref_dir), name, a)
            copy_case(str(ref_dir), name, b)
            change(b, name, f, mutate(pathlib.Path(b, name, f).read_bytes()))
            rc = G.compare(a, b, os.path.join(d, label, 'report'))
            ok = rc == want
            print('%s %-28s %s %s: expected %s, got %s' % ('ok   ' if ok else 'WRONG', label, name, f,
                                                       'IDENTICAL' if want == 0 else 'DIFFERENT',
                                                       'IDENTICAL' if rc == 0 else 'DIFFERENT'))
            return not ok

        def flip(data):
            return data[:-1] + bytes([data[-1] ^ 1])

        g = first(base / 'golden' / 'ref')
        bad += check('golden', base / 'golden' / 'ref', g, 'audio.wav', lambda t: t[:-2] + bytes([t[-2] ^ 1, t[-1]]), 1)
        e = first(base / 'extra12' / 'ref', lambda n: n.split('-')[0] in G.ROUTES and 'trace' not in G.ROUTES[n.split('-')[0]])
        bad += check('extra12', base / 'extra12' / 'ref', e, 'audio.wav', lambda t: t[:-2] + bytes([t[-2] ^ 1, t[-1]]), 1)
        tref = base / 'areas' / 'text' / 'ref'
        t = first(tref)
        bad += check('areas text (trace)', tref, t, 'trace.txt', flip, 1)
        bad += check('audio trace relocated', aref, 'abob-aud', 'trace.txt', lambda t: relocate(t, 0x80), 0)
        bad += check('audio trace 2 relocations', aref, 'abob-aud', 'trace.txt',
                     lambda t: relocate(t, 0x80, skip=[(len(fields(t)) - 1, 0x40)]) if int(fields(t)[-1][1], 16) else
                     relocate(t, 0x80, skip=[(max(k for k, (_, v) in enumerate(fields(t)) if v != b'00000000'), 0x40)]), 1)
        bad += check('audio wav', aref, 'abob-aud', 'audio.wav', lambda t: t[:-2] + bytes([t[-2] ^ 1, t[-1]]), 1)
        # a relocation-shaped trace under a non-audio route: both sides given the audio trace, one relocated
        a, b = os.path.join(d, 'nonaudio', 'a'), os.path.join(d, 'nonaudio', 'b')
        copy_case(str(tref), t, a)
        copy_case(str(tref), t, b)
        change(a, t, 'trace.txt', ref)
        change(b, t, 'trace.txt', relocate(ref, 0x80))
        rc = G.compare(a, b, os.path.join(d, 'nonaudio', 'report'))
        ok = rc == 1 and 'same_as' not in G.ROUTES[t.split('-')[0]]
        bad += not ok
        print('%s %-28s %s trace.txt = the audio trace, relocated on one side: expected DIFFERENT, got %s' % (
            'ok   ' if ok else 'WRONG', 'non-audio route', t, 'IDENTICAL' if rc == 0 else 'DIFFERENT'))
        n_checks = 1 + len(fixtures(ref)) + 7
        print('golden_mask_test: %d checks' % n_checks)
    print('golden_mask_test: %s' % ('PASSED' if not bad else '%d WRONG' % bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())

#!/usr/bin/env python3
"""Make a texture pack's download as small as it goes without changing a pixel (port/game/app/package.sh; it works on the
package's own copy, never on textures/ itself):

    python3 -I pack_slim.py PACK [CACHE]

  - leaves out what the game never reads: 3D textures and material maps no manifest or override names, and the 2D tile
    folders' own records (the game reads their index.json and atlases)
  - identical tile pictures ui_scoped.json names become one file
  - every PNG packed again, each row filter tried and the smallest kept, an all-opaque picture without its alpha; each
    is read back and must give the same pixels, or the original stays

CACHE keeps the packed PNGs by content, so the next package of the same art is quick."""
import hashlib
import io
import json
import os
import re
import struct
import sys
import zlib
from multiprocessing import Pool

import numpy as np
from PIL import Image

CHUNKS = {b'IHDR', b'IDAT', b'IEND'}


def chunks(b):
    at = 8
    while at + 8 <= len(b):
        n, t = struct.unpack('>I4s', b[at:at + 8])
        yield t
        at += n + 12


def png(w, h, colour, raw):
    def c(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    return b'\x89PNG\r\n\x1a\n' + c(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, colour, 0, 0, 0)) + c(b'IDAT', raw) + c(b'IEND', b'')


def filtered(px):
    """the picture's rows under each of PNG's five filters, and each row's own best (least sum of differences)"""
    h, w, n = px.shape
    a = px.reshape(h, w * n).astype(np.int16)
    left = np.zeros_like(a); left[:, n:] = a[:, :-n]
    up = np.zeros_like(a); up[1:] = a[:-1]
    ul = np.zeros_like(a); ul[1:, n:] = a[:-1, :-n]
    p = left + up - ul
    pa, pb, pc = abs(p - left), abs(p - up), abs(p - ul)
    paeth = np.where((pa <= pb) & (pa <= pc), left, np.where(pb <= pc, up, ul))
    rows = [(a - s).astype(np.uint8) for s in (np.zeros_like(a), left, up, (left + up) >> 1, paeth)]
    cost = np.stack([np.minimum(r, 256 - r.astype(np.int16)).sum(1) for r in rows])
    best = cost.argmin(0)
    out = []
    for k in range(5):
        out.append(np.concatenate([np.full((h, 1), k, np.uint8), rows[k]], 1).tobytes())
    pick = np.stack(rows)[best, np.arange(h)]
    out.append(np.concatenate([best[:, None].astype(np.uint8), pick], 1).tobytes())
    return out


def deflate(raw, level, strategy=zlib.Z_DEFAULT_STRATEGY):
    z = zlib.compressobj(level, zlib.DEFLATED, 15, 9, strategy)
    return z.compress(raw) + z.flush()


def pack(args):
    path, cache = args
    b = open(path, 'rb').read()
    key = os.path.join(cache, hashlib.sha256(b).hexdigest()) if cache else None
    if key and os.path.isfile(key):
        new = open(key, 'rb').read()
        if new:
            open(path, 'wb').write(new)
        return len(b), len(new) or len(b), None
    new = b
    im = Image.open(io.BytesIO(b))
    if set(chunks(b)) == CHUNKS and im.mode in ('RGB', 'RGBA'):   # (one with a colour tag or a palette stays as it is)
        px = np.asarray(im)
        if im.mode == 'RGBA' and (px[..., 3] == 255).all():
            px = px[..., :3]
        rows = filtered(px)
        order = sorted(range(6), key=lambda k: len(deflate(rows[k], 2)))
        raws = [deflate(rows[order[0]], 9, zlib.Z_FILTERED)]
        if px.nbytes < 1 << 20:   # (a large one takes seconds a try, for a percent)
            raws += [deflate(rows[k], 9) for k in order[:2]]
        got = png(px.shape[1], px.shape[0], 2 if px.shape[2] == 3 else 6, min(raws, key=len))
        if len(got) < len(b):
            if not np.array_equal(np.asarray(Image.open(io.BytesIO(got)).convert('RGBA')), np.asarray(im.convert('RGBA'))):
                return len(b), len(b), path
            new = got
            open(path, 'wb').write(new)
    if key:
        with open(key + '.%d' % os.getpid(), 'wb') as f:
            f.write(b'' if new is b else new)
        os.replace(key + '.%d' % os.getpid(), key)
    return len(b), len(new), None


def leave_out(root):
    up = os.path.join(root, 'upscaled_4x')
    named = set()
    for j in ('manifest.json', 'materials_override.json'):
        p = os.path.join(up, j)
        if os.path.isfile(p):
            named |= set(re.findall(r'[\w./-]+\.png', open(p).read()))
    if not named:
        sys.exit('pack_slim: no textures named in %s' % up)
    tops = set()
    for j in os.listdir(root):
        if j.endswith('.json'):
            tops |= set(re.findall(r'[\w./-]+\.png', open(os.path.join(root, j)).read()))
    gone = []
    for d in ('rom', 'downloaded', 'mat'):
        for f in sorted(os.listdir(os.path.join(up, d))):
            if f.endswith('.png') and d + '/' + f not in named and 'upscaled_4x/%s/%s' % (d, f) not in tops:
                gone.append(os.path.join(up, d, f))
    for d in ('ui_tiles_4x_slim', 'ui_tiles_4x_pal'):
        for f in sorted(os.listdir(os.path.join(root, d))):
            if f != 'index.json' and f.endswith('.json'):
                gone.append(os.path.join(root, d, f))
    n = sum(os.path.getsize(p) for p in gone)
    for p in gone:
        os.remove(p)
    print('pack_slim: %d files the game never reads left out (%.1f MB)' % (len(gone), n / 1e6))


def share(root):
    p = os.path.join(root, 'ui_scoped.json')
    entries = json.load(open(p))
    first, moved, others = {}, {}, set()
    for j in os.listdir(root):
        if j.endswith('.json') and j != 'ui_scoped.json':
            others |= set(re.findall(r'[\w./-]+\.png', open(os.path.join(root, j)).read()))
    for e in entries:
        for k in ('png', 'emit_png'):
            f = e.get(k)
            if not f:
                continue
            if f not in moved:
                h = hashlib.sha256(open(os.path.join(root, f), 'rb').read()).digest()
                moved[f] = first.setdefault(h, f)
            e[k] = moved[f]
    n = 0
    for f, t in moved.items():
        if f != t and f not in others:
            os.remove(os.path.join(root, f))
            n += 1
    json.dump(entries, open(p, 'w'), separators=(',', ':'))
    for d, _, _ in os.walk(root, topdown=False):
        if d != root and not os.listdir(d):
            os.rmdir(d)
    print('pack_slim: %d tile pictures, %d the same as another left out' % (len(moved), n))


def main(root, cache=None):
    if os.path.realpath(root).endswith('/textures') or not os.path.isfile(os.path.join(root, 'pack.json')):
        sys.exit('pack_slim: %s is not a package\'s copy of the pack' % root)
    leave_out(root)
    share(root)
    if cache:
        os.makedirs(cache, exist_ok=True)
    todo = [(os.path.join(d, f), cache) for d, _, fs in os.walk(root) for f in fs if f.endswith('.png')]
    todo.sort(key=lambda t: -os.path.getsize(t[0]))
    with Pool(max(1, (os.cpu_count() or 4) * 2 // 3)) as pool:
        got = list(pool.imap_unordered(pack, todo, 2))
    bad = [g[2] for g in got if g[2]]
    if bad:
        sys.exit('pack_slim: %d pictures did not read back the same, e.g. %s' % (len(bad), bad[0]))
    print('pack_slim: %d pictures packed again, the same pixels: %.1f -> %.1f MB' % (len(got), sum(g[0] for g in got) / 1e6, sum(g[1] for g in got) / 1e6))


if __name__ == '__main__':
    main(*sys.argv[1:3])

#!/usr/bin/env python3
"""The Mario medley for VS Battle: its score, as the app plays it.

  python3 -I battle_medley.py SOUND_DATA.sdat OUT.inc [--files DIR]

SOUND_DATA.sdat is the cartridge's own sound archive (data/sound_data.sdat); OUT.inc is port/game/rt/battle_medley_score.inc.
A medley of the game's best-known tunes for a bigger band. None of the tunes is written down, here or in OUT.inc: quote()
names a song, one of its parts and a stretch of bars, and the app (game/rt/battle_medley.cpp) reads the notes from the
player's own cartridge when the medley is first wanted. The instruments are the cartridge's too. What this file holds is the
arrangement: the band, the grooves, the chords, the fills and the joins.

--files also writes the finished song (battle.sseq, battle.sbnk) as the app should build it: port/tests/battle_medley_test.cpp
compares the two byte for byte. Those files hold the game's notes: never put them in the repository or a pack.
"""
import os
import re
import struct
import sys

Q, BAR, E, S = 48, 192, 24, 12        # ticks: a quarter note, a bar, an eighth, a sixteenth
TEMPO = 168


# ---- the cartridge's sound archive ------------------------------------------------------------------------------
class Archive:
    def __init__(self, path):
        self.d = d = open(path, 'rb').read()
        symb, _, self.info, _, self.fat, _ = struct.unpack_from('<6I', d, 0x10)

        def names(rec):
            o = symb + struct.unpack_from('<I', d, symb + 8 + rec * 4)[0]
            ps = struct.unpack_from('<%dI' % struct.unpack_from('<I', d, o)[0], d, o + 4)
            return [d[symb + p:d.index(b'\0', symb + p)].decode() if p else '' for p in ps]
        self.songs, self.banks, self.wars = names(0), names(2), names(3)

    def _entry(self, rec, i):
        o = self.info + struct.unpack_from('<I', self.d, self.info + 8 + rec * 4)[0]
        return self.info + struct.unpack_from('<I', self.d, o + 4 + i * 4)[0]

    def _file(self, i):
        o, n = struct.unpack_from('<II', self.d, self.fat + 12 + i * 16)
        return self.d[o:o + n]

    def song_no(self, name): return self.songs.index('NCS_BGM_' + name)
    def bank_no(self, name): return self.banks.index('NCS_BANK_BGM_' + name)
    def song(self, i): return self._file(struct.unpack_from('<I', self.d, self._entry(0, i))[0])

    def bank(self, i):                # -> (the bank's file, its four wave archives' numbers)
        e = self._entry(2, i)
        return self._file(struct.unpack_from('<I', self.d, e)[0]), struct.unpack_from('<4H', self.d, e + 4)


if len(sys.argv) < 3: sys.exit(__doc__)
SDAT = Archive(sys.argv[1])


# ---- reading a song, building ours --------------------------------------------------------------------------------
def read_song(name, max_t=192 * 140):
    """-> (tempo, [track: [(tick, key, vel, len, prog)]]) once round (a track stops at its loop's jump back)"""
    s = SDAT.song(SDAT.song_no(name)); s = s[struct.unpack_from('<I', s, 0x18)[0]:]; tempo = [120]; out = {}
    def run(pc, t, slot):
        ev = out.setdefault(slot, []); prog = 0; nw = True; tr = 0; stack = []; steps = 0
        def vl():
            nonlocal pc
            v = 0
            for _ in range(4):
                b = s[pc]; pc += 1; v = v << 7 | b & 127
                if not b & 128: break
            return v
        while steps < 60000 and t < max_t:
            steps += 1; op = s[pc]; pc += 1; mode = 0
            if op == 0xA2: op = s[pc]; pc += 1
            if op in (0xA0, 0xA1): mode = op; op = s[pc]; pc += 1
            def arg(kind):
                nonlocal pc
                if mode == 0xA0: v = struct.unpack_from('<h', s, pc)[0]; pc += 4; return v
                if mode == 0xA1: pc += 1; return 0
                if kind == 0: pc += 1; return s[pc - 1]
                if kind == 1: pc += 2; return struct.unpack_from('<h', s, pc - 2)[0]
                return vl()
            if op < 0x80:
                vel = s[pc]; pc += 1; ln = arg(2); ev.append((t, op + tr, vel, ln, prog)); t += ln if nw else 0
            elif op == 0x80: t += arg(2)
            elif op == 0x81: prog = arg(2)
            elif op == 0x93: a = s[pc]; o = int.from_bytes(s[pc + 1:pc + 4], 'little'); pc += 4; run(o, t, a)
            elif op == 0x94:
                o = int.from_bytes(s[pc:pc + 3], 'little')
                if o < pc: return
                pc = o
            elif op == 0x95: stack.append([pc + 3, 0]); pc = int.from_bytes(s[pc:pc + 3], 'little')
            elif op == 0xFD:
                if not stack: return
                pc = stack.pop()[0]
            elif op == 0xD4: n = arg(0); stack.append([pc, n])
            elif op == 0xFC:
                if stack:
                    if stack[-1][1] == 0: return
                    stack[-1][1] -= 1
                    if stack[-1][1] > 0: pc = stack[-1][0]
                    else: stack.pop()
            elif op == 0xC7: nw = arg(0) != 0
            elif op == 0xC3: tr = arg(0); tr -= 256 if tr > 127 else 0
            elif op == 0xE1: tempo[0] = arg(1)
            elif op in (0xE0, 0xE3): arg(1)
            elif 0xB0 <= op <= 0xBD: pc += 1; arg(1)
            elif op == 0xFE: pc += 2
            elif op == 0xFF: return
            elif 0xC0 <= op <= 0xD6: arg(0)
            else: return
    run(0, 0, 0); return tempo[0], out


def inst(name, prog):          # (type, [(lo, hi, type, param10, war no)]) for one program of one bank
    bf, wars = SDAT.bank(SDAT.bank_no(name))
    ent = struct.unpack_from('<I', bf, 0x3c + prog * 4)[0]
    t, at = ent & 0xff, ent >> 8
    war_of = lambda prm: wars[struct.unpack_from('<H', prm, 2)[0]]
    if 1 <= t <= 5: p = bf[at:at + 10]; return t, [(0, 127, t, p, war_of(p))]
    if t == 16:
        lo, hi = bf[at], bf[at + 1]; r = []
        for k in range(lo, hi + 1):
            e = at + 2 + (k - lo) * 12; p = bf[e + 2:e + 12]; r.append((k, k, struct.unpack_from('<H', bf, e)[0], p, war_of(p)))
        return t, r
    if t == 17:
        r = []; lo = 0
        for j in range(8):
            if not bf[at + j]: break
            e = at + 8 + j * 12; p = bf[e + 2:e + 12]; r.append((lo, bf[at + j], struct.unpack_from('<H', bf, e)[0], p, war_of(p))); lo = bf[at + j] + 1
        return t, r
    raise ValueError((name, prog, t))
class Bank:                     # our bank: program -> instrument, its wave archives (4 at most) numbered for the app
    def __init__(self): self.wars = []; self.p = {}; self.src = []; self.keys = []
    def _slot(self, w):
        if w not in self.wars: self.wars.append(w)
        assert len(self.wars) <= 4, 'more than four wave archives: ' + str([SDAT.wars[x] for x in self.wars])
        return self.wars.index(w)
    def prm(self, p, w, **ed):  # a 10-byte param on our archive slot; ed: a, d, s, r, pan, key, tune (envelope etc.)
        b = bytearray(p); struct.pack_into('<H', b, 2, self._slot(w))
        for nm, off in (('key', 4), ('a', 5), ('d', 6), ('s', 7), ('r', 8), ('pan', 9)):
            if nm in ed: b[off] = ed[nm]
        return bytes(b)
    def add(self, prog, name, src):
        self.src.append((prog, SDAT.bank_no(name), src)); ed = {}; t, regs = inst(name, src); self.p[prog] = (t, [(lo, hi, rt, self.prm(p, w, **ed)) for lo, hi, rt, p, w in regs])
    def kit(self, prog, table): # {key: (bank, prog, key there, edits)}
        out = {}
        for k, (name, src, sk, ed) in table.items():
            t, regs = inst(name, src); self.keys.append((k, SDAT.bank_no(name), src, sk, ed['pan']))
            lo, hi, rt, p, w = next(r for r in regs if r[0] <= sk <= r[1])
            b = bytearray(self.prm(p, w, **ed)); 
            if 'key' not in ed: b[4] = max(0, min(127, b[4] + k - sk))   # so it sounds as sk does there
            out[k] = (rt, bytes(b))
        lo, hi = min(out), max(out); fill = next(iter(out.values()))
        self.p[prog] = (16, [(k, k) + out.get(k, fill) for k in range(lo, hi + 1)])
    def build(self):
        n = 128; body = bytearray(); ents = [0] * n; base = 0x3c + n * 4
        for p, (t, regs) in self.p.items():
            ents[p] = t | ((base + len(body)) << 8)
            if t <= 5: body += regs[0][3]
            elif t == 16: body += bytes([regs[0][0], regs[-1][1]]) + b''.join(struct.pack('<H', r[2]) + r[3] for r in regs)
            else: body += bytes([r[1] for r in regs]).ljust(8, b'\0') + b''.join(struct.pack('<H', r[2]) + r[3] for r in regs)
            while len(body) % 4: body.append(0)
        # the header's four archive links: 0x57 'W' in the top byte and the archive's number, for the app to fill in
        links = b''.join(struct.pack('<II', 0x57000000 | self.wars[i] if i < len(self.wars) else 0, 0) for i in range(4))
        data = links + struct.pack('<I', n) + b''.join(struct.pack('<I', e) for e in ents) + body
        size = 0x18 + len(data)
        return b'SBNK' + struct.pack('<HHIHH', 0xFEFF, 0x0100, size, 0x10, 1) + b'DATA' + struct.pack('<I', size - 0x10) + data
def varlen(v):
    out = [v & 0x7f]; v >>= 7
    while v: out.append(0x80 | (v & 0x7f)); v >>= 7
    return bytes(reversed(out))
def build_seq(tracks, tempo, loop_at, end):
    """tracks: objects with prog, vol, pan, prio, init (bytes), ev [(tick, key, vel, len)], ctl [(tick, bytes)]"""
    bodies = []
    for tr in tracks:
        b = bytearray([0xC7, 0, 0x81]) + varlen(tr.prog) + bytes([0xC6, tr.prio, 0xC1, tr.vol, 0xC0, tr.pan, 0xC5, 12, 0xC4, 0, 0xCA, 0]) + tr.init
        items = sorted([(t, 0, i, c) for i, (t, c) in enumerate(tr.ctl)] + [(t, 1, i, bytes([k, v]) + varlen(l)) for i, (t, k, v, l) in enumerate(sorted(tr.ev))])
        now = 0; label = None
        for t, _, _, c in items + [(end, 2, 0, b'')]:
            if label is None and t >= loop_at:
                if loop_at > now: b += b'\x80' + varlen(loop_at - now); now = loop_at
                label = len(b)
            if t > now: b += b'\x80' + varlen(t - now); now = t
            b += c
        bodies.append((b, label))
    n = len(tracks); assert n <= 16
    head = 3 + 5 * (n - 1) + 3; offs = []; at = head
    for b, _ in bodies: offs.append(at); at += len(b) + 4
    h = bytearray(b'\xFE' + struct.pack('<H', (1 << n) - 1))
    for i in range(1, n): h += bytes([0x93, i]) + struct.pack('<I', offs[i])[:3]
    h += b'\xE1' + struct.pack('<h', tempo)
    for i, (b, lab) in enumerate(bodies): h += b + b'\x94' + struct.pack('<I', offs[i] + lab)[:3]
    h += b'\xFF'
    while len(h) % 4: h.append(0)
    size = 0x1C + len(h)
    return b'SSEQ' + struct.pack('<HHIHH', 0xFEFF, 0x0100, size, 0x10, 1) + b'DATA' + struct.pack('<II', size - 0x10, 0x1C) + h
class Track:
    def __init__(self, name, prog, vol=100, pan=64, prio=64, lo=0, hi=127, init=b''):
        self.name, self.prog, self.vol, self.pan, self.prio, self.lo, self.hi, self.init = name, prog, vol, pan, prio, lo, hi, init
        self.ev = []; self.ctl = []

    def n(self, t, key, vel, ln, quoted=False):
        assert self.lo <= key <= self.hi, (self.name, key, t / BAR)
        self.ev.append((int(round(t)), key, max(1, min(127, int(vel))), max(1, int(round(ln))), quoted))


# ---- notes and chords -------------------------------------------------------------------------------------------
N = {'C': 0, 'D': 2, 'E': 4, 'F': 5, 'G': 7, 'A': 9, 'B': 11}
def pc(s): return (N[s[0]] + s.count('#') - s[1:].count('b')) % 12
def k(s): return 12 * (int(s[-1]) + 1) + N[s[0]] + s[1:-1].count('#') - s[1:-1].count('b')
def mel(s): return [(None if a == 'r' else k(a), float(d)) for a, d in (w.split(':') for w in s.replace('|', ' ').split())]
QUAL = {'': (0, 4, 7), '6': (0, 4, 7, 9), '7': (0, 4, 7, 10), 'maj7': (0, 4, 7, 11), 'm': (0, 3, 7), 'm7': (0, 3, 7, 10), 'm6': (0, 3, 7, 9),
        '9': (0, 4, 7, 10, 2), 'maj9': (0, 4, 7, 11, 2), 'm9': (0, 3, 7, 10, 2), 'dim7': (0, 3, 6, 9), 'sus': (0, 5, 7, 10), '69': (0, 4, 7, 9, 2),
        '7b9': (0, 4, 7, 10, 1), 'm7b5': (0, 3, 6, 10)}
def chord(c, tr=0):     # -> (bass pc, root pc, pcs in order of need: 3rd, 7th/6th, colour, 5th, root)
    main, _, bs = c.partition('/'); m = re.match(r'([A-G][#b]?)(.*)', main); r = pc(m[1]); q = QUAL[m[2]]
    pcs = [q[1]] + list(q[3:]) + [q[2], 0]
    return ((pc(bs) if bs else r) + tr) % 12, (r + tr) % 12, [(r + x + tr) % 12 for x in pcs]
def prog(s): return [b.split() for b in s.split('|')]          # bars of one or two chords
def voice(pcs, n, lo, last=None):   # n notes of a chord close together from about lo, moving least from the last ones
    best = None
    for base in range(lo - 4, lo + 6):
        v = sorted(base + ((p - base) % 12) for p in pcs[:n])
        cost = sum(abs(a - b) for a, b in zip(v, last)) if last and len(last) == n else abs(v[0] - lo)
        if best is None or cost + .3 * abs(v[0] - lo) < best[0]: best = (cost + .3 * abs(v[0] - lo), v)
    return best[1]

# ---- the band (all of it in the player's own cartridge) -----------------------------------------------------
B = Bank()
B.add(0, 'VSATHRETIC', 20); B.add(1, 'VSCLEAR', 2); B.add(2, 'VSCLEAR', 0); B.add(3, 'VSCLEAR', 1)
B.add(5, 'STAFFROLL', 54); B.add(6, 'VSATHRETIC', 19); B.add(7, 'VSMUTEKI', 13); B.add(8, 'VSMUTEKI', 15)
B.add(9, 'STAFFROLL', 25); B.add(10, 'VSMUTEKI', 14); B.add(11, 'DOLPIC', 36)
B.p[14] = (2, [(0, 127, 2, bytes([1, 0, 0, 0, 60, 127, 112, 70, 118, 64]), 0)])     # the DS's own square wave (a quarter pulse)
KICK, SNARE, RIM, GHOST, CLAP, TOM1, TOM2, TOM3, TOM4, HAT, OPEN, CRASH, RIDE, BRUSH, SHAKE, CONGA, WOODH, WOODL, BLOCK = range(36, 55)
B.kit(127, {KICK: ('VSATHRETIC', 127, 35, {'pan': 64}), SNARE: ('VSCLEAR', 127, 40, {'pan': 66}), RIM: ('VSATHRETIC', 127, 37, {'pan': 70}),
            GHOST: ('VSATHRETIC', 11, 38, {'pan': 66}), CLAP: ('VSATHRETIC', 11, 39, {'pan': 62}),
            TOM1: ('STAFFROLL', 127, 48, {'pan': 44}), TOM2: ('STAFFROLL', 127, 45, {'pan': 54}), TOM3: ('STAFFROLL', 127, 43, {'pan': 74}),
            TOM4: ('STAFFROLL', 127, 41, {'pan': 84}), HAT: ('VSATHRETIC', 4, 42, {'pan': 76}), OPEN: ('VSATHRETIC', 4, 46, {'pan': 76}),
            CRASH: ('VSATHRETIC', 5, 49, {'pan': 48}), RIDE: ('STAFFROLL', 5, 51, {'pan': 82}), BRUSH: ('VSATHRETIC', 11, 38, {'pan': 60}),
            SHAKE: ('STAFFROLL', 10, 94, {'pan': 40}), CONGA: ('STAFFROLL', 127, 71, {'pan': 38}), WOODH: ('STAFFROLL', 127, 83, {'pan': 90}),
            WOODL: ('STAFFROLL', 127, 76, {'pan': 86}), BLOCK: ('VSMUTEKI', 127, 82, {'pan': 90})})
VIB = lambda depth, delay: bytes([0xCC, 0, 0xCB, 28, 0xCD, 1, 0xCA, depth, 0xE0]) + struct.pack('<H', delay)
lead = Track('lead', 0, 116, 70, 72, 55, 86, VIB(9, 34));      br1 = Track('brass 1', 1, 120, 52, 70, 48, 84, VIB(8, 40))
br2 = Track('brass 2', 2, 106, 42, 62, 43, 79, bytes([0xC4, 0xFE]));                bari = Track('low brass', 2, 108, 84, 62, 31, 62, bytes([0xC4, 0xFE]))
bass = Track('bass', 3, 111, 64, 74, 26, 62);                 pno = Track('piano', 5, 102, 80, 60, 40, 91)
gtr = Track('guitar', 6, 94, 38, 58, 48, 79);                 mar = Track('marimba', 7, 104, 92, 58, 50, 88)
strs = Track('strings', 8, 98, 58, 60, 43, 91, VIB(5, 30) + bytes([0xC4, 1]));   fl = Track('flute', 9, 106, 88, 66, 55, 88, VIB(8, 30))
bell = Track('bell', 10, 96, 100, 56, 64, 98);                acc = Track('accordion', 11, 112, 54, 66, 50, 84, VIB(7, 24))
chip = Track('chip', 14, 66, 44, 55, 40, 96);                 dr = Track('drums', 127, 124, 64, 71); cy = Track('cymbals', 127, 100, 64, 52)
TR = [lead, br1, br2, bari, bass, pno, gtr, mar, strs, fl, bell, acc, chip, dr, cy]
def at(b, e=0): return b * BAR + e * E
def put(tk, b, notes, vel, tr=0, gap=2, hold=1.0, acc_=8):
    t = at(b); ks_ = [x + tr for x, _ in notes if x is not None]      # a whole phrase moves by octaves to where the part plays well
    while max(ks_) > tk.hi: tr -= 12; ks_ = [x - 12 for x in ks_]
    while min(ks_) < tk.lo and max(ks_) + 12 <= tk.hi: tr += 12; ks_ = [x + 12 for x in ks_]
    for key, d in notes:
        if key is not None:
            beat = (t % BAR) / E
            tk.n(t, key + tr, vel + (acc_ if beat % 4 == 0 else acc_ // 2 if beat != int(beat) or beat % 2 else 0), max(6, d * E * hold - gap))
        t += d * E
    return t
def ctl(tk, t, *b): tk.ctl.append((int(t), bytes(b)))
def swell(tk, t0, t1, a, b, n=8):
    for i in range(n + 1): ctl(tk, t0 + (t1 - t0) * i / n, 0xD5, int(a + (b - a) * i / n))
# ---- grooves -------------------------------------------------------------------------------------------------
def crash(b, e=0, v=104): cy.n(at(b, e), CRASH, v, 100)
def fill(b, e0, seq, v0=84):      # seq: drums, one a sixteenth from eighth e0
    dr.ev = [x for x in dr.ev if not (at(b, e0) <= x[0] < at(b + 1) and x[1] in (SNARE, GHOST, RIM, BRUSH, CLAP))]
    for i, d in enumerate(seq):
        if d is not None: dr.n(at(b, e0) + i * S, d, v0 + i * 34 // max(1, len(seq)), 14)
def g_dash(b, full=True):
    for i in range(4): dr.n(at(b, i * 2), KICK, 116 if i % 2 == 0 else 92, 16); dr.n(at(b, i * 2 + 1), SNARE if full else BRUSH, 78 if not full else (92 if i % 2 else 80), 14)
    for i in range(8): cy.n(at(b, i), HAT, 84 if i % 2 else 64, 12)
    if full: dr.n(at(b, 7.5), GHOST, 60, 10)
def g_funk(b, full=True):
    for e in (0, 1.5, 5, 6.5) if b % 2 else (0, 3, 5): dr.n(at(b, e), KICK, 118 if e == 0 else 98, 16)
    for e in (2, 6): dr.n(at(b, e), SNARE if full else RIM, 108, 20)
    for e in (2.5, 3.5, 7.5): dr.n(at(b, e), GHOST, 54, 8)
    for i in range(16): cy.n(at(b, i / 2), HAT, 84 if i % 4 == 0 else 62 if i % 2 == 0 else 46, 8)
# ---- accompaniment --------------------------------------------------------------------------------------------
def low(p, lo=28):  return lo + ((p - lo) % 12)
def half(cs, h): return cs[-1] if h and len(cs) > 1 else cs[0]
class V: last = {}
def comp(tk, b, cs, hits, n, lo, vel, ln, tr=0):       # hits: eighths
    for e in hits:
        v = voice(chord(half(cs, e >= 4), tr)[2], n, lo, V.last.get(tk.name)); V.last[tk.name] = v
        for x in v: tk.n(at(b, e), x, vel, ln * E - 2)
def pad(tk, b, cs, n, lo, vel, tr=0):
    hs = (0, 1) if len(cs) > 1 else (0,)
    for h in hs:
        v = voice(chord(cs[h], tr)[2], n, lo, V.last.get(tk.name)); V.last[tk.name] = v
        for x in v: tk.n(at(b, 4 * h), x, vel, (96 if len(cs) > 1 else BAR) - 4)

# ---- quoting the cartridge ------------------------------------------------------------------------------------
SONGS = {}; QUOTES = []; UNDERS = []; TEMPI = []
def grid(t, g):      # g: None as played; 'e' eighths; 's' sixteenths; 't' eighths and quarter triplets; 'x' eighths and eighth triplets
    if g is None: return t
    c = {'e': [round(t / 24) * 24], 's': [round(t / 12) * 12], 't': [round(t / 24) * 24, round(t / 32) * 32], 'x': [round(t / 24) * 24, round(t / 16) * 16]}[g]
    return min(c, key=lambda x: (abs(x - t), x % 24))
class Line(list): op = -1         # quoted notes, and which quote they came from
def quote(tks, b, song, part, frm, to, vel=None, tr=0, g=None, hold=1.0, pick='all', gap=2, e=0.0, bar=BAR, real=0):     # real: leave out notes shorter than this (the chip's little re-strikes)
    """the notes of `part` of `song` from bar `frm` to `to` (its own bars; fractions fine), at our bar b on tracks tks"""
    if song not in SONGS: SONGS[song] = read_song(song)[1]
    if isinstance(tks, (Track, tuple)): tks = [tks]
    a, z = frm * bar, to * bar; by = {}; out = []; tks = [x if isinstance(x, tuple) else (x, 0) for x in tks]
    QUOTES.append((song, part, frm, to, g, pick, real, gap, hold, vel or 0, at(b, e), [(TR.index(x), y + tr) for x, y in tks]))
    for t, kk, v, l, _ in SONGS[song][part]:
        q = grid(t, g)
        if a - .5 <= q < z - .5 and l >= real: by.setdefault(q, []).append((kk, v, l))
    ts = sorted(by)
    for i, t in enumerate(ts):
        ns = sorted(by[t], reverse=True); ns = ns[:1] if pick == 'top' else ns[1:] if pick == 'under' else ns
        nxt = ts[i + 1] if i + 1 < len(ts) else z
        for kk, v, l in ns: out.append((t - a, kk, v, min(l * hold, max(8, nxt - t - gap)) if pick == 'top' or hold > 1.2 else l * hold))
    for tk, o in tks:
        ks_ = [kk + tr + o for _, kk, _, _ in out]; sh = 0
        while max(ks_) + sh > tk.hi: sh -= 12
        while min(ks_) + sh < tk.lo and max(ks_) + sh + 12 <= tk.hi: sh += 12
        for (t, kk, v, l), x in zip(out, ks_):
            y = x + sh
            while y < tk.lo: y += 12
            tk.n(at(b, e) + t, y, min(124, (v * .35 + vel * .65) if vel else v), max(6, l), True)
    r = Line((t, kk + tr, l) for t, kk, v, l in out); r.op, r.tr = len(QUOTES) - 1, tr
    return r
def under(tks, b, line, chords, vel, up=0):     # block harmony under a quoted line: chord tones below each note
    UNDERS.append((line.op, up + line.tr, at(b), vel, [TR.index(x) for x in tks], [[sum(1 << p for p in set(chord(x)[2][:4])) for x in cs] for cs in chords]))
    for t, kk, l in line:
        kk += up; u = t + (16 if l > 26 else 2)                      # a note that leans over the bar line belongs to the next chord
        cs = chords[min(int(u // BAR), len(chords) - 1)]; c = cs[int(u % BAR * len(cs) // BAR)]
        pcs = chord(c)[2]; below = []; top = kk
        while top > 84: top -= 12
        for x in range(top - 3, top - 16, -1):
            if x % 12 in pcs[:4] and len(below) < len(tks) and all(abs(x - y) > 1 for y in below): below.append(x)
        for tk, x in zip(tks, below):
            while x > tk.hi: x -= 12
            if x >= tk.lo: tk.n(at(b) + t, x, vel, max(6, l * .9), True)
def tempo(b, v, e=0.0): TEMPI.append((at(b, e), v)); ctl(lead, at(b, e), 0xE1, v & 255, v >> 8)
def kicks(b, es, c, vel=110, lo=60, ln=.7):      # the band's hits
    for e in es:
        v = voice(chord(c)[2], 3, lo, V.last.get('kick')); V.last['kick'] = v
        br1.n(at(b, e), v[2], vel, ln * E); [br2.n(at(b, e), x, vel - 6, ln * E) for x in v[:2]]; bari.n(at(b, e), low(chord(c)[1], 36), vel - 4, ln * E)

# ============ INTRO, bars 0-3: the most famous opening there is, on the DS's own chip, then the whole band ==============
tempo(0, 168)
quote(chip, 0, 'TITLE', 0, 0, 2, 116, 12, 'e', .8); quote((bell, 24), 0, 'TITLE', 0, 0, 2, 64, 0, 'e', .8)
quote(bass, 0, 'TITLE', 2, 0, 2, 96, 0, 'e', .7)
o = quote([(br1, 12)], 2, 'TITLE', 0, 0, 2, 120, 0, 'e', .85)
under([br2, br2, bari], 2, o, prog('D9 | G7'), 108, up=12); quote([(fl, 24)], 2, 'TITLE', 0, 0, 2, 100, 0, 'e', .85); quote(bass, 2, 'TITLE', 2, 0, 2, 120, 0, 'e', .8)
for t, _, _ in o: dr.n(at(2) + t, KICK, 118, 16); dr.n(at(2) + t, SNARE, 100, 16); cy.n(at(2) + t, OPEN, 84, 20); comp(pno, 2 + int(t // BAR), ['D9'] if t < BAR else ['G7'], [(t % BAR) / E], 3, 60, 100, .8)
for i in range(16): cy.n(at(0, i), HAT, 48 + 2 * i, 10)
crash(2, v=114); crash(3); fill(1, 5, [SNARE, None, SNARE, SNARE, TOM1, TOM4], 84); fill(3, 5, [SNARE, SNARE, TOM1, TOM2, TOM3, TOM4], 90)

# ============ 1, bars 4-19: the overworld (C) ===========================================================================
S1 = 4
C1 = prog('C6 Em7 | F6 | C6 F6 | C6 G7') * 2 + prog('C6 | F6 | C6 | C6 G7 | C6 | F6 | Ab6 Bb6 | C6')
def g_world(b, full):       # a bright funk-samba under it
    for e in (0, 3, 4, 7): dr.n(at(b, e), KICK, 116 if e in (0, 4) else 92, 16)
    for e in (2, 6): dr.n(at(b, e), SNARE, 108 if full else 88, 20)
    for e in (3.5, 5.5): dr.n(at(b, e), GHOST, 58, 8)
    for i in range(16): cy.n(at(b, i / 2), SHAKE if i % 2 else HAT, 88 if i % 4 == 2 else 66 if i % 2 == 0 else 60, 10)
    for e in ((0, 3, 6) if b % 2 == 0 else (2, 4)): dr.n(at(b, e), WOODH, 70, 14)
    if full: cy.n(at(b, 7), OPEN, 80, 20)
for i, cs in enumerate(C1):
    b = S1 + i; full = i >= 4; g_world(b, full)
    if i in (1, 5):          # F, G, F sharp, F: the chords climb and slide back with the tune
        for e, c in ((1, 'F6'), (3, 'G6'), (5, 'F#6'), (6, 'F6')): comp(gtr, b, [c], (e,), 3, 58, 78, .7); full and comp(pno, b, [c], (e,), 3, 62, 72, .7)
    else:
        comp(gtr, b, cs, (1, 2.5, 4.5, 5.5, 7), 3, 58, 74, .5)
        if full: comp(pno, b, cs, (1, 3, 4.5, 7), 3, 62, 70, .6)
    if i >= 8: pad(strs, b, cs, 3, 64, 52)
quote([(chip, 24)], S1, 'TITLE', 0, 6, 10, 112, 0, 't', .85); quote([(fl, 24)], S1, 'TITLE', 0, 6, 10, 96, 0, 't', .9); quote([(mar, 12)], S1, 'TITLE', 0, 6, 10, 84, 0, 't', .8)
m = quote([(br1, 12)], S1 + 4, 'TITLE', 0, 16, 20, 124, 0, 't', .9); under([br2, br2, bari], S1 + 4, m, C1[4:8], 92, up=12); quote([(fl, 24), (lead, 12)], S1 + 4, 'TITLE', 0, 16, 20, 110, 0, 't', .9)
quote([(lead, 12), (acc, 12)], S1 + 8, 'TITLE', 0, 26, 30, 118, 0, 'e', .9); quote([(bell, 24)], S1 + 8, 'TITLE', 0, 26, 30, 66, 0, 'e', .8)
m = quote([(br1, 12)], S1 + 12, 'TITLE', 0, 30, 34, 124, 0, 'e', .92); under([br2, br2, bari], S1 + 12, m, C1[12:16], 92, up=12); quote([(fl, 24), (lead, 12)], S1 + 12, 'TITLE', 0, 30, 34, 116, 0, 'e', .9)
quote(bass, S1, 'TITLE', 2, 6, 10, 112, 0, 't', .9); quote(bass, S1 + 4, 'TITLE', 2, 16, 20, 114, 0, 't', .9); quote(bass, S1 + 8, 'TITLE', 2, 26, 33, 114, 0, 'e', .9)
kicks(S1 + 8, (0,), 'C6'); kicks(S1 + 10, (0,), 'C6'); kicks(S1 + 9, (0,), 'F6'); kicks(S1 + 15, (3, 4, 6), 'C6', 112)
for e, x in ((0, 36), (3, 36), (4, 36), (6, 31), (7, 35)): bass.n(at(S1 + 15, e), x, 118, 20)
put(pno, S1 + 11, mel('r:5 G4:.5 A4:.5 B4:.5 C5:.5 D5:.5 E5:.5'), 96, gap=0)
crash(S1); crash(S1 + 4); crash(S1 + 8); crash(S1 + 12); crash(S1 + 14, v=92)
fill(S1 + 3, 6, [SNARE, SNARE, TOM1, TOM3]); fill(S1 + 7, 5, [SNARE, None, SNARE, SNARE, TOM1, TOM4]); fill(S1 + 11, 6, [SNARE, SNARE, TOM1, TOM3]); fill(S1 + 15, 5, [SNARE, SNARE, TOM1, TOM2, TOM3, TOM4], 88)

# ============ 2, bars 20-31: the underground (C minor) ====================================================================
S2 = 20
for i in range(12):
    b = S2 + i
    if i < 8 or i == 11: g_funk(b, i >= 2)
    riff = i % 2 == 0 and i < 8
    if i % 2 == 1 and i < 8:           # the riff leaves a bar open: the band answers
        c = 'Cm9' if i < 4 else 'Fm9'
        kicks(b, (0, 1.5, 3), c, 108); comp(gtr, b, [c], (2, 3.5, 5, 6.5), 3, 60, 84, .4); comp(pno, b, [c], (0, 1.5, 3), 3, 60, 92, .6)
        r = 36 if i < 4 else 29
        for e, x in ((0, r), (1.5, r), (3, r + 12), (4.5, r + 7), (5.5, r + 10), (6.5, r + 12)): bass.n(at(b, e), x, 108, 14)
        strs.n(at(b), {1: 75, 3: 79, 5: 80, 7: 84}[i], 74, 4 * E)
    elif riff: comp(gtr, b, ['Cm7' if i < 4 else 'Fm7'], (6, 7), 3, 60, 76, .4)
quote([(bass, 0), (chip, 24)], S2, 'DUNGEON', 3, 20, 28, 116, 0, 'e', 1.0); quote([(mar, 24)], S2, 'DUNGEON', 3, 20, 28, 96, 0, 'e', .9); quote([(bari, 12)], S2 + 2, 'DUNGEON', 3, 22, 28, 104, 0, 'e', .9); quote([(br1, 24)], S2 + 4, 'DUNGEON', 3, 24, 28, 106, 0, 'e', .85)
quote([(bell, 36)], S2 + 2, 'DUNGEON', 3, 22, 28, 60, 0, 'e', .8)
quote([(bass, 0), (bari, 12), (br2, 12), (br1, 24), (pno, 24), (chip, 24)], S2 + 8, 'DUNGEON', 3, 28, 31, 116, 0, 'x', .92); quote([(strs, 36), (mar, 24)], S2 + 8, 'DUNGEON', 3, 28, 31, 96, 0, 'x', .95)
for i, es in ((8, (0, 2, 4, 6)), (9, (0, 2, 4, 6)), (10, (0, 1.333, 2.667, 4, 5.333, 6.667))):
    for e in es: dr.n(at(S2 + i, e), KICK, 112, 16); dr.n(at(S2 + i, e), TOM4 if e % 4 else SNARE, 92, 20); cy.n(at(S2 + i, e), OPEN, 80, 20)
crash(S2); crash(S2 + 4); crash(S2 + 8, v=112)
bass.n(at(S2 + 11), 36, 118, 60); kicks(S2 + 11, (0, 3), 'Cm9', 112); kicks(S2 + 11, (4,), 'A7', 116, ln=3); bass.n(at(S2 + 11, 4), 33, 120, 60); dr.n(at(S2 + 11, 4), KICK, 116, 16); swell(br1, at(S2 + 11, 4), at(S2 + 11, 6.9), 84, 127); swell(br2, at(S2 + 11, 4), at(S2 + 11, 6.9), 84, 127)
put(pno, S2 + 11, mel('r:4 A4:.5 C#5:.5 E5:.5 G5:.5 A5:.5 B5:.5 C#6:.5 E6:.5'), 100, gap=0); fill(S2 + 11, 5, [SNARE, SNARE, TOM1, TOM2, TOM3, TOM4], 88)

# ============ 3, bars 32-47: the slide (D) =================================================================================
S3 = 32
SL = prog('D6 | D6 | G6 | G#dim7 | D6/F# | F6 | Em7 | A7 | D6 | D#dim7 | Em7 | Bdim7/F | D6/F# Dm7/F | A7/E A7/D# | D6 Bm7 | Bb6 Ebmaj7')     # (the chords the slide has in the game)
for i, cs in enumerate(SL):
    b = S3 + i; full = i >= 8; g_dash(b, full)
    comp(pno, b, cs, (1, 3, 5, 7), 3, 60, 84, .6)
    if full: pad(strs, b, cs, 3, 64, 64)
quote([(gtr, 0)], S3, 'ATHRETIC', 3, 2, 18, 88); quote(bass, S3, 'ATHRETIC', 6, 2, 18, 112)
quote([(lead, 12)], S3, 'ATHRETIC', 0, 2, 18, 110, hold=.97); quote([(mar, 12)], S3, 'ATHRETIC', 0, 2, 10, 84, 0, 'e', .6)
m = quote([(br1, 0)], S3 + 8, 'ATHRETIC', 0, 10, 18, 106, hold=.95); under([br2, br2], S3 + 8, m, SL[8:], 90); quote([(fl, 12), (bell, 24)], S3 + 8, 'ATHRETIC', 0, 10, 18, 82, hold=.95)
for i in (3, 7): kicks(S3 + i, (5, 6, 7), SL[i][0], 100, ln=.5)
crash(S3); crash(S3 + 8); crash(S3 + 12, v=92); fill(S3 + 7, 6, [SNARE, SNARE, TOM2, TOM4]); fill(S3 + 15, 4, [SNARE, GHOST, SNARE, SNARE, TOM1, TOM2, TOM3, TOM4], 84)

# ============ 4, bars 48-69: Delfino Plaza (A), its lilt kept as the game plays it =============================================
S4 = 48; tempo(S4, 160); LILT = .66
VAMP = ['A6', 'A#dim7', 'Bm7', 'E7b9']                      # the four chords that go round under the hook, one a beat
DP = [['E7'], ['E7']] + [VAMP] * 3 + [['A6']] + [VAMP] * 3 + [['A6']] + prog('D6 | A6 | D6 | A6 | D6 | A6 F#7 | F6 | E7') + [VAMP] * 3 + [['A7']]
def g_plaza(b, full):       # a beach groove with the tune's lilt
    for e in (0, 3, 4, 7): dr.n(at(b, e), KICK, 114 if e in (0, 4) else 92, 16)
    for e in ((0, 3, 6) if b % 2 == 0 else (2, 4)): dr.n(at(b, e), WOODH, 76, 14)
    for i in range(8): cy.n(at(b, i), SHAKE, 84 if i % 2 else 62, 10); cy.n(at(b, i + LILT), SHAKE, 50, 8)
    for e, d in ((1, CONGA), (2 + LILT, CONGA), (5, CONGA), (6 + LILT, WOODL)): dr.n(at(b, e), d, 68, 14)
    for e in (2, 6): dr.n(at(b, e), SNARE if full else RIM, 108 if full else 84, 20)
    if full: dr.n(at(b, 3 + LILT), GHOST, 58, 10); dr.n(at(b, 7 + LILT), GHOST, 62, 10); [cy.n(at(b, e), OPEN if e == 7 else HAT, 78, 20) for e in (1, 3, 5, 7)]
def plaza(tks, part, f, t, at_, vel, **kw): return quote(tks, S4 + at_, 'DOLPIC', part, f, t, vel, **kw)
for i, cs in enumerate(DP):
    b = S4 + i; full = 6 <= i < 10 or i >= 14
    if i < 2: continue
    g_plaza(b, full)
    if len(cs) == 4:
        for q, c in enumerate(cs): comp(pno, b, [c], (2 * q + 1,), 3, 60, 76, .6)
    else: comp(pno, b, cs, (1, 3, 5, 7), 3, 60, 72, .6)
    if 10 <= i < 18: pad(strs, b, cs, 3, 60, 56)
plaza([(acc, 0), (fl, 12)], 4, 0, 1.9, 0, 112, hold=.95); plaza([(mar, 12)], 4, 0, 1, 0, 88)          # the run in
kicks(S4, (0,), 'E7', 108); kicks(S4 + 1, (0,), 'E7', 112, ln=1.5); bass.n(at(S4), 40, 114, 40); bass.n(at(S4 + 1), 28, 118, 60); dr.n(at(S4), KICK, 116, 16); dr.n(at(S4 + 1), KICK, 118, 16)
for i in range(16): cy.n(at(S4, i // 2 + (LILT if i % 2 else 0)), SHAKE, 44 + 3 * i, 8)
fill(S4 + 1, 4, [SNARE, None, SNARE, SNARE, CONGA, CONGA, TOM2, TOM4], 82)
for f, t, a in ((2, 10, 2), (10, 14, 6), (14, 22, 10), (38, 42, 18)):       # the game's own strumming and bass under each
    if a == 2: f = 6
    n = t - f; plaza([(gtr, 12)], 1, f, t, a, 86); plaza(bass, 0, f, t - (.5 if a == 18 else 0), a, 114)
plaza([(acc, 0), (mar, 12)], 3, 6, 10, 2, 114, hold=1.1); plaza([(fl, 12)], 3, 6, 10, 2, 90)                               # the hook
m = plaza([(br1, 0)], 3, 10, 14, 6, 120); under([br2, br2, bari], S4 + 6, m, DP[6:10], 90); plaza([(lead, 0), (acc, 0), (fl, 12)], 3, 10, 14, 6, 108, hold=1.1)
plaza([(lead, 0), (strs, 12)], 4, 14, 18, 10, 116); plaza([(acc, 0)], 4, 14, 18, 10, 96)                                # the second tune
m = plaza([(br1, 0)], 4, 18, 22, 14, 120); under([br2, br2], S4 + 14, m, DP[14:18], 88); plaza([(lead, 0), (fl, 12)], 4, 18, 22, 14, 110)
m = plaza([(br1, 0)], 3, 38, 42, 18, 124); under([br2, br2, bari], S4 + 18, m, DP[18:22], 96); plaza([(lead, 0), (acc, 0), (fl, 12), (strs, 12)], 3, 38, 42, 18, 114, hold=1.1); plaza([(mar, 12)], 3, 38, 42, 18, 90)
for i in (2, 6, 10, 14, 18): crash(S4 + i, v=112 if i in (6, 18) else 98)
fill(S4 + 5, 6, [SNARE, SNARE, TOM1, TOM3]); fill(S4 + 13, 6, [SNARE, SNARE, TOM2, TOM4]); fill(S4 + 17, 5, [SNARE, None, SNARE, SNARE, TOM1, TOM4])
kicks(S4 + 21, (4, 5, 6, 7), 'A7', 114, ln=.6); [bass.n(at(S4 + 21, e), 33, 118, 16) for e in (4, 5, 6, 7)]; fill(S4 + 21, 4, [SNARE, SNARE, SNARE, TOM1, TOM1, TOM2, TOM3, TOM4], 88)

# ============ 5, bars 70-81: star power (D minor), the invincibility riff with its big tune over it ===========================
S5 = S4 + 22; tempo(S5, 150)
STAR = [['Dm7'], ['Cmaj7']] * 6
def g_star(b, full):        # four on the floor, everything driving
    for e in (0, 2, 4, 6): dr.n(at(b, e), KICK, 120 if e == 0 else 108, 16)
    for e in (2, 6): dr.n(at(b, e), CLAP, 108, 20); dr.n(at(b, e), SNARE, 104 if full else 84, 20)
    for i in range(16): cy.n(at(b, i / 2), HAT if i % 4 != 2 else OPEN, 84 if i % 4 == 2 else 66 if i % 2 == 0 else 52, 10 if i % 4 != 2 else 16)
    if full: [dr.n(at(b, e), GHOST, 58, 8) for e in (3.5, 5.5, 7.5)]
def star(tks, part, f, t, at_, vel, **kw): return quote(tks, S5 + at_, 'MUTEKI', part, f, t, vel, g='s' if part < 2 else None, **kw)     # (the riff's chords are spread by a hair in the game: lined up here)
for i, cs in enumerate(STAR): g_star(S5 + i, i >= 2); (pad(strs, S5 + i, cs, 3, 60, 54) if i >= 6 else None)
star([(br1, 0), (lead, 0)], 0, 2, 4, 0, 122, hold=1.0, pick='top', real=3)                               # the riff out front first
star([(br2, 0)], 0, 2, 4, 0, 106, pick='under', real=3); star([(chip, 12)], 0, 2, 4, 0, 112, pick='top')
star([(pno, 0)], 0, 2, 14, 0, 74, real=3); star([(gtr, 0)], 0, 4, 14, 2, 86, real=3); star([(br2, 0)], 0, 4, 14, 2, 92, pick='under', real=3); star([(chip, 12)], 0, 4, 14, 2, 84, pick='top')
for i in range(0, 12, 2): star([(bell, 0)], 1, 0, 2, i, 70 if i < 2 else 58)                                             # the twinkling run, all the way through
star([(br1, 0), (lead, 0)], 2, 3, 14, 1, 124, hold=1.0); star([(fl, 0)], 2, 3, 14, 1, 104); star([(acc, 0)], 2, 8, 14, 6, 100)      # the tune
star(bass, 4, 2, 14, 0, 118); star([(bari, 12)], 4, 2, 14, 0, 96, hold=.7); star([(strs, 12)], 3, 4, 8, 2, 76); star([(mar, 12)], 3, 8, 14, 6, 84)
for i in (0, 2, 6, 10): crash(S5 + i, v=116 if i in (0, 2) else 100)
fill(S5 + 1, 6, [SNARE, SNARE, TOM1, TOM3]); fill(S5 + 5, 5, [SNARE, None, SNARE, SNARE, TOM1, TOM4]); fill(S5 + 9, 6, [SNARE, SNARE, TOM2, TOM4]); fill(S5 + 11, 5, [SNARE, SNARE, TOM1, TOM2, TOM3, TOM4], 86)
S6 = S5 + 12; tempo(S6, 138)                                     # the way out: G7, building, slowing into the finale
for i, c in enumerate(('G7',)):
    b = S6 + i
    for e in range(8): bass.n(at(b, e), 31, 104 + 2 * e, 18); dr.n(at(b, e), SNARE, 70 + 6 * e, 14); dr.n(at(b, e + .5), SNARE, 64 + 6 * e, 10)
    kicks(b, (0, 3, 4, 6), c, 112); pad(strs, b, [c], 3, 66, 96); dr.n(at(b), KICK, 118, 20); dr.n(at(b, 4), KICK, 118, 20)
    put(pno, b, mel('G4:.5 B4:.5 D5:.5 F5:.5 G5:.5 B5:.5 D6:.5 F6:.5'), 100, gap=0)
quote([(br1, 12), (fl, 12)], S6, 'CHIJOU', 1, 9.8, 10, 112, 0, None, .9, e=6.4); crash(S6)

# ============ 6, bars 83-98: Bob-omb Battlefield (C), the finale: its swing kept as the game plays it =========================
F0 = S6 + 1; tempo(F0, 124); SW = 13                     # its sixteenths lean: 13 + 11 ticks
BC = prog('C6 | F6 | C6/E Ebdim7 | Dm7 G7 | C6 C7 | F6 F#dim7 | C6/G G7 | C6 | F6 Em7 | Dm7 C6 | F6 Em7 | Dm7 C6 | F6 Em7 | Dm7 C6 | F6 Em7 | Dm7 C6')
def g_shuffle(b, full):
    for e in (0, 3, 4, 6.54): dr.n(at(b, e), KICK, 116 if e in (0, 4) else 92, 16)
    for e in (2, 6): dr.n(at(b, e), SNARE, 116, 20); dr.n(at(b, e), CLAP, 80, 20)
    for i in range(8):
        cy.n(at(b, i), RIDE if full else HAT, 90 if i % 2 == 0 else 72, 20); cy.n(at(b, i + SW / 24), HAT, 58, 8)
    for e in (1.54, 3.54, 4.54, 7.54): dr.n(at(b, e), GHOST, 56, 8)
for i, cs in enumerate(BC):
    b = F0 + i; full = i >= 8; g_shuffle(b, full); pad(strs, b, cs, 3, 66, 54 if not full else 62); comp(pno, b, cs, (1.54, 3.54, 5, 7.54), 3, 62, 74, .5)
quote(bass, F0, 'CHIJOU', 3, 10, 26, 118); quote([(gtr, 0)], F0, 'CHIJOU', 2, 10, 26, 92)
a, z = 10, 17.8
m = quote([(br1, 12)], F0, 'CHIJOU', 1, a, z, 120, 0, None, .92, 'top'); quote([(fl, 12), (lead, 12)], F0, 'CHIJOU', 1, a, z, 114, 0, None, .92, 'top'); quote([(chip, 24)], F0 + 4, 'CHIJOU', 1, 14, z, 72, 0, None, .8, 'top')
under([br2, br2, bari], F0, m, BC[:8], 92, up=12)
m = quote([(br1, 0)], F0 + 8 - .3, 'CHIJOU', 0, 17.7, 25.7, 120, 0, None, .95, 'top'); quote([(br2, 0)], F0 + 8 - .3, 'CHIJOU', 0, 17.7, 25.7, 106, 0, None, .95, 'under'); quote([(bari, -12)], F0 + 8 - .3, 'CHIJOU', 0, 17.7, 25.7, 96, 0, None, .95, 'under')
quote([(fl, 12), (lead, 12)], F0 + 8 - .3, 'CHIJOU', 0, 17.7, 25.7, 114, 0, None, .95, 'top'); quote([(acc, 0)], F0 + 12 - .1, 'CHIJOU', 0, 21.9, 25.7, 88, 0, None, .9)
for i, s in {9: 'r:4 C6:.5 D6:.5 E6:.5 G6:.5 C7:1', 11: 'r:4 C6:.5 D6:.5 E6:.5 G6:.5 C7:1', 13: 'r:4 G6:.5 E6:.5 D6:.5 C6:.5 E6:1'}.items(): put(bell, F0 + i, mel(s), 76)
for i in (0, 4, 8, 12): crash(F0 + i, v=112 if i % 8 == 0 else 96)
fill(F0 + 7, 5, [SNARE, None, SNARE, TOM1, TOM3, TOM4], 88); fill(F0 + 15, 4, [SNARE, SNARE, SNARE, TOM1, TOM1, TOM2, TOM3, TOM4], 84)

# ============ 7, bars 99-101: course clear! and round again ======================================================================
G0 = F0 + 16; tempo(G0, 130)
m = quote([(br1, 12), (fl, 12)], G0, 'CLEAR', 1, 0, 1, 122, 0, None, .95, 'top'); quote([(br2, 12)], G0, 'CLEAR', 1, 0, 1, 108, 0, None, .95, 'under'); quote([(lead, 12), (chip, 24)], G0, 'CLEAR', 1, 0, 1, 96, 0, None, .9, 'top')
quote([(br1, 12)], G0 + 1, 'CLEAR', 1, 1, 2, 118, 0, None, .8, 'top'); quote([(br2, 12), (strs, 12)], G0 + 1, 'CLEAR', 1, 1, 2, 104, 0, None, .8); quote(bass, G0, 'CLEAR', 3, 0, 2, 122); quote([(gtr, 0)], G0, 'CLEAR', 2, 0, 2, 104)
for t, _, _ in m: dr.n(at(G0) + t, KICK, 116, 16); dr.n(at(G0) + t, SNARE, 90, 14)
crash(G0, v=118); crash(G0 + 1, v=118); dr.n(at(G0 + 1), KICK, 122, 20)
for e in (2, 6): dr.n(at(G0 + 1, e), SNARE, 104, 20)
tempo(G0 + 2, 168); b = G0 + 2                  # a bar of G7 back into the overworld
for e, x in ((0, 31), (1, 31), (3, 31), (4, 33), (5, 35), (6, 31), (7, 35)): bass.n(at(b, e), x, 114, 20)
kicks(b, (0, 1, 3), 'G7', 112); kicks(b, (6,), 'G7', 116, ln=1.5); comp(pno, b, ['G7'], (0, 1, 3, 6), 3, 62, 96, .7)
for e in (0, 1, 3): dr.n(at(b, e), KICK, 114, 16); dr.n(at(b, e), SNARE, 90, 16)
fill(b, 4, [SNARE, None, SNARE, SNARE, TOM1, TOM2, TOM3, TOM4], 82); crash(b)
END_BAR = G0 + 3; LOOP_BAR = S1
for tk in (strs, fl, br1, br2): ctl(tk, at(LOOP_BAR), 0xD5, 127)


# ---- out --------------------------------------------------------------------------------------------------------
def finish():                     # each part once round, a note struck twice at once kept once: the louder, longer one
    for tk in TR:
        ded = {}
        for t, kk, v, l, _ in tk.ev:
            if t < at(END_BAR): ded[(t, kk)] = max(ded.get((t, kk), (0, 0)), (v, l))
        tk.done = [(t, kk, v, l) for (t, kk), (v, l) in sorted(ded.items())]
        tk.own = sorted({(t, kk, v, l) for t, kk, v, l, quoted in tk.ev if t < at(END_BAR) and not quoted})


def score():
    o = ['// The Mario medley\'s score (rt/battle_medley.cpp). Made by port/tools/battle_medley.py: change it there.',
         '// The tunes are not here: kQuotes says which stretch of which of the cartridge\'s songs each part plays.', '']
    c = lambda b: ', '.join(map(str, b))
    num = lambda x: repr(int(x)) if x == int(x) else repr(x)
    o += ['constexpr int kTempo = %d, kLoopAt = %d, kEndAt = %d;' % (TEMPO, at(LOOP_BAR), at(END_BAR)), '',
          '// the band: program, volume, pan, priority, lowest and highest key, then its set-up commands (how many, bytes)', 'constexpr Part kParts[] = {']
    o += ['    {%d, %d, %d, %d, %d, %d, %d, {%s}},   // %d %s' % (t.prog, t.vol, t.pan, t.prio, t.lo, t.hi, len(t.init), c(t.init), i, t.name) for i, t in enumerate(TR)]
    o += ['};', '// its instruments: our program, the cartridge\'s bank and the program there', 'constexpr Program kPrograms[] = {',
          '    ' + ', '.join('{%d, %d, %d}' % x for x in B.src) + '};', '// the DS\'s own square waves: our program, its ten bytes', 'constexpr Square kSquares[] = {',
          '    ' + ', '.join('{%d, {%s}}' % (p, c(r[0][3])) for p, (t, r) in B.p.items() if t == 2) + '};',
          '// the drum kit (program 127): our key, bank, program, key there, pan', 'constexpr Drum kDrums[] = {']
    o += ['    ' + ', '.join('{%s}' % c(x) for x in B.keys[i:i + 6]) + ',' for i in range(0, len(B.keys), 6)] + ['};']
    ts = []; q = []
    for song, part, a, z, g, pick, real, gap, hold, vel, t, tk in QUOTES:
        q.append("    {%d, %d, %s, %s, '%s', '%s', %d, %d, %s, %d, %s, %d, %d},   // %s" % (SDAT.song_no(song), part, num(a), num(z), g or '-', pick[0], real, gap, num(hold), vel, num(t), len(ts), len(tk), song)); ts += tk
    o += ['// who plays a quote: part, semitones up', 'constexpr Player kPlayers[] = {'] + ['    ' + ', '.join('{%d, %d}' % x for x in ts[i:i + 12]) + ',' for i in range(0, len(ts), 12)] + ['};']
    o += ['// the quotes: song, its part, from bar, to bar, lined up to (- as played, e eighths, s sixteenths, t and x with triplets), which',
          '// notes (all, top, under the top), shortest kept, gap, length, loudness (0 as played), at tick, players (first, how many)', 'constexpr Quote kQuotes[] = {'] + q + ['};']
    bars = []; u = []
    for op, up, t, vel, tk, ch in UNDERS:
        u.append('    {%d, %d, %s, %d, %d, {%s}, %d, %d},' % (op, up, num(t), vel, len(tk), c(tk), len(bars), len(ch))); bars += ch
    o += ['// block harmony under a quote: which one, semitones up, at tick, loudness, parts (how many, which), chords (first bar, bars)', 'constexpr Under kUnders[] = {'] + u + ['};']
    o += ['// a bar\'s chords: how many, each a bit a pitch class', 'constexpr Chords kChords[] = {'] + ['    ' + ', '.join('{%d, {%s}}' % (len(x), c(x)) for x in bars[i:i + 6]) + ',' for i in range(0, len(bars), 6)] + ['};']
    o += ['// tempo and loudness changes: part, tick, bytes (how many, which)', 'constexpr Control kControls[] = {']
    ct = ['{%d, %d, %d, {%s}}' % (i, t, len(b), c(b)) for i, tk in enumerate(TR) for t, b in tk.ctl]
    o += ['    ' + ', '.join(ct[i:i + 6]) + ',' for i in range(0, len(ct), 6)] + ['};', '// the arrangement\'s own notes: part, tick, key, loudness, length', 'constexpr Note kNotes[] = {']
    for i, tk in enumerate(TR):
        ns = ['{%d, %d, %d, %d, %d}' % ((i,) + x) for x in tk.own]; o += ['    // ' + tk.name] if ns else []
        o += ['    ' + ', '.join(ns[j:j + 8]) + ',' for j in range(0, len(ns), 8)]
    return '\n'.join(o + ['};', ''])


finish()
open(sys.argv[2], 'w').write(score())
print('battle_medley: %d of its own notes, %d quotes, %d harmonies' % (sum(len(t.own) for t in TR), len(QUOTES), len(UNDERS)))
if '--files' in sys.argv:
    out = sys.argv[sys.argv.index('--files') + 1]; os.makedirs(out, exist_ok=True)
    for t in TR: t.ev = t.done
    open(os.path.join(out, 'battle.sbnk'), 'wb').write(B.build())
    open(os.path.join(out, 'battle.sseq'), 'wb').write(build_seq(TR, TEMPO, at(LOOP_BAR), at(END_BAR)))

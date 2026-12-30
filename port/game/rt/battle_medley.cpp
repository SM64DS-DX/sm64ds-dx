// The Mario medley for VS Battle: the game's best-known tunes, for a bigger band. The score (battle_medley_score.inc,
// made by port/tools/battle_medley.py) holds the arrangement -- the band, the grooves, the chords, the fills -- and no
// tune: where one plays, it names a stretch of one of the cartridge's own songs. Here those are read from the player's
// cartridge, given to the parts that play them, and the whole written out as a song for the game's own sequence player.
#include "battle_medley.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <tuple>

#include "sound_archive.h"

namespace {
constexpr int kBar = 192;   // ticks a bar
constexpr int kDrumProgram = 127;

struct Part { int program, volume, pan, priority, low, high, setup_n; uint8_t setup[13]; };
struct Program { int program, bank, source; };
struct Square { int program; uint8_t bytes[10]; };
struct Drum { int key, bank, source, source_key, pan; };
struct Player { int part, up; };
struct Quote {
    int song, part;
    double from, to;             // its own bars
    char grid, pick;
    int shortest, gap;
    double hold;
    int loud;
    double at;                   // our tick
    int player, players;
};
struct Under { int quote, up; double at; int loud, parts_n; int parts[3]; int chord, bars; };
struct Chords { int n; uint16_t notes[4]; };
struct Control { int part, tick, n; uint8_t bytes[3]; };
struct Note { int part, tick, key, loud, length; };
#include "battle_medley_score.inc"
constexpr int kPartsN = static_cast<int>(std::size(kParts));

// ---- reading a song ---------------------------------------------------------------------------------------
struct Heard { int tick, key, loud, length; };
using Song = std::map<int, std::vector<Heard>>;   // by part

// One of the cartridge's sequences as notes, once round: a part ends where it would jump back to repeat.
class SongReader {
public:
    SongReader(const SoundArchive &a, uint32_t base, Song &out) : a_(a), base_(base), out_(out) {}
    void part(uint32_t pc, int tick, int slot, int depth = 0) {
        std::vector<Heard> &notes = out_[slot];
        struct Return { uint32_t pc; int loops; };
        std::vector<Return> stack;
        bool note_wait = true;
        int transpose = 0;
        for (int steps = 0; steps < 60000 && tick < kBar * 140; ++steps) {
            int op = byte(pc++), given = 0;
            if (op == 0xA2) op = byte(pc++);                                   // "if": taken as true
            if (op == 0xA0 || op == 0xA1) { given = op; op = byte(pc++); }     // the value from a random number, a variable
            enum Kind { Byte, Half, Long };
            auto value = [&](Kind kind) -> int {
                if (given == 0xA0) { pc += 4; return static_cast<int16_t>(half(pc - 4)); }
                if (given == 0xA1) { pc += 1; return 0; }
                if (kind == Byte) return byte(pc++);
                if (kind == Half) { pc += 2; return static_cast<int16_t>(half(pc - 2)); }
                int v = 0;
                for (int i = 0; i < 4; ++i) {
                    const int b = byte(pc++);
                    v = v << 7 | (b & 127);
                    if (!(b & 128)) break;
                }
                return v;
            };
            if (op < 0x80) {
                const int loud = byte(pc++), length = value(Long);
                notes.push_back({tick, op + transpose, loud, length});
                if (note_wait) tick += length;
            } else if (op == 0x80) tick += value(Long);                        // rest
            else if (op == 0x81) value(Long);                                  // program
            else if (op == 0x93) {                                             // another part starts here
                const int other = byte(pc);
                const uint32_t to = third(pc + 1);
                pc += 4;
                if (depth < 16) part(to, tick, other, depth + 1);
            } else if (op == 0x94) {                                           // jump
                const uint32_t to = third(pc);
                if (to < pc) return;
                pc = to;
            } else if (op == 0x95) { stack.push_back({pc + 3, 0}); pc = third(pc); }   // call
            else if (op == 0xFD) {                                             // return
                if (stack.empty()) return;
                pc = stack.back().pc;
                stack.pop_back();
            } else if (op == 0xD4) { const int n = value(Byte); stack.push_back({pc, n}); }   // loop
            else if (op == 0xFC) {
                if (stack.empty()) continue;
                if (stack.back().loops == 0) return;                           // (for ever)
                if (--stack.back().loops > 0) pc = stack.back().pc;
                else stack.pop_back();
            } else if (op == 0xC7) note_wait = value(Byte) != 0;
            else if (op == 0xC3) transpose = static_cast<int8_t>(value(Byte));
            else if (op == 0xE0 || op == 0xE1 || op == 0xE3) value(Half);
            else if (op >= 0xB0 && op <= 0xBD) { ++pc; value(Half); }          // variables
            else if (op == 0xFE) pc += 2;
            else if (op >= 0xC0 && op <= 0xD6) value(Byte);
            else return;                                                       // the end
        }
    }

private:
    int byte(uint32_t at) const { return static_cast<int>(a_.r8(base_ + at)); }
    int half(uint32_t at) const { return static_cast<int>(a_.r16(base_ + at)); }
    uint32_t third(uint32_t at) const { return a_.r16(base_ + at) | a_.r8(base_ + at + 2) << 16; }
    const SoundArchive &a_;
    uint32_t base_;
    Song &out_;
};

// ---- the arrangement ----------------------------------------------------------------------------------------
int to_int(double v) { return static_cast<int>(std::nearbyint(v)); }   // (halves to even, as the tool rounds)

int lined_up(int tick, char grid) {   // the nearest place on a quote's grid
    const auto near = [&](int step) { return to_int(static_cast<double>(tick) / step) * step; };
    int a, b;
    switch (grid) {
    case 'e': return near(24);
    case 's': return near(12);
    case 't': a = near(24), b = near(32); break;   // eighths, quarter triplets
    case 'x': a = near(24), b = near(16); break;   // eighths, eighth triplets
    default: return tick;
    }
    return std::make_pair(std::abs(b - tick), b % 24) < std::make_pair(std::abs(a - tick), a % 24) ? b : a;
}

struct Line { double tick; int key, loud; double length; };   // a quoted note, from the quote's start

class Arranger {
public:
    explicit Arranger(const SoundArchive &a) : a_(a) {}
    bool run() {
        for (const Note &n : kNotes) keep(n.part, n.tick, n.key, n.loud, n.length);
        std::vector<std::vector<Line>> lines;
        for (const Quote &q : kQuotes) {
            lines.push_back(read(q));
            if (lines.back().empty()) return false;
            for (int i = 0; i < q.players; ++i) play(q, kPlayers[q.player + i], lines.back());
        }
        for (const Under &u : kUnders) harmonise(u, lines[u.quote]);
        return true;
    }
    using Notes = std::map<std::pair<int, int>, std::pair<int, int>>;   // (tick, key) -> (loudness, length)
    const Notes &notes(int part) const { return notes_[part]; }

private:
    // a note struck twice at once is kept once: the louder, then the longer
    void keep(int part, int tick, int key, int loud, int length) {
        std::pair<int, int> &n = notes_[part][{tick, key}];
        n = std::max(n, {loud, length});
    }
    void add(int part, double tick, int key, double loud, double length) {
        if (tick = to_int(tick); tick < kEndAt)
            keep(part, static_cast<int>(tick), key, std::clamp(static_cast<int>(loud), 1, 127), std::max(1, to_int(length)));
    }
    std::vector<Line> read(const Quote &q) {
        if (!songs_.count(q.song)) {
            Song &s = songs_[q.song];
            if (const uint32_t f = a_.song(q.song)) SongReader(a_, f + a_.r32(f + 0x18), s).part(0, 0, 0);
        }
        const double from = q.from * kBar, to = q.to * kBar;
        std::map<int, std::vector<std::tuple<int, int, int>>> at;   // tick -> (key, loudness, length)
        for (const Heard &h : songs_[q.song][q.part])
            if (const int t = lined_up(h.tick, q.grid); from - .5 <= t && t < to - .5 && h.length >= q.shortest) at[t].push_back({h.key, h.loud, h.length});
        std::vector<Line> out;
        for (auto it = at.begin(); it != at.end(); ++it) {
            std::vector<std::tuple<int, int, int>> &ns = it->second;
            std::sort(ns.rbegin(), ns.rend());                      // the highest first
            const double next = std::next(it) == at.end() ? to : std::next(it)->first;
            const size_t first = q.pick == 'u' ? 1 : 0, last = q.pick == 't' ? 1 : ns.size();
            for (size_t i = first; i < last; ++i) {
                const auto [key, loud, length] = ns[i];
                double l = length * q.hold;
                if (q.pick == 't' || q.hold > 1.2) l = std::min(l, std::max(8.0, next - it->first - q.gap));
                out.push_back({it->first - from, key, loud, l});
            }
        }
        return out;
    }
    void play(const Quote &q, const Player &p, const std::vector<Line> &line) {   // moved by octaves to where the part plays well
        const Part &part = kParts[p.part];
        int high = -999, low = 999;
        for (const Line &n : line) { high = std::max(high, n.key + p.up); low = std::min(low, n.key + p.up); }
        int up = p.up;
        while (high > part.high) { high -= 12; low -= 12; up -= 12; }
        while (low < part.low && high + 12 <= part.high) { high += 12; low += 12; up += 12; }
        for (const Line &n : line) {
            int key = n.key + up;
            while (key < part.low) key += 12;
            add(p.part, q.at + n.tick, key, std::min(124.0, q.loud ? n.loud * .35 + q.loud * .65 : n.loud), std::max(6.0, n.length));
        }
    }
    void harmonise(const Under &u, const std::vector<Line> &line) {   // chord notes below each note of the tune, one a part
        for (const Line &n : line) {
            const double t = n.tick + (n.length > 26 ? 16 : 2);     // a note that leans over the bar line belongs to the next chord
            const Chords &bar = kChords[u.chord + std::min(static_cast<int>(t / kBar), u.bars - 1)];
            const uint16_t chord = bar.notes[static_cast<int>(std::fmod(t, kBar) * bar.n / kBar)];
            int top = n.key + u.up;
            while (top > 84) top -= 12;
            int found[3], k = 0;
            for (int x = top - 3; x > top - 16 && k < u.parts_n; --x)
                if ((chord >> (x % 12) & 1) && (!k || found[k - 1] - x > 1)) found[k++] = x;
            for (int i = 0; i < k; ++i) {
                int x = found[i];
                while (x > kParts[u.parts[i]].high) x -= 12;
                if (x >= kParts[u.parts[i]].low) add(u.parts[i], u.at + n.tick, x, u.loud, std::max(6.0, n.length * .9));
            }
        }
    }
    const SoundArchive &a_;
    std::map<int, Song> songs_;
    Notes notes_[kPartsN];
};

// ---- writing it out ------------------------------------------------------------------------------------------
using Bytes = std::vector<uint8_t>;
void put(Bytes &o, std::initializer_list<int> v) { for (int b : v) o.push_back(static_cast<uint8_t>(b)); }
void put_n(Bytes &o, uint32_t v, int n) { for (int i = 0; i < n; ++i) o.push_back(static_cast<uint8_t>(v >> 8 * i)); }
void put_long(Bytes &o, uint32_t v) {   // seven bits a byte, the high ones first
    int n = 1;
    while (n < 5 && v >> 7 * n) ++n;
    while (n--) o.push_back(static_cast<uint8_t>((v >> 7 * n & 127) | (n ? 128 : 0)));
}
Bytes file(const char *magic, Bytes data, uint32_t start) {   // an SSEQ or SBNK: one DATA block (start: where a song's begins)
    while (data.size() % 4) data.push_back(0);
    const uint32_t size = 0x18 + (start ? 4 : 0) + static_cast<uint32_t>(data.size());
    Bytes o(magic, magic + 4);
    put(o, {0xFF, 0xFE, 0, 1});
    put_n(o, size, 4);
    put(o, {0x10, 0, 1, 0, 'D', 'A', 'T', 'A'});
    put_n(o, size - 0x10, 4);
    if (start) put_n(o, start, 4);
    o.insert(o.end(), data.begin(), data.end());
    return o;
}
Bytes write_song(const Arranger &arr) {
    Bytes bodies[kPartsN];
    uint32_t loops[kPartsN];
    for (int p = 0; p < kPartsN; ++p) {
        const Part &part = kParts[p];
        Bytes &b = bodies[p];
        put(b, {0xC7, 0, 0x81});
        put_long(b, part.program);
        put(b, {0xC6, part.priority, 0xC1, part.volume, 0xC0, part.pan, 0xC5, 12, 0xC4, 0, 0xCA, 0});
        b.insert(b.end(), part.setup, part.setup + part.setup_n);
        int now = 0;
        bool looped = false;
        const auto wait_to = [&](int tick) {
            if (tick > now) { b.push_back(0x80); put_long(b, tick - now); now = tick; }
        };
        const auto go = [&](int tick) {
            if (!looped && tick >= kLoopAt) { wait_to(kLoopAt); loops[p] = static_cast<uint32_t>(b.size()); looped = true; }
            wait_to(tick);
        };
        std::vector<const Control *> controls;
        for (const Control &c : kControls) if (c.part == p) controls.push_back(&c);
        std::stable_sort(controls.begin(), controls.end(), [](const Control *x, const Control *y) { return x->tick < y->tick; });
        size_t c = 0;
        const auto controls_to = [&](int tick) {   // (before the notes of the same tick)
            for (; c < controls.size() && controls[c]->tick <= tick; ++c) { go(controls[c]->tick); b.insert(b.end(), controls[c]->bytes, controls[c]->bytes + controls[c]->n); }
        };
        for (const auto &[at, n] : arr.notes(p)) {
            controls_to(at.first);
            go(at.first);
            put(b, {at.second, n.first});
            put_long(b, n.second);
        }
        controls_to(kEndAt);
        go(kEndAt);
    }
    Bytes o;
    put(o, {0xFE});
    put_n(o, (1u << kPartsN) - 1, 2);
    uint32_t at = 3 + 5 * (kPartsN - 1) + 3, starts[kPartsN];
    for (int p = 0; p < kPartsN; ++p) { starts[p] = at; at += static_cast<uint32_t>(bodies[p].size()) + 4; }
    for (int p = 1; p < kPartsN; ++p) { put(o, {0x93, p}); put_n(o, starts[p], 3); }
    put(o, {0xE1});
    put_n(o, kTempo, 2);
    for (int p = 0; p < kPartsN; ++p) {
        o.insert(o.end(), bodies[p].begin(), bodies[p].end());
        put(o, {0x94});
        put_n(o, starts[p] + loops[p], 3);
    }
    put(o, {0xFF});
    return file("SSEQ", o, 0x1C);
}

// ---- the instruments ---------------------------------------------------------------------------------------------
class BankWriter {
public:
    BankWriter(const SoundArchive &a, int (&waves)[4]) : a_(a), waves_(waves) {}
    bool run(Bytes &out) {
        Bytes body;
        uint32_t entries[128] = {};
        const auto start = [&](int program, int type) { entries[program] = type | static_cast<uint32_t>(0x3C + sizeof entries + body.size()) << 8; };
        const auto end = [&] { while (body.size() % 4) body.push_back(0); };
        for (const Program &p : kPrograms) {
            int type;
            std::vector<Region> regions;
            if (!instrument(p.bank, p.source, type, regions)) return false;
            start(p.program, type);
            if (type == 16) put(body, {regions.front().low, regions.back().high});
            else if (type == 17) for (size_t i = 0; i < 8; ++i) put(body, {i < regions.size() ? regions[i].high : 0});
            for (Region &r : regions) {
                if (!link(r)) return false;
                if (type >= 16) put_n(body, r.type, 2);
                body.insert(body.end(), r.bytes, r.bytes + 10);
            }
            end();
        }
        for (const Square &s : kSquares) { start(s.program, 2); body.insert(body.end(), s.bytes, s.bytes + 10); end(); }
        start(kDrumProgram, 16);
        put(body, {std::begin(kDrums)->key, std::prev(std::end(kDrums))->key});   // (one after another, no key left out)
        for (const Drum &d : kDrums) {
            int type;
            std::vector<Region> regions;
            if (!instrument(d.bank, d.source, type, regions)) return false;
            const auto r = std::find_if(regions.begin(), regions.end(), [&](const Region &x) { return x.low <= d.source_key && d.source_key <= x.high; });
            if (r == regions.end() || !link(*r)) return false;
            r->bytes[4] = static_cast<uint8_t>(std::clamp(r->bytes[4] + d.key - d.source_key, 0, 127));   // sounding as it does there
            r->bytes[9] = static_cast<uint8_t>(d.pan);
            put_n(body, r->type, 2);
            body.insert(body.end(), r->bytes, r->bytes + 10);
        }
        end();
        Bytes data(32, 0);   // (the links to the wave archives: battle_music.cpp fills them in)
        put_n(data, 128, 4);
        for (uint32_t e : entries) put_n(data, e, 4);
        data.insert(data.end(), body.begin(), body.end());
        out = file("SBNK", data, 0);
        return true;
    }

private:
    struct Region { int low, high, type; uint8_t bytes[10]; int waves; };   // an instrument's keys low-high: one sound
    bool instrument(int bank_no, int program, int &type, std::vector<Region> &out) const {
        const uint32_t f = a_.bank(bank_no);
        if (!f) return false;
        const uint32_t e = a_.r32(f + 0x3C + program * 4), at = f + (e >> 8);
        type = static_cast<int>(e & 0xFF);
        const auto region = [&](int low, int high, int kind, uint32_t from) {
            Region r{low, high, kind, {}, 0};
            for (int i = 0; i < 10; ++i) r.bytes[i] = static_cast<uint8_t>(a_.r8(from + i));
            r.waves = static_cast<int>(a_.bank_waves(bank_no, r.bytes[2] | r.bytes[3] << 8));
            out.push_back(r);
        };
        if (type >= 1 && type <= 5) region(0, 127, type, at);
        else if (type == 16) {          // a sound a key
            const int low = a_.r8(at), high = a_.r8(at + 1);
            for (int k = low; k <= high; ++k) region(k, k, a_.r16(at + 2 + (k - low) * 12), at + 4 + (k - low) * 12);
        } else if (type == 17) {        // up to eight stretches of keys
            for (int i = 0, low = 0; i < 8 && a_.r8(at + i); ++i) {
                const int high = a_.r8(at + i);
                region(low, high, a_.r16(at + 8 + i * 12), at + 10 + i * 12);
                low = high + 1;
            }
        }
        return !out.empty();
    }
    bool link(Region &r) {   // its wave archive, as one of our bank's four
        for (int i = 0; i < 4; ++i) {
            if (waves_[i] < 0) waves_[i] = r.waves;
            if (waves_[i] == r.waves) { r.bytes[2] = static_cast<uint8_t>(i); r.bytes[3] = 0; return true; }
        }
        return false;
    }
    const SoundArchive &a_;
    int (&waves_)[4];
};
}   // namespace

bool battle_medley_build(const SoundArchive &sounds, BattleMedley &out) {
    out = {};
    Arranger arranger(sounds);
    if (!arranger.run() || !BankWriter(sounds, out.waves).run(out.bank)) return false;
    out.seq = write_song(arranger);
    return true;
}

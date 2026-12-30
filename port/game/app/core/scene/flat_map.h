// Flat hash tables the scene build keeps between pictures.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

// the rounded models' and the scenery's corner tables were hash maps of one allocation a corner, rebuilt every
// picture (~1 ms of Whomp's Fortress's CPU). reset(n): room for n entries
template <class V> struct FlatMap {
    std::vector<uint64_t> key;
    std::vector<uint32_t> stamp;
    std::vector<V> val;
    uint32_t gen = 0;
    size_t mask = 0, count = 0;
    void reset(size_t n) {
        size_t cap = 16;
        while (cap < n * 2) cap <<= 1;
        if (key.size() < cap) { key.assign(cap, 0); stamp.assign(cap, 0); val.resize(cap); gen = 0; }
        mask = key.size() - 1;
        if (++gen == 0) { std::fill(stamp.begin(), stamp.end(), 0u); gen = 1; }
        count = 0;
    }
    size_t home(uint64_t k) const { return (size_t)((k * 0x9E3779B97F4A7C15ull) >> 17) & mask; }
    V *find(uint64_t k) {
        for (size_t i = home(k);; i = (i + 1) & mask) {
            if (stamp[i] != gen) return nullptr;
            if (key[i] == k) return &val[i];
        }
    }
    V &get(uint64_t k) {   // (added as V{} if not there)
        for (size_t i = home(k);; i = (i + 1) & mask) {
            if (stamp[i] != gen) { stamp[i] = gen; key[i] = k; val[i] = V{}; ++count; return val[i]; }
            if (key[i] == k) return val[i];
        }
    }
    void put_new(uint64_t k, const V &v) {   // (as a map's emplace: the first one put stays)
        for (size_t i = home(k);; i = (i + 1) & mask) {
            if (stamp[i] != gen) { stamp[i] = gen; key[i] = k; val[i] = v; ++count; return; }
            if (key[i] == k) return;
        }
    }
    bool empty() const { return count == 0; }
    template <class F> void each(F &&f) { for (size_t i = 0; i <= mask && count; ++i) if (stamp[i] == gen) f(val[i]); }
};
// Indices grouped by a 32-bit id (0: left out), each id's run ascending: one array and a FlatMap of runs -- the in-between's
// identity tables were node-per-entry hash maps built each DS step (~0.4 ms in Whomp's Fortress)
struct IdSpan {   // (C++17: no std::span)
    const uint32_t *b = nullptr; size_t n = 0;
    IdSpan() = default;
    IdSpan(const uint32_t *p, size_t c) : b(p), n(c) {}
    const uint32_t *begin() const { return b; }
    const uint32_t *end() const { return b + n; }
    size_t size() const { return n; }
    uint32_t operator[](size_t i) const { return b[i]; }
};
struct IdIndex {
    struct Run { uint32_t id, begin, n; };
    FlatMap<Run> runs;
    std::vector<uint32_t> idx;
    template <class F> void build(size_t n, F &&id_of) {
        runs.reset(n);
        size_t total = 0;
        for (size_t i = 0; i < n; ++i) if (const uint32_t id = id_of(i)) { Run &r = runs.get(id); r.id = id; ++r.n; ++total; }
        uint32_t at = 0;
        runs.each([&](Run &r) { r.begin = at; at += r.n; r.n = 0; });
        idx.resize(total);
        for (size_t i = 0; i < n; ++i) if (const uint32_t id = id_of(i)) { Run &r = *runs.find(id); idx[r.begin + r.n++] = (uint32_t)i; }
    }
    IdSpan range(uint32_t id) {
        const Run *r = runs.find(id);
        return r ? IdSpan(idx.data() + r->begin, r->n) : IdSpan{};
    }
    template <class F> void each(F &&f) { runs.each([&](Run &r) { f(r.id, IdSpan(idx.data() + r.begin, r.n)); }); }
};

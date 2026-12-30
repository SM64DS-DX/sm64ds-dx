"""Synthetic check of the split views' void measure.

Runs the real countVoid + measureVoid bodies from renderer/metal/pass3d.mm (at a git revision, or the working file) on
controlled rectangles, two renderers -- player 1's picture (part 0) and a split part drawn as player 2 -- and prints what
each camera is handed. Usage: void_views.py <repo root> [<rev>|WORK]
"""
import re, subprocess, sys, tempfile
from pathlib import Path

repo = Path(sys.argv[1]).resolve()
rev = sys.argv[2] if len(sys.argv) > 2 else 'WORK'
app = repo / 'port/game/app'
rel = 'port/game/app/renderer/metal/pass3d.mm'
src = (repo / rel).read_text() if rev == 'WORK' else subprocess.check_output(['git', '-C', str(repo), 'show', f'{rev}:{rel}'], text=True)

def body(name):
    b = src.split(f'- (void){name} {{', 1)[1].split('\n}\n', 1)[0]
    return b.replace('[self countVoid]', 'countVoid()')

per_camera = 'g_view_void_l[' in body('measureVoid')
glob = ('uint32_t g_view_void_l[4], g_view_void_r[4];' if per_camera else 'uint32_t g_view_void_l, g_view_void_r;')
code = r'''
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "renderer/shader_types.h"
using shader_types::V3;
struct Batch { uint32_t first, nverts; int ifirst; uint32_t count; };
struct Patch { size_t slot; V3 c[3]; };
struct Scene {
    std::vector<V3> verts; std::vector<Patch> patches; std::vector<Batch> batches; std::vector<uint32_t> indices;
    bool view_indoors_here = true;
    size_t vert_count() const { return verts.size(); }
    const V3 &vert_at(size_t i) const { return verts[i]; }
};
struct Header { bool play = true, in_painting = false, cutscene = false; unsigned frame = 0; };
bool g_view_indoors = true;
''' + glob + r'''
struct View {
    int _split_index = 0, _void_seen = 0, _void_owner = 0;
    Scene _fs; Header _hp; bool _void_paint = false, _void_counted = false;
    struct VoidCount { bool wanted = false; int el = 0, er = 0, ml = 0, mr = 0; } _void_n;
    void countVoid() {''' + body('countVoid') + r'''
    }
    void measureVoid() {''' + body('measureVoid') + r'''
    }
    void rects(std::vector<std::array<float, 2>> rs) {   // full-height bands in clip x
        _fs.verts.clear();
        for (auto r : rs) for (int j : {0, 1, 2, 1, 3, 2}) { V3 v{}; v.clip[0] = j % 2 ? r[1] : r[0]; v.clip[1] = j / 2 ? -1.f : 1.f; v.clip[3] = 1; _fs.verts.push_back(v); }
    }
};
#if PER_CAMERA
#define P1 g_view_void_l[0], g_view_void_r[0]
#define P2 g_view_void_l[1], g_view_void_r[1]
#define SHOW(t) std::printf("%-58s player 1's camera (%u,%u)  player 2's camera (%u,%u)\n", t, P1, P2)
#else
#define SHOW(t) std::printf("%-58s every camera (%u,%u)\n", t, g_view_void_l, g_view_void_r)
#endif
int main() {
    View a, b; b._split_index = 1; b._void_owner = 1;
    const std::vector<std::array<float, 2>> clear = {{-1.5f, 1.5f}}, gapL = {{-0.5f, 1.5f}}, gapR = {{-1.5f, 0.5f}};
    const std::vector<std::array<float, 2>> softL = {{-1.5f, -1.0f}, {-0.5f, 1.5f}};   // (a gap the band past the edge does not confirm: 2 pictures)
    a.rects(gapL); b.rects(clear);
    a.measureVoid(); SHOW("1. lead left gap"); b.measureVoid(); SHOW("   then a clear part 2");
    a.rects(gapL); b.rects(gapR);
    a.measureVoid(); b.measureVoid(); SHOW("2. lead left gap, part 2 right gap (lead first)");
    b.measureVoid(); a.measureVoid(); SHOW("   the same, part 2 first");
    View c, d; d._split_index = 1; d._void_owner = 1;
    c.rects(softL); d.rects(clear);
    for (int f = 1; f <= 4; ++f) { c.measureVoid(); d.measureVoid(); char t[80]; std::snprintf(t, sizeof t, "3. still lead, soft left gap; part 2 clear, picture %d", f); SHOW(t); }
    View e, g; g._split_index = 1; g._void_owner = 1;
    e.rects(softL);
    const std::vector<std::array<float, 2>> turn[4] = {clear, gapR, clear, gapL};
    for (int f = 1; f <= 6; ++f) { g.rects(turn[f % 4]); e.measureVoid(); g.measureVoid(); char t[80]; std::snprintf(t, sizeof t, "4. still lead, soft left gap; part 2 turning, picture %d", f); SHOW(t); }
}
'''
with tempfile.TemporaryDirectory() as td:
    f = Path(td) / 't.cpp'; f.write_text(code); out = Path(td) / 'run'
    subprocess.run(['clang++', '-std=c++17', '-O1', f'-DPER_CAMERA={int(per_camera)}', '-I', str(app), str(f), '-o', str(out)], check=True)
    print(f'pass3d.mm at {rev}: ' + ('per-camera voids' if per_camera else 'one shared pair'), flush=True)
    subprocess.run([str(out)], check=True)

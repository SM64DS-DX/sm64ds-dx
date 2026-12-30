// The game's own 3D models, read from the player's ROM and drawn on the processor: for 2D pictures the DS drew from
// pre-rendered sprites (a minigame's Wario), drawn live from the model instead (core/scene/mg_figures). A port of
// texture_tools/bmd_render.py, the offline renderer the figures' poses were picked and fitted with: the same file
// reading, the same bone sums (row vectors, v @ M), the same view and the same lighting, so a pose fitted there draws
// the same here. Portable C++.
//
//   ROM     the NitroFS file system (header 0x40 FNT, 0x48 FAT), a NARC's inside one ("ARCHIVE/arc0.narc:data/..."),
//           "LZ77"-headed files unpacked (LZ10)
//   BMD     bones (0x40 each), display lists (packed GX commands), materials, textures (formats 1-7)
//   BCA     bone animations: 9 channels a bone (scale xyz, rotation xyz, offset xyz)
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace models {

// a file of the ROM named by SM64DS_ROM: "data/player/W_wait.bca", or one inside a NARC of it
// ("ARCHIVE/arc0.narc:data/player/wario_model.bmd"); unpacked when it is LZ77. False: no ROM, no such file
bool rom_file(const std::string &path, std::vector<uint8_t> &out);
// a file packed without the "LZ77" word (the 2D graphics: LZ10 as it is), unpacked in place; false: not one, unchanged
bool unpack_lz10(std::vector<uint8_t> &f);
// the first of several places that has it (a model's animations live in arc0 or the ROM's own data/player)
bool rom_file_any(const std::vector<std::string> &paths, std::vector<uint8_t> &out);
// the ROM's main program (ARM9), unpacked (its backwards LZ), as it lies in memory from `base` (0x02004000): the game's
// own tables the port's running game keeps out of reach (its data lives in the recompiled game's memory)
bool rom_arm9(std::vector<uint8_t> &out, uint32_t &base);

using M4 = std::array<double, 16>;   // row-major, row vectors: v' = [v, 1] @ M (bmd_render's numpy)
M4 m4_identity();
M4 m4_mul(const M4 &a, const M4 &b);   // a @ b

struct Anim {   // a BCA, every channel expanded to a value a frame (bmd_render.load_bca)
    int bones = 0, frames = 0;
    std::vector<float> v;   // [bone][channel 0-8][frame]: sx sy sz (scale), rx ry rz (radians), tx ty tz
    float at(int bone, int ch, int f) const { return v[((size_t)bone * 9 + ch) * frames + f]; }
};
bool load_anim(const std::vector<uint8_t> &b, Anim &out);

struct Material {
    std::string name;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;   // w x h x 4, straight alpha (empty: untextured, white)
    bool rs = false, rt = false, fs = false, ft = false;   // repeat s/t, mirrored repeat s/t
    bool tsrt = false;
    float ss = 1, st = 1, ts = 0, tt = 0;   // the texture matrix: scale, then offset (in textures)
    uint32_t polyattr = 0, difamb = 0x7FFF, specemi = 0;   // the DS's polygon attributes (lights: bits 0-3), diffuse/ambient, specular/emission
    float gain[3] = {1, 1, 1};   // its picture's colours times these (r, g, b) as drawn -- its pack art still found by rgba
    uint64_t art = 0;              // (not 0: pack art of its own first, at the picture's key with this mixed in; else the picture's)
};

struct Vertex { float pos[3], nrm[3], uv[2], col[3]; int bone; };   // pos, nrm: the bone's own space
struct Tri { int mat; Vertex v[3]; };

struct Bone {
    std::string name;
    int parent = -1;
    double sc[3], rot[3], tr[3];   // rest: scale, rotation (radians), offset
    bool bill = false;             // a billboard (flags at 0x3C, bit 0): its pieces face the camera, as the DS draws them
};

// a bone's extra turn and move for a pose (bmd_render.pose's extra): degrees, model units
struct Extra { std::string bone; double rot[3] = {0, 0, 0}, tr[3] = {0, 0, 0}; };

// a bone's own transform as a pose leaves it, before its parent's: scale, rotation (3 x 3, rows as M4's), offset
struct Local { double sc[3], r[9], tr[3]; };
// two poses' own transforms mixed (w 0: a, 1: b): scale and offset straight, each rotation the shortest turn between
void blend_locals(const std::vector<Local> &a, const std::vector<Local> &b, double w, std::vector<Local> &out);

struct Model {
    int shift = 0;
    std::vector<Bone> bones;
    std::vector<Material> mats;
    std::vector<Tri> tris;   // every triangle, each vertex with its bone (posed by world[bone])
    std::vector<M4> world;   // the last pose's: each bone's model matrix (the scale shift included)
    std::vector<uint8_t> raw;   // (the BMD as loaded: its other textures, the ones a pattern animation swaps in)
    bool load(const std::vector<uint8_t> &bmd);
    int bone(const std::string &name) const;
    // a texture the model carries, by name (a face a .btp swaps in: "face_2"), decoded into a copy of material `like`
    // (its repeat and polygon settings kept); its palette as bmd_textures pairs one: <name>_pl, <name>, the only one,
    // else the longest shared prefix. False: no such texture
    bool texture(const std::string &name, const Material &like, Material &out) const;
    // re-pose: the rest pose, or ANIM's FRAME (a fraction blends the two either side, wrapping), plus EXTRAs
    void pose(const Anim *anim, double frame, const std::vector<Extra> &extras);
    // pose() in two halves: each bone's own transform for that pose, then the world from them (a blend between)
    void locals(const Anim *anim, double frame, const std::vector<Extra> &extras, std::vector<Local> &out) const;
    void pose_locals(const std::vector<Local> &l);
    // a pose's own transforms mirrored, left for right (a figure playing its animation with the other hand: the coin
    // game's Wario pumps his left fist): each "_l" bone takes its "_r" pair's and the reverse, the middle bones their
    // own, each reflected through the body's middle -- the model's mirror image moving, the view not flipped, so easing
    // into and out of it is a turn of the bones, never a flip of the picture. Found from the rest pose: every bone's
    // place must be its pair's mirrored (the model's side axis, each bone's own); false (l unchanged) where it is not
    bool mirror_locals(std::vector<Local> &l);
    int mirror_state = 0;   // (0 not looked at, 1 a mirror image, -1 not)
    std::vector<int> mirror_pair;
    std::vector<std::array<double, 3>> mirror_sign;   // (each bone's own frame's reflection: its side axis -1)
    std::array<double, 3> mirror_side{};            // (the model's)
    // a low-poly model rounded for a big picture (the minigames' Boo, 58 triangles across a quarter of the screen): the
    // triangles of materials `round` Loop-subdivided `levels` times (their corners welded where one bone holds them at
    // one place; each hole -- where an arm or the tail sits -- closed first with a fan to its middle, so the shape
    // rounds as one ball under them), grown back to their old mean size (Loop shrinks a shape), their normals the new
    // surface's; every other triangle's
    // corners moved as the nearest rounded corner was (an arm stays on the body, the teeth in the mouth); the
    // triangles of `soft` share their normals at each corner (a cone shaded round). Texture coordinates and colours
    // follow each triangle's own corners. `patches`: in a rounded material, a loose group of triangles (not joined to its
    // main shape, under a quarter its size -- eyes, a mouth, buttons laid over a ball) is not rounded itself (it would
    // shrink) but kept as high over the new surface as every other triangle
    void smooth(const std::vector<std::string> &round, int levels, const std::vector<std::string> &soft, bool patches = false);
    // each triangle bent as a PN triangle (its corners where they were, its edges curved by their normals) and cut into
    // level x level: rounded as the levels' own models are drawn, the shape and its pictures kept. Corner normals: the mean
    // of those meeting there within 40 degrees; an edge one triangle has stays straight; one across two bones is left flat
    void curve(int level);
};

// Models seen orthographically: each vertex v (posed, in model space) at
//   x = ax + kx * (R v).x,  y = ay + k * (R v).y   (kx = -k mirrored),  z = (R v).z (toward the viewer)
// R the view (bmd_render.view_matrix(yaw, pitch, roll): y down). For a renderer to draw (the GPU's figure pass): the
// triangles, 3 vertices each, their normals in the view (mirrored with the picture, so its light is too), their texture
// coordinates as fractions of the texture (its matrix applied), the materials numbered across the models in order.
struct View {
    double yaw = 0, pitch = 0, roll = 0;
    double ax = 0, ay = 0, k = 1;
    bool mirror = false;
    double xs = 1;   // (its width only, 0-1: a figure turning into its mirror image passes edge on)
    double persp = 0, piv[3] = {0, 0, 0};   // (perspective: the camera so many model units from the model's point piv; 0 none)
};
// (baked: >= 0, the vertex's light worked out by the figures -- Wiggler's spots, which take the ball's painted shading --
// and its triangle drawn unlit with it; < 0, lit as its material says)
struct MeshVert { float x, y, z, nx, ny, nz, u, v, r, g, b; int mat; float baked = -1.0f; };
void project(const std::vector<const Model *> &ms, const View &v, std::vector<MeshVert> &out);
// a bone's origin (plus off, in its own space) as project places it: x, y the screen's DS pixels, z toward the viewer
// (model units, as MeshVert::z); false: no such bone
bool bone_point(const Model &m, int bone, const View &v, const double off[3], double out[3]);

}  // namespace models

// The game's 3D textures (frame_upload.h): each known by its content (cached by key and size; the pack keys on content
// alone), drawn from the pack or as decoded, and what the scene build should know of it -- a fence's posts, grass, what
// it is made of, its holes.
#include "renderer/metal/frame_upload.h"

#include "core/scene/moving_pictures.h"

namespace {
// (the pack's material data, g_materials ... g_leaves: core/pack/pack.h)
// The fences: a flat strip with a picture of posts and rails, repeated along it. Drawn
// instead as solid posts and rails (Renderer::emitFence), read from the picture: a post
// is a run of columns mostly opaque (its pointed top is not), a rail a run of rows opaque
// right across. A texture with neither (a solid one) stays flat.
const std::unordered_set<uint64_t> g_fences = {
    0x815c10c153c610e1ull,   // the castle grounds (mc_fence)
    0x67f181c810badcf2ull,   // the versus castle (vmc_fence)
    0x3a98669cfd77a7a7ull,   // Jolly Roger Bay (j_saku01)
    0x27d41937b29e21ffull,   // Whomp's Fortress (n_bk_saku01)
    0x282251f74fbb227bull, 0x4f461fa89fcbd87bull, 0xa954d6d8413b4161ull, 0xdbbba12f0ccd6017ull,
    0xebe65af498d485caull, 0xf114b01268d8ab5dull, 0xf4c1f5741b3e078bull, 0x211ab1e22733e973ull,   // the other saku / fence textures
    0x2a64666d470097ebull,   // the castle's balustrade (castle_1f tesuri): turned balusters under a round handrail
};
// Wrought railings (flat bar in a picture on a flat card): given real depth -- the card
// drawn as stacked layers through its thickness (eye units), the inner ones darker, so
// seen at an angle the picture's bars and scrolls have solid edges; head on it is as it was
const std::unordered_map<uint64_t, float> g_thick = {
    {0x6748d7d0c6846a87ull, 0.9f},   // Cool, Cool Mountain's railing (tesuri)
    {0x869a1bae4a4d7bb0ull, 0.9f},   // ... its broken stretch (tesuri_koware)
    {0xd6ccdbad69292e3bull, 0.9f},   // Rainbow Ride's (tesuri)
};
const std::unordered_map<uint64_t, TreeLook> g_trees = {
    {0x5b7067b4e3414f48ull, {0.78f, true, {0.62f, 0.74f, 0.12f}}},    // round: Bob-omb Battlefield's (main_tree_cmp4)
    {0xfb9c8f6c0c984315ull, {0.78f, true, {0.12f, 0.64f, 0.10f}}},    // round: the castle grounds' (castle_tree_cmp4)
    {0xaf9eec32a0a84a94ull, {0.84f, true, {-1, 0, 0}}},              // spiky (toge_tree)
    {0xc0393e43080a8145ull, {0.58f, true, {-1, 0, 0}}},              // palm (yashi_tree): the fronds
    {0xbe9a76ebbdd6b8e9ull, {0.84f, false, {-1, 0, 0}}},             // snowy (yuki_tree): heavy with snow, it bends only
};

// a picture's solid texels' mean colour, 0-1 (false: none solid)
bool mean_colour(const uint32_t *argb, uint32_t w, uint32_t h, std::array<float, 3> &out) {
    double sum[3] = {0, 0, 0};
    size_t n = 0;
    for (uint32_t q = 0; q < w * h; ++q) {
        if ((argb[q] >> 24) < 0x80) continue;
        sum[0] += (argb[q] >> 16) & 0xFF; sum[1] += (argb[q] >> 8) & 0xFF; sum[2] += argb[q] & 0xFF;
        ++n;
    }
    if (n) out = {(float)(sum[0] / n / 255), (float)(sum[1] / n / 255), (float)(sum[2] / n / 255)};
    return n != 0;
}
// ... of its grass part alone, by the map that says where it is grass (false: none)
bool grass_colour(const uint32_t *argb, uint32_t w, uint32_t h, const scene::Grass::GrassMask &gm, std::array<float, 3> &out) {
    double gs[3] = {0, 0, 0};
    size_t gn = 0;
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t c = argb[y * w + x];
            if ((c >> 24) < 0x80 || gm.a[(size_t)(y * gm.mh / h) * gm.mw + x * gm.mw / w] < 128) continue;
            gs[0] += (c >> 16) & 0xFF; gs[1] += (c >> 8) & 0xFF; gs[2] += c & 0xFF;
            ++gn;
        }
    if (gn) out = {(float)(gs[0] / gn / 255), (float)(gs[1] / gn / 255), (float)(gs[2] / gn / 255)};
    return gn != 0;
}

// Where a part-grass texture is grass, read from its own picture: green, or yellow-green with little blue (the sand,
// bricks and rock beside it are redder, its sky and stone bluer). Within 3% of the HD pack's hand-made maps.
scene::Grass::GrassMask grass_from_picture(const uint32_t *argb, uint32_t w, uint32_t h) {
    scene::Grass::GrassMask gm{w, h, w, h, std::vector<uint8_t>((size_t)w * h)};
    for (size_t q = 0; q < gm.a.size(); ++q) {
        const float r = (argb[q] >> 16) & 0xFF, g = (argb[q] >> 8) & 0xFF, b = argb[q] & 0xFF;
        const bool green = g > r && b < 0.8f * g, yellow_green = g > 0.92f * r && b < 0.42f * g;
        gm.a[q] = (argb[q] >> 24) >= 0x80 && (green || yellow_green) ? 255 : 0;
    }
    return gm;
}

// SM64DS_GRASS_KEYTRACE=key: why a grass texture grows or not
bool grass_traced(uint64_t key) {
    static const uint64_t gkt = std::getenv("SM64DS_GRASS_KEYTRACE") ? std::strtoull(std::getenv("SM64DS_GRASS_KEYTRACE"), nullptr, 16) : 0;
    return gkt && ((key ^ gkt) & 0xFFFFFFFFFFFFull) == 0;
}

const char *const kFormats[8] = {"none", "A3I5", "PAL4", "PAL16", "PAL256", "CMPR4x4", "A5I3", "DIRECT"};

// SM64DS_TEX_LOG=file: for the pack's makers, every 3D texture drawn, once per area
void log_texture(const char *lp, const HiresPresent *hp, const HiresTex &x, uint64_t key, uint64_t ckey) {
    static FILE *lf = std::fopen(lp, "w");
    static std::unordered_set<uint64_t> logged;
    if (lf && logged.insert(ckey ^ ((uint64_t)hp->sublevel * 0x9E3779B97F4A7C15ull)).second) {
        static bool head = (std::fprintf(lf, "key\tsize\tformat\tpack\tsublevel\tframe\n"), true);
        (void)head;
        const bool hit = g_pack.find(key, x.w, x.h) != nullptr;
        std::fprintf(lf, "%016llx\t%ux%u\t%s\t%s\t%d\t%u\t%08x\n", (unsigned long long)key, x.w, x.h,
                     kFormats[(x.teximage >> 26) & 7], hit ? "hit" : "miss", (int)hp->sublevel, hp->frame, x.teximage);
        std::fflush(lf);
    }
}

// SM64DS_DUMP_MISSES=dir: for the pack's makers, <key>.png as hashed (RGBA, native size) + misses.tsv: key, size, format, palette
void dump_miss(const char *dir, const HiresPresent *hp, const HiresTex &x, const uint32_t *argb, uint64_t key) {
    char path[1024];
    std::snprintf(path, sizeof path, "%s/%016llx.png", dir, (unsigned long long)key);
    write_rgba_png(path, argb, x.w, x.h);
    std::snprintf(path, sizeof path, "%s/misses.tsv", dir);
    if (FILE *f = std::fopen(path, "a")) {
        const uint32_t ti = x.teximage, fmt = (ti >> 26) & 7;
        const uint32_t step = fmt == 2 ? 8 : 16;   // PLTT_BASE units
        std::fprintf(f, "%016llx\t%ux%u\t%s\tcolor0_transparent=%u\tteximage=%08x\tvram_tex_offset=%05x"
                        "\tpltt_base=%04x\tvram_pltt_offset=%05x\tframe=%u\n",
                     (unsigned long long)key, x.w, x.h, kFormats[fmt], (ti >> 29) & 1, ti, (ti & 0xFFFF) * 8,
                     x.pltt_base & 0x1FFF, (x.pltt_base & 0x1FFF) * step, hp->frame);
        std::fclose(f);
    }
}
}  // namespace

@implementation GameRenderer (UploadTextures)

// the pack switched on or off, or grown
- (void)refreshPacks:(const FrameUpload &)pic {
    const HiresPresent *hp = pic.hp;
    const bool lead = pic.lead;
    if (hp->tex_generation != _tex_generation) { _key_by_addr.clear(); _tex_generation = hp->tex_generation; }
    if (_pack_rebuild) {   // the pack switched on or off (togglePack): every texture again, from it or not
        _pack_rebuild = false;
        _tex_by_key.clear();
        _mat_by_key.clear();
        _key_by_addr.clear();
        _fs.grass.grass_masks.clear();
        _fs.grass.grass_tex.clear();
        _fs.grass.drop_store();
    }
    if (const char *pt = std::getenv("SM64DS_PACK_TOGGLE")) {   // debugging: "f1,f2,...": the pack off / on at those frames (as the menu does)
        for (const char *q = pt; q && *q;) {
            char *e = nullptr;
            if (lead && (uint32_t)std::strtoul(q, &e, 10) == hp->frame) { g_set.texpack = !g_set.texpack; [self togglePack]; }
            q = (e && *e == ',') ? e + 1 : nullptr;
        }
    }
    // (the other players' renderers follow player 1's: uploadViews, before they build)
    if (lead && _pack_on && plat::now() - _pack_checked > 2.0) {   // a pack still being made grows
        _pack_checked = plat::now();
        if (g_pack.load()) { [self dropPackCaches]; ++g_pack_gen; }
        // the 2D tile packs, rebuilt: the generation first, so this renderer loads them fresh (loadUiPack copies the
        // shared atlases while the generation matches -- before, player 1 kept the old art, the others took the new)
        if (g_ui.changed() || g_uip.changed()) { ++g_ui_gen; [self loadUiPack]; }
    }
}

// What the scene build should know of a texture by its picture and the pack's lists: key its content's, ckey its content
// and size's (the drawn key). Returns its material class
- (int)learnTexture:(const HiresTex &)x pixels:(const uint32_t *)argb key:(uint64_t)key drawn:(uint64_t)ckey {
    if (g_fences.count(key) && !_fs.fence_by_key.count(ckey)) _fs.fence_by_key[ckey] = scene::read_fence(key, argb, x.w, x.h);
    std::array<float, 3> mean;
    if (g_hedge.count(key) && !_fs.hedge_tex.count(ckey) && mean_colour(argb, x.w, x.h, mean)) _fs.hedge_tex[ckey] = mean;   // for its leaves
    if (grass_traced(key))
        std::fprintf(stderr, "grasskey %u: %016llx (drawn %016llx) grass %d, part-grass %d, mask in %d, listed as grass %d\n", _hp.frame,
                     (unsigned long long)key, (unsigned long long)ckey, (int)g_grass.count(key), (int)g_grass_mask.count(key),
                     (int)_fs.grass.grass_masks.count(ckey), (int)_fs.grass.grass_tex.count(ckey));
    // a grass texture: its mean colour, for the blades (a part-grass one only once its mask is in: its grass part's)
    if (g_grass.count(key) && !_fs.grass.grass_tex.count(ckey) && (!g_grass_mask.count(key) || _fs.grass.grass_masks.count(ckey))) {
        if (mean_colour(argb, x.w, x.h, mean)) _fs.grass.grass_tex[ckey] = mean;
        auto gm = _fs.grass.grass_masks.find(ckey);
        if (gm != _fs.grass.grass_masks.end() && grass_colour(argb, x.w, x.h, gm->second, mean)) _fs.grass.grass_tex[ckey] = mean;
    }
    // the class always (the G-buffer and ray tracer use it); its effects only when on
    auto mt = g_materials.find(key);
    int material = mt == g_materials.end() ? 0 : mt->second;
    auto rt = g_roughness.find(key);
    if (rt != g_roughness.end()) _rough_by_key[ckey] = rt->second;
    if (g_soft.count(key)) _fs.soft_keys.insert(ckey);
    if (g_seabed.count(key)) _fs.seabed_keys.insert(ckey);
    if (g_player_tex.count(key)) _fs.player_keys.insert(ckey);
    if (g_leaves.count(key)) _fs.leaf_keys.insert(ckey);
    if (auto gt = g_trees.find(key); gt != g_trees.end()) _fs.tree_keys[ckey] = gt->second;
    if (auto gk = g_thick.find(key); gk != g_thick.end()) _fs.thick_keys[ckey] = gk->second;
    auto wt = g_water.find(key);
    if (wt != g_water.end()) {
        _water_by_key[ckey] = wt->second;
        if (!material) material = 3;   // the pack's water is water (its pipeline, its reflections)
    }
    return material;
}

// What a texture's own pixels say, the first time it is met: its mean colour, its holes
- (void)readTexels:(const HiresTex &)x pixels:(const uint32_t *)argb drawn:(uint64_t)ckey {
    uint32_t clear = 0;
    for (uint32_t q = 0; q < x.w * x.h; ++q) clear += (argb[q] >> 24) < 0x80;
    {   // its mean colour, for reflections of it the picture cannot show
        uint64_t sum[3] = {0, 0, 0}, n = 0;
        for (uint32_t q = 0; q < x.w * x.h; ++q)
            if ((argb[q] >> 24) >= 0x80) { sum[0] += (argb[q] >> 16) & 0xFF; sum[1] += (argb[q] >> 8) & 0xFF; sum[2] += argb[q] & 0xFF; ++n; }
        _fs.tex_avg[ckey] = n ? (uint32_t)((sum[0] / n) << 16 | (sum[1] / n) << 8 | (sum[2] / n)) : 0x808080u;
    }
    _tex_cutout[ckey] = clear > 0;
    if (const uint32_t fmt = (x.teximage >> 26) & 7; fmt == 1 || fmt == 6) {   // (soft alpha: A3I5, A5I3)
        // clear along one edge and solid along the one across from it: a glow's fade (open_batch)
        auto apart = [&](uint32_t n, auto first, auto last) {
            uint32_t far = 0;
            for (uint32_t q = 0; q < n; ++q) far += std::abs((int)(argb[first(q)] >> 24) - (int)(argb[last(q)] >> 24)) > 100;
            return far * 10 >= n * 9;
        };
        const uint32_t w = x.w, h = x.h;
        const uint32_t ways = (apart(h, [&](uint32_t q) { return q * w; }, [&](uint32_t q) { return q * w + w - 1; }) ? 1u : 0u) |
                              (apart(w, [](uint32_t q) { return q; }, [&](uint32_t q) { return (h - 1) * w + q; }) ? 2u : 0u);
        if (ways) _fs.fade_edges[ckey] = ways;
    }
    {   // a 1-bit alpha on the DS (no A3I5 / A5I3 grades: clouds, smoke and water keep their soft alpha):
        // every texel either clear or solid in the DS's own picture
        const uint32_t fmt = (x.teximage >> 26) & 7;
        bool binary = fmt != 1 && fmt != 6;
        for (uint32_t q = 0; binary && q < x.w * x.h; ++q) { const uint32_t a = argb[q] >> 24; binary = a == 0 || a == 0xFF; }
        _tex_binary_alpha[ckey] = binary && clear > 0;
    }
    // mostly see-through (a fence, leaves, a grille): its holes would cast solid
    // shadow, so it is left out of the ray tracer; a model with a few clear texels
    // (a character's sheet) stays in, or its shadow comes out full of holes
    _fs.tex_sieve[ckey] = clear * 10 > x.w * x.h;
    if (_fs.tex_sieve[ckey]) {
        SolidMask &sm = _fs.tex_solid[ckey];
        sm.w = x.w; sm.h = x.h;
        sm.on.resize((size_t)sm.w * sm.h);
        for (uint32_t q = 0; q < sm.w * sm.h; ++q) sm.on[q] = (argb[q] >> 24) >= 0x80;
    }
}

// The pack's material map of a texture (RGBA as stored: data, not colour), if it has one
- (void)loadMaterials:(const PackEntry &)pe texture:(const HiresTex &)x pixels:(const uint32_t *)argb key:(uint64_t)key drawn:(uint64_t)ckey
              fresh:(std::vector<id<MTLTexture>> &)fresh {
    std::vector<uint8_t> mp;
    uint32_t mw = 0, mh = 0;
    static const bool no_maps = std::getenv("SM64DS_NO_MAT_MAPS") != nullptr;
    // a trial map (SM64DS_MAT_TRY=folder of <key>.png): replaces the pack's and is read as
    // materials per texel, so a new character map can be tried without touching the pack
    static const char *try_dir = std::getenv("SM64DS_MAT_TRY");
    std::string mat_file = pe.mat;
    bool per_texel = g_matid.count(key) > 0;
    if (try_dir) {
        char nm[32];
        std::snprintf(nm, sizeof nm, "/%016llx.png", (unsigned long long)key);
        const std::string f = std::string(try_dir) + nm;
        if (FILE *t = std::fopen(f.c_str(), "rb")) { std::fclose(t); mat_file = f; per_texel = true; }
    }
    if (grass_traced(key))   // its material map as loaded
        std::fprintf(stderr, "grasskey %u: %016llx loads, map '%s'\n", _hp.frame, (unsigned long long)key, mat_file.c_str());
    if (no_maps || mat_file.empty() || !load_png_raw(mat_file, mp, mw, mh)) {
        if (!pe.mat.empty()) std::fprintf(stderr, "sm64ds: texture pack: cannot read %s\n", pe.mat.c_str());
        return;
    }
    if (per_texel) _fs.matid_keys.insert(ckey);
    MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                  width:mw height:mh mipmapped:YES];
    id<MTLTexture> mt = [_device newTextureWithDescriptor:md];
    [mt replaceRegion:MTLRegionMake2D(0, 0, mw, mh) mipmapLevel:0 withBytes:mp.data() bytesPerRow:mw * 4];
    _mat_by_key[ckey] = mt;
    fresh.push_back(mt);
    if (!g_grass_mask.count(key)) return;
    // a part-grass texture: where it is grass, for the blades
    scene::Grass::GrassMask gm{x.w, x.h, mw, mh, std::vector<uint8_t>((size_t)mw * mh)};
    for (size_t q = 0; q < gm.a.size(); ++q) gm.a[q] = mp[q * 4 + 3];
    [self partGrass:std::move(gm) texture:x pixels:argb key:key drawn:ckey];
}

- (void)partGrass:(scene::Grass::GrassMask)gm texture:(const HiresTex &)x pixels:(const uint32_t *)argb key:(uint64_t)key drawn:(uint64_t)ckey {
    // its colour from the grass part alone, and listed as grass now: learnTexture runs before this map
    // is read, and a texture is met only once -- every part-grass texture grew no blades at all (mc_road's
    // green strip by the castle grounds' paths bare)
    std::array<float, 3> mean;
    const bool grown = grass_colour(argb, x.w, x.h, gm, mean);
    _fs.grass.grass_masks[ckey] = std::move(gm);
    _fs.grass.grass_tex.erase(ckey);
    if (grown && g_grass.count(key)) _fs.grass.grass_tex[ckey] = mean;
}

// The texture as it is drawn: the pack's picture, or the game's own
- (id<MTLTexture>)loadTexture:(const HiresTex &)x pixels:(const uint32_t *)argb key:(uint64_t)key drawn:(uint64_t)ckey
                        fresh:(std::vector<id<MTLTexture>> &)fresh {
    std::vector<uint32_t> px;
    uint32_t w = x.w, h = x.h;
    const PackEntry *pe = _pack_on ? g_pack.find(key, w, h) : nullptr;
    if (pe && load_png_premultiplied(pe->file, px, w, h)) {
        ++_pack_hits;
        [self loadMaterials:*pe texture:x pixels:argb key:key drawn:ckey fresh:fresh];
        if (_tex_cutout[ckey]) smooth_cutout(px, w, h, w / std::max(1u, x.w));
    } else {
        if (pe) std::fprintf(stderr, "sm64ds: texture pack: cannot read %s\n", pe->file.c_str());
        w = x.w; h = x.h;
        px = bleed_edges(argb, w, h);
        premultiply(px);
        ++_pack_misses;
        if (g_grass_mask.count(key)) [self partGrass:grass_from_picture(argb, w, h) texture:x pixels:argb key:key drawn:ckey];
        if (const char *dir = std::getenv("SM64DS_DUMP_MISSES")) dump_miss(dir, &_hp, x, argb, key);
    }
    if (const char *dir = std::getenv("SM64DS_DUMP_TEX")) {   // debugging: every new texture, as decoded
        char path[1024];
        std::snprintf(path, sizeof path, "%s/%016llx_%ux%u.png", dir, (unsigned long long)key, x.w, x.h);
        write_argb_png(path, argb, x.w, x.h);
    }
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                 width:w height:h mipmapped:YES];
    id<MTLTexture> t = [_device newTextureWithDescriptor:d];
    [t replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w * 4];
    return t;
}

// A painting that moves (core/scene/moving_pictures.h): its picture of the moment put in its texture, on the GPU's own
// queue -- a picture still being drawn keeps the one it began with
- (void)movePicture:(uint64_t)key drawn:(uint64_t)ckey frame:(uint32_t)frame commands:(id<MTLCommandBuffer> __strong &)cb {
    static const bool wait = std::getenv("SM64DS_AUDIO_SYNC") != nullptr;   // (test runs repeat to the pixel)
    static const bool trace = std::getenv("SM64DS_MOVING_TRACE") != nullptr;
    const double t0 = trace ? CACurrentMediaTime() : 0;
    const auto f = scene::moving_picture(key, frame, wait);
    if (!f || f->px.empty()) return;
    auto &[t, shown] = _moving_tex[ckey];
    const bool made = !t;
    if (made) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                     width:f->w height:f->h mipmapped:YES];
        d.storageMode = MTLStorageModePrivate;
        t = [_device newTextureWithDescriptor:d];
    }
    _tex_by_key[ckey] = t;
    if (!made && shown == f->index) return;
    shown = f->index;
    id<MTLBuffer> from = [_device newBufferWithBytes:f->px.data() length:f->px.size() * 4 options:MTLResourceStorageModeShared];
    if (!cb) cb = [_queue commandBuffer];
    id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
    [bl copyFromBuffer:from sourceOffset:0 sourceBytesPerRow:f->w * 4 sourceBytesPerImage:f->px.size() * 4
            sourceSize:MTLSizeMake(f->w, f->h, 1) toTexture:t destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [bl generateMipmapsForTexture:t];
    [bl endEncoding];
    if (trace) std::fprintf(stderr, "moving put %u at %u: %.2f ms\n", f->index, frame, (CACurrentMediaTime() - t0) * 1000);
}

- (void)takeTextures:(FrameUpload &)pic {
    const HiresPresent *hp = pic.hp;
    const HiresTex *tx = pic.tx = pic.tx_b = reinterpret_cast<const HiresTex *>(_gsnap.at(hp->texs));
    pic.tx_b_count = hp->tex_count;
    pic.keys.resize(hp->tex_count);
    pic.tsize.resize(hp->tex_count * 2);
    pic.material.assign(hp->tex_count, 0);
    std::vector<id<MTLTexture>> fresh;
    id<MTLCommandBuffer> moved = nil;
    for (uint32_t i = 0; i < hp->tex_count; ++i) {
        const uint32_t *argb = guest_pixels(tx[i].rgba);
        auto it = _key_by_addr.find(tx[i].rgba);
        uint64_t key;
        if (it != _key_by_addr.end()) key = it->second;
        else { key = texture_key(argb, tx[i].w, tx[i].h); _key_by_addr[tx[i].rgba] = key; }
        const uint64_t ckey = key ^ ((uint64_t)tx[i].w << 48) ^ ((uint64_t)tx[i].h << 56);
        pic.keys[i] = ckey;
        pic.material[i] = [self learnTexture:tx[i] pixels:argb key:key drawn:ckey];
        pic.tsize[i * 2] = (float)tx[i].w;
        pic.tsize[i * 2 + 1] = (float)tx[i].h;
        if (const char *lp = std::getenv("SM64DS_TEX_LOG")) log_texture(lp, hp, tx[i], key, ckey);
        if (auto have = _tex_by_key.find(ckey); have != _tex_by_key.end() && have->second) {
            if (_pack_on && scene::moving_picture_has(key)) [self movePicture:key drawn:ckey frame:hp->frame commands:moved];
            continue;
        }
        [self readTexels:tx[i] pixels:argb drawn:ckey];
        id<MTLTexture> t = [self loadTexture:tx[i] pixels:argb key:key drawn:ckey fresh:fresh];
        _tex_by_key[ckey] = t;
        fresh.push_back(t);
        if (_pack_on && scene::moving_picture_has(key)) [self movePicture:key drawn:ckey frame:hp->frame commands:moved];
    }
    [moved commit];
    if (!fresh.empty()) {   // mip levels, so distant and steep surfaces filter cleanly
        id<MTLCommandBuffer> cb = [_queue commandBuffer];
        id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
        for (id<MTLTexture> t : fresh)
            if (t.mipmapLevelCount > 1) [bl generateMipmapsForTexture:t];
        [bl endEncoding];
        [cb commit];
    }
    if (std::getenv("SM64DS_PACK_TRACE") && !fresh.empty())
        std::fprintf(stderr, "sm64ds: frame %u: pack hits %u, misses %u\n", hp->frame, _pack_hits, _pack_misses);
}

@end

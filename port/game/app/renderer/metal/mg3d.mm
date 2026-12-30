// The minigame figures (core/scene/mg_figures) drawn by the game's own 3D pass: a renderer of their own for each screen
// they are on (the DS has 3D on one screen; these games draw little, so each screen with figures gets the whole pass --
// its light, materials, ambient occlusion, its edges smoothed), fed the figures' triangles as the DS's 3D chip hands the
// game's over (scene::figure_tris) in place of the game's. Its picture (alpha: coverage) is the figure layer the 2D
// compose lays among the sprites (twod_common's layer_art, tiles2d's kFigureCell). The Mac's side of it: Metal.
#include "renderer/metal/game_renderer.h"
#include "core/pack/pack.h"

using namespace pack;

@implementation GameRenderer (Mg3D)

// this (a figures' renderer) built from the main renderer m's frame and the figures f on screen i
- (void)mgBuild:(const scene::FigureFrame &)f from:(GameRenderer *)m screen:(int)i {
    _hp = m->_hp;
    _have_hp = _pic_seen = true;
    _hires = true;
    _materials_on = m->_materials_on;
    _pack_on = m->_pack_on;
    // the figures alone: none of the game's arrays (the 3D on this screen, an orthographic view, no fog, see-through)
    _hp.three_d = (uint32_t)i;
    _hp.tris = _hp.texs = _hp.cut = _hp.text = 0;
    _hp.cut_count = _hp.text_count = 0;
    _hp.clear_color = 0;
    _hp.disp3dcnt &= ~(1u << 7);   // (fog)
    _hp.bldcnt = 0;
    _hp.master = 0;
    _hp.play = 0;
    _hp.cutscene = 0;
    scene::figure_proj(_hp.proj);
    std::fill(std::begin(_hp.view), std::end(_hp.view), 0.0f);
    _hp.view[0] = _hp.view[4] = _hp.view[8] = 1.0f;
    // (the models' materials, then the effects')
    std::vector<const models::Material *> mats_all(f.mats);
    mats_all.insert(mats_all.end(), f.pmats.begin(), f.pmats.end());
    std::memcpy(_fx_view, _hp.view, sizeof _fx_view);
    std::memcpy(_prev_view, _hp.view, sizeof _prev_view);
    // light 0 from the upper left, toward the screen (the figures were picked and fitted so lit); the rest off
    std::memset(_hp.lights, 0, sizeof _hp.lights);
    const float *L = f.light, ll = std::sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
    for (int k = 0; k < 3; ++k) { _hp.lights[0][k] = -L[k] / ll; _hp.lights[0][3 + k] = 1.0f; }
    // the materials' textures (the pack's art for one it has)
    const size_t nt = mats_all.size();
    _mg_texs.assign(nt, HiresTex{});
    std::vector<uint64_t> keys(nt, 0);
    std::vector<float> tsize(nt * 2, 1.0f);
    std::vector<int> material(nt, 0);
    for (size_t k = 0; k < nt; ++k) {
        const models::Material *mt = mats_all[k];
        if (!mt || mt->rgba.empty() || mt->w <= 0 || mt->h <= 0) continue;
        const uint32_t w = (uint32_t)mt->w, h = (uint32_t)mt->h;
        _mg_texs[k] = HiresTex{0, w, h, 7u << 26, 0};
        tsize[k * 2] = (float)w; tsize[k * 2 + 1] = (float)h;
        auto it = _mg_key_of.find(mt);
        if (it == _mg_key_of.end()) {
            std::vector<uint32_t> argb(w * h);
            for (size_t p = 0; p < argb.size(); ++p) {
                const uint8_t *c = &mt->rgba[p * 4];
                argb[p] = (uint32_t)c[3] << 24 | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
            }
            const uint64_t key = texture_key(argb.data(), w, h);
            const bool gained = mt->gain[0] != 1 || mt->gain[1] != 1 || mt->gain[2] != 1;
            uint64_t gk = 0;
            for (int c = 0; c < 3; ++c) gk = gk * 1099511628211ull + (uint64_t)std::lround(mt->gain[c] * 1024);
            const uint64_t ckey = key ^ ((uint64_t)w << 48) ^ ((uint64_t)h << 56) ^ (gained ? gk * 0x9E3779B97F4A7C15ull : 0) ^ mt->art;
            it = _mg_key_of.emplace(mt, ckey).first;
            if (!_tex_by_key.count(ckey)) {
                std::vector<uint32_t> px;
                uint32_t pw = w, ph = h;
                const PackEntry *pe = _pack_on && mt->art ? g_pack.find(key ^ mt->art, w, h) : nullptr;   // (this figure's own picture)
                if (!pe && _pack_on) pe = g_pack.find(key, w, h);
                if (!pe || !load_png_premultiplied(pe->file, px, pw, ph)) {
                    pw = w; ph = h;
                    px = bleed_edges(argb.data(), w, h);
                    premultiply(px);
                }
                if (gained)   // (its colours times the material's gain, kept within its alpha: premultiplied BGRA)
                    for (uint32_t &q : px) {
                        const uint32_t a = q >> 24;
                        uint32_t o = q & 0xFF000000u;
                        for (int c = 0; c < 3; ++c) {
                            const float v = (float)((q >> (8 * c)) & 0xFF) * mt->gain[2 - c];
                            o |= (uint32_t)std::min((float)a, std::round(v)) << (8 * c);
                        }
                        q = o;
                    }
                MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                             width:pw height:ph mipmapped:YES];
                id<MTLTexture> t = [_device newTextureWithDescriptor:d];
                [t replaceRegion:MTLRegionMake2D(0, 0, pw, ph) mipmapLevel:0 withBytes:px.data() bytesPerRow:pw * 4];
                id<MTLCommandBuffer> cb = [_queue commandBuffer];
                id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
                [bl generateMipmapsForTexture:t];
                [bl endEncoding];
                [cb commit];
                _tex_by_key[ckey] = t;
                if (static const bool tr = std::getenv("SM64DS_MG_MODEL_TRACE") != nullptr; tr)
                    std::fprintf(stderr, "mg3d: texture %s %ux%u key %016llx%s\n", mt->name.c_str(), w, h, (unsigned long long)key, pe ? " (pack art)" : "");
            }
        }
        keys[k] = it->second;
    }
    _mg_px.assign(nt, nullptr);
    for (size_t k = 0; k < nt; ++k) {   // (the texels the build reads: a round card's outline)
        const models::Material *mt = mats_all[k];
        if (!mt || mt->rgba.empty()) continue;
        std::vector<uint32_t> &a = _mg_argb[mt];
        if (a.empty()) {
            a.resize((size_t)mt->w * mt->h);
            for (size_t p = 0; p < a.size(); ++p) {
                const uint8_t *c = &mt->rgba[p * 4];
                a[p] = (uint32_t)c[3] << 24 | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
            }
        }
        _mg_px[k] = a.data();
    }
    scene::figure_tris(f, _mg_tris);
    _hp.tri_count = (uint32_t)_mg_tris.size();
    _hp.tex_count = (uint32_t)nt;
    scene::UpTimer up_timer;
    scene::BuildIn bin{&_hp, &_hp, _fx_view, _gsnap, _interp, up_timer, _mg_tris.data(), (uint32_t)_mg_tris.size(), _mg_texs.data(),
                       keys, tsize, material, 1.0f, 1.0f, false, 0, 1, 0, false, false, false, _wide2d, 1.0f, _materials_on,
                       _split_index, _post != nil, _post && [_post raytracing], _pn_kernel != nil, 0, false, _mg_px.data()};
    _fs.build(bin);
}

- (id<MTLTexture>)figure3D:(id<MTLCommandBuffer>)cb figures:(const scene::FigureFrame &)f screen:(int)i width:(int)w height:(int)h {
    if (!f.on || (f.verts.empty() && f.ptris.empty()) || w <= 0 || h <= 0) return nil;   // (effects alone: a blast after its Bob-omb has gone)
    GameRenderer *v = _mg3d[i];
    if (!v) {
        v = _mg3d[i] = [[GameRenderer alloc] initWithDevice:_device format:_out_format figures:YES];
        v->_split_index = 8 + i;   // (not player 1's: the globals stay the main renderer's)
        v.layout = SINGLE;
    }
    if (v->_pack_gen_seen != g_pack_gen) { v->_pack_gen_seen = g_pack_gen; [v dropPackCaches]; v->_mg_key_of.clear(); }
    if (v->_mg_built != f.gen || v->_mg_frame != _hp.frame) {
        v->_mg_built = f.gen;
        v->_mg_frame = _hp.frame;
        [v mgBuild:f from:self screen:i];
    }
    v->_mg_unshadowed = f.unshadowed;
    [v render3D:cb width:w height:h];
    return v->_t3_out;
}

@end

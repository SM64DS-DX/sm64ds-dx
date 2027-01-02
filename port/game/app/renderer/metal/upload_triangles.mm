// A picture's triangles as they will be drawn (frame_upload.h): the refreshes between two DS steps, and pictures laid over a
// few of the game's own surfaces.
#include "renderer/metal/frame_upload.h"
#include "core/scene/round_models.h"
#include "core/scene/round_stars.h"
#include "core/scene/screen_pictures.h"
#include "core/scene/view_pictures.h"
#include "core/scene/wide_walls.h"

// a picture file's texture, as a 4x pack's: tw x th DS texels; ck its key, never a game texture's
struct MadePicture { uint64_t ck = 0; float tw = 0, th = 0; id<MTLTexture> t = nil; };
// this frame's triangles and textures with pictures laid over some of them (copied when the first one is)
struct LaidPictures { std::vector<HiresTri> &tris; std::vector<HiresTex> &tx; bool any = false; };

@implementation GameRenderer (UploadTriangles)

// A new 3D frame from the game: the last one kept beside it, for the pictures between them
- (void)keepNewFrame:(const FrameUpload &)pic {
    const HiresPresent *hp = pic.hp;
    const HiresTri *t = pic.t;
    const uint32_t tri_count = pic.tri_count;
    const HiresTex *tl = reinterpret_cast<const HiresTex *>(_gsnap.at(hp->texs));
    _interp.cut_mix_ok = false;   // (interpolate places the in-between's cut list)
    _swap_frame = hp->frame;
    _last_swaps = hp->swaps;
    _interp.prev_tris.swap(_interp.cur_tris);
    _interp.prev_sig.swap(_interp.cur_sig);
    _interp.cur_tris.assign(t, t + tri_count);
    ++_interp.tris_gen;   // (a new pair of frames: interpolate's matching worked out afresh)
    _interp.cur_sig.resize(tri_count);
    for (uint32_t i = 0; i < tri_count; ++i)     // what a triangle is: its texture and attributes
        _interp.cur_sig[i] = ((uint64_t)(t[i].tex == ~0u ? 0 : tl[t[i].tex].rgba) << 32) ^ t[i].teximage ^
                      ((uint64_t)(t[i].polyattr & ~0x1F0000u) << 17);   // (not its alpha: a model fading in or out, the letter scene's Peach, is the same model)
    {   // ... and the whole triangles the near plane cut (their pieces are blended from them)
        const HiresTri *ct = reinterpret_cast<const HiresTri *>(_gsnap.at(hp->cut));
        _interp.prev_cut.swap(_interp.cur_cut);
        _interp.prev_cut_sig.swap(_interp.cur_cut_sig);
        _interp.cur_cut.assign(ct, ct + hp->cut_count);
        _interp.cur_cut_sig.resize(hp->cut_count);
        for (uint32_t i = 0; i < hp->cut_count; ++i)
            _interp.cur_cut_sig[i] = ((uint64_t)(ct[i].tex == ~0u ? 0 : tl[ct[i].tex].rgba) << 32) ^ ct[i].teximage ^
                              ((uint64_t)(ct[i].polyattr & ~0x1F0000u) << 17);
    }
}

// 60 fps: on the frame a new 3D frame arrives, show the pose halfway from the last one. DS-exact (Frame rate 4/5):
// the game updates whole on a DS step's last sub-step and draws the
// same picture on the others -- a new picture is that sub-step's; each refresh shows it part-way
// from the last DS step's: 1/N on the step's own refresh, then 2/N ... N/N (itself) on the next
- (void)takeTriangles:(FrameUpload &)pic {
    const HiresPresent *hp = pic.hp;
    const int native_sub = pic.native_sub, native_n = pic.native_n;
    const HiresTri *&t = pic.t;
    uint32_t &tri_count = pic.tri_count;
    t = reinterpret_cast<const HiresTri *>(_gsnap.at(hp->tris));
    tri_count = hp->tri_count;
    static std::vector<HiresTri> skip_kept;   // debugging (SM64DS_SKIP_ID=n): that polygon ID's triangles left out of the high-res 3D
    if (static const char *sk = std::getenv("SM64DS_SKIP_ID"); sk) {
        const uint32_t id = (uint32_t)std::strtoul(sk, nullptr, 0);
        skip_kept.clear();
        for (uint32_t i = 0; i < tri_count; ++i) if (((t[i].polyattr >> 24) & 63) != id) skip_kept.push_back(t[i]);
        t = skip_kept.data(); tri_count = (uint32_t)skip_kept.size();
    }
    const bool exact = pic.native_steps && native_exact_set();
    // (a step's own refresh not drawn -- the host fell behind -- its picture taken on the next one drawn)
    const bool fresh = hp->swaps != _last_swaps && (!exact || native_sub == native_n - 1 || hp->frame - _swap_frame >= 2);
    if (fresh) {
        const uint32_t interval = hp->frame - _swap_frame;
        [self keepNewFrame:pic];
        std::memcpy(_fx_view, hp->view, sizeof _fx_view);
        std::memcpy(_fs.draw_pl, hp->players, sizeof _fs.draw_pl);
        if (g_set.framerate == 1 && interval >= 2 && interval <= 3 && !_interp.prev_tris.empty() &&
            _interp.blend(0.5f, _prev_view, _fx_view, _hp)) {
            _fx_sub = 0.5f / (float)DS_HZ;
            t = _interp.mix.data();
            tri_count = (uint32_t)_interp.mix.size();
            for (int k = 0; k < 12; ++k) _fx_view[k] = 0.5f * (_prev_view[k] + hp->view[k]);
            for (int i = 0; i < 4; ++i)
                if (_prev_pl[i][3] > 0.5f && hp->players[i][3] > 0.5f)
                    for (int k = 0; k < 3; ++k) _fs.draw_pl[i][k] = 0.5f * (_prev_pl[i][k] + hp->players[i][k]);
        }
        if (exact) {   // (the last step's view kept for the in-betweens; its picture is _interp.prev_tris)
            std::memcpy(_step_view[0], _prev_view, sizeof _step_view[0]);
            std::memcpy(_step_view[1], hp->view, sizeof _step_view[1]);
            std::memcpy(_step_pl[0], _prev_pl, sizeof _step_pl[0]);
            std::memcpy(_step_pl[1], hp->players, sizeof _step_pl[1]);
            _step_ok = interval == 2 && !_interp.prev_tris.empty();
        }
        std::memcpy(_prev_view, hp->view, sizeof _prev_view);
        std::memcpy(_prev_pl, hp->players, sizeof _prev_pl);
    } else if (exact && native_sub == native_n - 1) {
        _step_ok = false;   // (no new picture on the step's refresh: a pause, a load -- shown as it is)
        std::memcpy(_fs.draw_pl, hp->players, sizeof _fs.draw_pl);
    } else {
        // the frame after the halfway one shows the newest triangles as they are: their pose.
        // (Kept halfway, the world as the effects saw it -- the sun, the ray tracer's scene, the
        // whole triangles behind the camera moved into this pose -- was off by half a frame's
        // camera move every other frame; the cut-off floor stood out of the floor as a band.)
        std::memcpy(_fx_view, hp->view, sizeof _fx_view);
        std::memcpy(_fs.draw_pl, hp->players, sizeof _fs.draw_pl);
    }
    // DS-exact: this refresh's share of the step -- k/N of the way, k = 1 on the step's own refresh
    const int k_of_n = exact ? (native_sub + 1) % native_n + 1 : 0;
    { static const bool dbg = std::getenv("SM64DS_EXACT_DBG") != nullptr;
      if (dbg && exact && !(_step_ok && k_of_n < native_n)) std::fprintf(stderr, "exact f%u sub %d k %d/%d fresh %d ok %d (as is)\n", hp->frame, native_sub, k_of_n, native_n, fresh, _step_ok); }
    if (exact && _step_ok && k_of_n < native_n) {
        const float f = (float)k_of_n / native_n;
        float keep[12];
        std::memcpy(keep, _prev_view, sizeof keep);
        std::memcpy(_prev_view, _step_view[0], sizeof _prev_view);
        std::memcpy(_fx_view, _step_view[1], sizeof _fx_view);
        const bool mixed = _interp.blend(1.0f - f, _prev_view, _fx_view, _hp);
        pic.exact_mixed = mixed;
        static const bool dbg = std::getenv("SM64DS_EXACT_DBG") != nullptr;   // debugging
        if (dbg) std::fprintf(stderr, "exact f%u sub %d k %d/%d mixed %d\n", hp->frame, native_sub, k_of_n, native_n, mixed);
        if (mixed) {
            _fx_sub = (1.0f - f) / (float)DS_HZ;
            t = _interp.mix.data();
            tri_count = (uint32_t)_interp.mix.size();
            for (int k = 0; k < 12; ++k) _fx_view[k] = _step_view[0][k] + (_step_view[1][k] - _step_view[0][k]) * f;
            for (int i = 0; i < 4; ++i)   // (the players part-way too: the body left out at the camera, the dots before him)
                if (_step_pl[0][i][3] > 0.5f && _step_pl[1][i][3] > 0.5f)
                    for (int k = 0; k < 3; ++k) _fs.draw_pl[i][k] = _step_pl[0][i][k] + (_step_pl[1][i][k] - _step_pl[0][i][k]) * f;
        } else
            std::memcpy(_fx_view, hp->view, sizeof _fx_view);
        std::memcpy(_prev_view, keep, sizeof _prev_view);
    }
    if (exact) _lead.apply(hp, _hp, _fx_view, _step_ok, _interp, reinterpret_cast<const HiresTri *>(_gsnap.at(hp->cut)), fresh, k_of_n, native_n, pic.exact_mixed,
                           &t, &tri_count);
    pic.step_share = k_of_n;
}

// The picture's triangles and this frame's textures, one frame's. An in-between or a held picture
// is made of an earlier frame's triangles, their texture numbers that frame's: as a level changes
// this frame's list is another, or empty, and every per-texture table below (material, keys,
// sizes, this frame's HiresTex) was read past its end -- the crash some seconds after going into a
// painting or a pipe at DS-exact 60/120. Such a picture is not
// drawn: this frame's own is. And a triangle that still names a texture past the list (none
// should) is drawn untextured, never read through.
- (void)checkTextureNumbers:(FrameUpload &)pic {
    const HiresPresent *hp = pic.hp;
    const HiresTri *&t = pic.t;
    uint32_t &tri_count = pic.tri_count;
    auto out_of_range = [&](const HiresTri *q, uint32_t n) {
        for (uint32_t i = 0; i < n; ++i) if (q[i].tex != ~0u && q[i].tex >= hp->tex_count) return true;
        return false;
    };
    const HiresTri *own = reinterpret_cast<const HiresTri *>(_gsnap.at(hp->tris));
    if (out_of_range(t, tri_count)) {
        static const bool trace = std::getenv("SM64DS_TEXRANGE_TRACE") != nullptr;
        if (trace) std::fprintf(stderr, "texrange %u: the picture names textures past this frame's %u -- its own drawn\n", hp->frame, hp->tex_count);
        if (t != own) { t = own; tri_count = hp->tri_count; }
        if (out_of_range(t, tri_count)) {
            _tex_safe.assign(t, t + tri_count);
            for (HiresTri &q : _tex_safe) if (q.tex != ~0u && q.tex >= hp->tex_count) q.tex = ~0u;
            t = _tex_safe.data();
        }
    }
}

// a picture's texture, made the first time it is asked for (kind 0 a screen picture, 1 a view)
- (const MadePicture &)pictureTexture:(const std::string &)png kind:(int)kind {
    static std::unordered_map<std::string, MadePicture> made_of[2];   // (one device)
    static const uint64_t salts[2] = {0x5C2EE9A1C7u, 0x71E3A9C05Du};
    static const char *const names[2] = {"screen", "view"};
    auto &made = made_of[kind];
    if (auto mk = made.find(png); mk != made.end()) return mk->second;
    std::vector<uint32_t> px;
    uint32_t pw = 0, ph = 0;
    MadePicture m;
    if (load_png_premultiplied(png, px, pw, ph) && pw && ph) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                     width:pw height:ph mipmapped:YES];
        m.t = [_device newTextureWithDescriptor:d];
        [m.t replaceRegion:MTLRegionMake2D(0, 0, pw, ph) mipmapLevel:0 withBytes:px.data() bytesPerRow:pw * 4];
        id<MTLCommandBuffer> cb = [_queue commandBuffer];
        id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
        [bl generateMipmapsForTexture:m.t];
        [bl endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
        m.ck = texture_key(px.data(), pw, ph) ^ salts[kind];
        m.tw = pw / 4.0f; m.th = ph / 4.0f;
    }
    std::fprintf(stderr, "sm64ds: %s picture %s: %ux%u%s\n", names[kind], png.c_str(), pw, ph, m.t ? "" : " (not loaded)");
    return made.emplace(png, m).first->second;
}

// Triangle i given picture m for its texture; slot: the picture's number in this frame's list, added when it is first
// met (-1), like (its DS texels stand for it where the build reads texels)
- (HiresTri &)lay:(const MadePicture &)m slot:(int &)slot like:(const HiresTex &)like on:(uint32_t)i of:(FrameUpload &)pic into:(LaidPictures &)laid {
    if (!laid.any) {
        laid.tris.assign(pic.t, pic.t + pic.tri_count);
        laid.tx.assign(pic.tx_b, pic.tx_b + pic.tx_b_count);
        laid.any = true;
    }
    if (slot < 0) {
        slot = (int)pic.keys.size();
        pic.keys.push_back(m.ck);
        pic.tsize.push_back(m.tw);
        pic.tsize.push_back(m.th);
        pic.material.push_back(0);
        laid.tx.push_back(like);
        _tex_by_key[m.ck] = m.t;
    }
    HiresTri &r = laid.tris[i];
    r.tex = (uint32_t)slot;
    return r;
}

// What the port's lists change of the picture's surfaces (textures/*.json, each its file in core/scene)
- (void)layPictures:(FrameUpload &)pic {
    const HiresPresent *hp = pic.hp;
    const HiresTex *tx = pic.tx;
    // a texture's content key, by the game's number for it
    auto key_of = [&](uint32_t ti) -> uint64_t {
        return ti < hp->tex_count ? pic.keys[ti] ^ ((uint64_t)tx[ti].w << 48) ^ ((uint64_t)tx[ti].h << 56) : 0;
    };
    auto use = [&](const std::vector<HiresTri> &v) { pic.t = v.data(); pic.tri_count = (uint32_t)v.size(); };
    // the stars (core/scene/round_stars.h): a full, round one for the DS's 20 triangles
    thread_local std::vector<HiresTri> star_tris;
    thread_local std::vector<uint8_t> star_body;
    if (g_set.curved && !std::getenv("SM64DS_FLAT_STARS")) {
        std::vector<uint8_t> is_star(hp->tex_count, 0);
        for (uint32_t i = 0; i < hp->tex_count; ++i) is_star[i] = scene::star_texture(pic.keys[i]);
        star_body.resize(pic.tri_count);
        for (uint32_t i = 0; i < pic.tri_count; ++i) star_body[i] = pic.t[i].tex == ~0u || (pic.t[i].tex < hp->tex_count && is_star[pic.t[i].tex]);
        if (scene::round_stars(pic.t, pic.tri_count, star_body, star_tris)) use(star_tris);
    }
    // textures/round_models.json (core/scene/round_models.h): an N-sided wheel's pieces drawn round
    thread_local std::vector<HiresTri> round_tris;
    if (pic.mg_scene && !scene::round_model_list().empty() &&
        scene::round_models(pic.mg_scene, pic.t, pic.tri_count, key_of, hp->proj, round_tris)) use(round_tris);
    // textures/wide_walls.json (core/scene/wide_walls.h): a backdrop wall built for 4:3, lengthened in widescreen
    thread_local std::vector<HiresTri> wall_tris;
    if (_xscale < 1.0f && !scene::wide_wall_list().empty()) {
        std::vector<uint64_t> tk(pic.tri_count);
        for (uint32_t i = 0; i < pic.tri_count; ++i) tk[i] = key_of(pic.t[i].tex);
        if (scene::wide_walls_apply(pic.t, pic.tri_count, tk, hp->proj, wall_tris)) use(wall_tris);
    }
    // textures/screen_pictures.json (core/scene/screen_pictures.h): a texture sliver the game stretches over the screen
    // -- a flat colour on the DS -- drawn as the picture laid on the screen there, its own texture after this frame's
    // (from the first picture: the texture made here, before the build)
    thread_local std::vector<HiresTri> pic_tris;
    thread_local std::vector<HiresTex> pic_tx;
    if (pic.mg_scene && !scene::screen_pictures().empty()) {
        std::vector<int> slot_of(scene::screen_pictures().size(), -1);
        LaidPictures laid{pic_tris, pic_tx};
        for (uint32_t i = 0; i < pic.tri_count; ++i) {
            const HiresTri &q = pic.t[i];
            if (q.tex == ~0u || q.tex >= hp->tex_count || !scene::screen_picture_sliver(q)) continue;
            const scene::ScreenPicture *p = scene::screen_picture_for(key_of(q.tex), pic.mg_scene);
            if (!p) continue;
            const MadePicture &m = [self pictureTexture:p->png kind:0];
            if (!m.t) continue;
            HiresTri &r = [self lay:m slot:slot_of[p - scene::screen_pictures().data()] like:tx[q.tex] on:i of:pic into:laid];
            scene::screen_picture_map(*p, r, m.tw, m.th);
        }
        if (laid.any) { pic.t = pic_tris.data(); pic.tx_b = pic_tx.data(); pic.tx_b_count = pic_tx.size(); }
    }
    // textures/view_pictures.json (core/scene/view_pictures.h): a view out of a room the DS paints as a small texture
    // repeated and mirrored behind an opening (the castle's doors, both ways) drawn as one whole picture
    thread_local std::vector<HiresTri> view_tris;
    thread_local std::vector<HiresTex> view_tx;
    if (hp->play && !scene::view_pictures().empty()) {
        std::vector<int> slot_of(scene::view_pictures().size(), -1);
        LaidPictures laid{view_tris, view_tx};
        for (uint32_t i = 0; i < pic.tri_count; ++i) {
            const HiresTri &q = pic.t[i];
            const bool plain = q.tex == ~0u;   // (an untextured wall: "key": "none")
            if (!plain && q.tex >= hp->tex_count) continue;
            const scene::ViewPicture *p = scene::view_picture_for(q, plain ? 0 : key_of(q.tex), plain, hp->sublevel, hp->view);
            if (!p) continue;
            const MadePicture &m = [self pictureTexture:p->png kind:1];
            if (!m.t) continue;
            const HiresTex like = plain ? (hp->tex_count ? tx[0] : HiresTex{0, 8, 8, 7u << 26, 0}) : tx[q.tex];
            HiresTri &r = [self lay:m slot:slot_of[p - scene::view_pictures().data()] like:like on:i of:pic into:laid];
            scene::view_picture_map(*p, r, hp->view, m.tw, m.th);
        }
        if (laid.any) { pic.t = view_tris.data(); pic.tx_b = view_tx.data(); pic.tx_b_count = view_tx.size(); }
    }
}

@end

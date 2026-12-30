// The Mac renderer's pictures read back (batch shots, the shot key): GameRenderer (Readback).
#include "renderer/metal/game_renderer.h"

@implementation GameRenderer (Readback)

// Batch: render the layout once offscreen and write a PNG.
- (bool)shotTo:(const std::string &)path width:(int)W height:(int)H {
    // (SM64DS_SHOT_KEEP, debugging, with SM64DS_UPLOAD_EVERY: the frame as the last upload left it --
    // a 60 fps in-between frame on the frame a new 3D frame arrived; uploading again showed its pose)
    static const bool keep = std::getenv("SM64DS_SHOT_KEEP") != nullptr;
    _draw_w = W; _draw_h = H;   // (the window this picture is: split screen's lead takes its part of it)
    if (g_opt.split == 0) _view_aspect = (float)W / H;
    [self renderWait];
    if (!keep) [self upload];
    static bool menu_done = false;   // (SM64DS_MENU_ONCE: set up on the first drawn frame only, then left to the controllers)
    if (const char *m = std::getenv("SM64DS_MENU"); m && !(menu_done && std::getenv("SM64DS_MENU_ONCE"))) {   // debugging: the menu open on tab N, for a screenshot
        menu_done = true;
        if (!menu_open()) menu_toggle();
        for (int i = 0; i < std::atoi(m); ++i) menu_action(MenuAction::TabNext);
        if (const char *c = std::strchr(m, ',')) {   // SM64DS_MENU=tab,row: that row chosen
            for (int i = 0; i < std::atoi(c + 1); ++i) menu_action(MenuAction::Down);
            if (const char *d = std::strchr(c + 1, ','))   // SM64DS_MENU=tab,row,n: then n steps right (saves the setting!)
                for (int i = 0; i < std::atoi(d + 1); ++i) menu_action(MenuAction::Right);
        }
    }
    // SM64DS_RENDER_THREAD_TEST (test runs): the hand-off and the picture's read-back on the render thread, as the
    // window does when the render thread is on -- the batch's next game step running beside it
    {   // (the game's "hold this picture" asked here, on the main thread -- not from the render thread, beside its step)
        uint32_t hold = 0;
        _shot_hold = ok(game_call_hold_frame(&g_game, &hold), "game_hold_frame") && hold;
    }
    static const bool rt_test = std::getenv("SM64DS_RENDER_THREAD_TEST") != nullptr;
    if (rt_test && ![self splitShown] && [self renderThreaded]) {
        if (!_render_q) _render_q = plat::tasks().serial("sm64ds.render", plat::Priority::interactive);
        const std::string p = path;
        _render_q->post([=] { [self shotRender:p width:W height:H]; });
        return true;
    }
    return [self shotRender:path width:W height:H];
}

- (bool)shotRender:(const std::string &)path width:(int)W height:(int)H {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:_hdr_target ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm
                                                                                  width:W height:H mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget;
    td.storageMode = MTLStorageModeShared;
    id<MTLTexture> target = [_device newTextureWithDescriptor:td];
    MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = target;
    pd.colorAttachments[0].loadAction = MTLLoadActionClear;
    pd.colorAttachments[0].clearColor = MTLClearColorMake(0.08, 0.08, 0.09, 1);
    pd.colorAttachments[0].storeAction = MTLStoreActionStore;
    const double t_enc = plat::now();
    id<MTLCommandBuffer> cb = [_queue commandBuffer];
    if ([self splitShown]) {   // split screen: every player's view, as the window shows them
        [self splitOwn:cb width:split_width(W, H) height:H];
        [self coopMsgPrep:cb width:split_width(W, H) height:H];   // (co-op's message on its own: coop_msg.mm)
        [self coopHudPrep:cb width:split_width(W, H) height:H];
        pd.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
        [self drawSplitParts:cb pass:pd format:target.pixelFormat width:W height:H];
    } else {
    [self flushPuts:cb];   // (the 2D's updates first)
    [self prescale:cb]; [self compose2D:cb width:W height:H];
    if (_hires) {
        const Box b3 = [self threeDBox:(float)W height:(float)H];
        [self render3D:cb width:(int)b3.w height:(int)b3.h];
    }
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pd];
    [self encode:enc width:W height:H];
    [enc endEncoding];
    }
    [self coopFade:cb target:target width:W height:H];
    [self gpuNote:"shot"];
    if (std::getenv("SM64DS_GPU_STALL_TEST")) {   // (testing the guard: this frame waits for an event never signalled -- the
        static id<MTLSharedEvent> never = [_device newSharedEvent];   //  game's own queue stuck, the rest of the GPU free)
        [cb encodeWaitForEvent:never value:1];
    }
    gpu_track(cb);
    const double t_commit = plat::now();
    [cb commit];
    [cb waitUntilCompleted];
    if (path.empty()) {   // (SM64DS_UPLOAD_DRAW: drawn only -- its CPU encode and the whole, timed)
        std::fprintf(stderr, "draw %u: encode %.3f ms, with the GPU %.3f ms\n", _hp.frame, (t_commit - t_enc) * 1e3, (plat::now() - t_enc) * 1e3);
        return true;
    }

    if (const char *bn = std::getenv("SM64DS_BENCH")) {   // debugging: GPU time for the whole frame, N times
        const int n = std::max(1, std::atoi(bn));
        double total = 0;
        // SM64DS_BENCH_BURST: all n frames queued back to back (the GPU kept busy, at full clock, as in
        // play); the wall time over them, per frame. (One at a time, waiting for each, the GPU idled
        // between frames and its clock dropped -- a lighter frame could measure slower than a heavier)
        static const bool burst = std::getenv("SM64DS_BENCH_BURST") != nullptr;
        if (burst) {
            for (int i = 0; i < 3; ++i) {   // warm up
                id<MTLCommandBuffer> b = [_queue commandBuffer];
                [self prescale:b]; [self compose2D:b width:W height:H];
                if (_hires) { const Box b3 = [self threeDBox:(float)W height:(float)H]; [self render3D:b width:(int)b3.w height:(int)b3.h]; }
                id<MTLRenderCommandEncoder> e = [b renderCommandEncoderWithDescriptor:pd];
                [self encode:e width:W height:H];
                [e endEncoding];
                [b commit];
                if (i == 2) [b waitUntilCompleted];
            }
            const double t0 = plat::now();
            id<MTLCommandBuffer> last = nil;
            for (int i = 0; i < n; ++i) {
                id<MTLCommandBuffer> b = [_queue commandBuffer];
                [self prescale:b]; [self compose2D:b width:W height:H];
                if (_hires) { const Box b3 = [self threeDBox:(float)W height:(float)H]; [self render3D:b width:(int)b3.w height:(int)b3.h]; }
                id<MTLRenderCommandEncoder> e = [b renderCommandEncoderWithDescriptor:pd];
                for (int rc = pass_repeat("compose"); rc-- > 0;) [self encode:e width:W height:H];
                [e endEncoding];
                [b commit];
                last = b;
            }
            [last waitUntilCompleted];
            total = plat::now() - t0;
        }
        for (int i = 0; i < n && !burst; ++i) {
            id<MTLCommandBuffer> b = [_queue commandBuffer];
            [self prescale:b]; [self compose2D:b width:W height:H];
            if (_hires) {
                const Box b3 = [self threeDBox:(float)W height:(float)H];
                [self render3D:b width:(int)b3.w height:(int)b3.h];
            }
            id<MTLRenderCommandEncoder> e = [b renderCommandEncoderWithDescriptor:pd];
            [self encode:e width:W height:H];
            [e endEncoding];
            [b commit];
            [b waitUntilCompleted];
            total += b.GPUEndTime - b.GPUStartTime;
        }
        std::fprintf(stderr, "bench: %dx%d, %.2f ms GPU a frame\n", W, H, total / n * 1000.0);
        if (_hp.play && !_hp.cutscene && !_hp.in_painting) preset_probe_sample(total / n * 1000.0, resolution_scale(), true);   // (SM64DS_AUTO_PRESET: a preset picked from these, in play)
    }
    std::vector<uint8_t> px((size_t)W * H * 4);
    if (_hdr_target) {   // SM64DS_SHOT_HDR: half floats to 8 bits (BGRA), and what passed white, by columns
        std::vector<__fp16> hp((size_t)W * H * 4);
        [target getBytes:hp.data() bytesPerRow:W * 8 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
        float colmax[8] = {}; size_t over[8] = {};
        for (size_t i = 0; i < (size_t)W * H; ++i) {
            const int band = (int)(i % W) * 8 / W;
            for (int k = 0; k < 3; ++k) {
                const float v = (float)hp[i * 4 + k];
                colmax[band] = std::max(colmax[band], v);
                over[band] += v > 1.002f;
                if (std::getenv("SM64DS_SHOT_HDR")[0] == 'm' && v > 1.002f) hp[i * 4 + k] = (__fp16)(k == 0 ? 1.0f : 0.0f);   // m: mark them red
                px[i * 4 + (2 - k)] = (uint8_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255);
                if (std::getenv("SM64DS_SHOT_HDR")[0] == 'm' && v > 1.002f) { px[i * 4 + 2] = 255; px[i * 4 + 1] = 0; px[i * 4] = 0; }
            }
            px[i * 4 + 3] = 255;
        }
        for (int b = 0; b < 8; ++b) std::fprintf(stderr, "hdr band %d: max %.3f, %zu values past white\n", b, colmax[b], over[b]);
    } else
        [target getBytes:px.data() bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
    {   // an in-between frame (game_hold_frame: a pause opening or closing): the last shot's picture again, as the window
        // keeps showing its last one (drawInMTKView)
        static std::vector<uint8_t> last;
        static int lw = 0, lh = 0;
        if (_shot_hold && lw == W && lh == H && last.size() == px.size()) px = last;   // (asked on the main thread: shotTo)
        else { last = px; lw = W; lh = H; }
    }
    // SM64DS_VIDEO_PIPE="command" (trailer capture): each shot's raw BGRA pixels into that command's
    // input (an ffmpeg reading rawvideo) in place of a PNG -- frames go straight into a video file
    if (const char *vp = std::getenv("SM64DS_VIDEO_PIPE")) {
        static FILE *pipe = nullptr;
        if (!pipe) {
            pipe = popen(vp, "w");
            if (pipe) std::atexit([] { if (pipe) pclose(pipe); });
        }
        return pipe && std::fwrite(px.data(), 1, px.size(), pipe) == px.size();
    }
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(px.data(), W, H, 8, W * 4, cs,
                                             kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGImageRef img = CGBitmapContextCreateImage(ctx);
    NSURL *url = [NSURL fileURLWithPath:@(path.c_str())];
    CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url,
                                                                (__bridge CFStringRef)UTTypePNG.identifier, 1, nullptr);
    const bool done = dst != nullptr;
    if (dst) {
        CGImageDestinationAddImage(dst, img, nullptr);
        CGImageDestinationFinalize(dst);
        CFRelease(dst);
    }
    CGImageRelease(img);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    return done;
}

@end

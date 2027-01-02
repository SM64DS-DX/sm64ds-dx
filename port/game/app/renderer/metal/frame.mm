// The Mac renderer's frame: the view's draw (drawInMTKView, on the render thread or not), one picture rendered into a
// target, steady pacing and Dynamic resolution, the frame counter, the GPU guard's notes: GameRenderer (Frame).
#include "renderer/metal/game_renderer.h"

// Steady pacing: core/app/pacing.h (what it decides); here, the pictures' times handed to it
static pacing::Pacer g_pacer;
// a picture's GPU time, to pace when it has run (from any thread: gathered on the main one)
static void pace_gpu_hook(id<MTLCommandBuffer> cb) {
    [cb addCompletedHandler:^(id<MTLCommandBuffer> b) {
        const double g = (b.GPUEndTime - b.GPUStartTime) * 1e3;
        plat::tasks().post_main([=] { g_pacer.gpu.push_back(g); });
    }];
}
// (Dynamic resolution, upscale_setting_scale and dyn_res_applies: core/app/pacing.cpp)
// split screen's picture: its GPU time to the split's pacing (core/session/vs_flow's split_probe)
static void pace_split_gpu_hook(id<MTLCommandBuffer> cb) {
    [cb addCompletedHandler:^(id<MTLCommandBuffer> b) {
        const double g = (b.GPUEndTime - b.GPUStartTime) * 1e3;
        plat::tasks().post_main([=] { session::split_pace_gpu(g); });
    }];
}
@implementation GameRenderer (Frame)

- (void)mtkView:(MTKView *)view drawableSizeWillChange:(CGSize)size { [self renderWait]; }

- (void)splitPaceHook:(id<MTLCommandBuffer>)cb { pace_split_gpu_hook(cb); }
// ... its CPU time: the game's steps, the upload and the parts' encode, up to the window's drawable (a wait for one is
// the GPU's time, not the CPU's: counted as CPU it would take a GPU short of time for a CPU one -- the DS's 30, not
// smaller parts)
static double g_split_t0;
- (void)splitPaceCpu { session::split_pace_cpu((plat::now() - g_split_t0) * 1e3); }

// Draw this game's picture into a texture of exactly W x H (the renderer fills its whole target)
- (void)renderView:(id<MTLTexture>)target width:(int)W height:(int)H commandBuffer:(id<MTLCommandBuffer>)cb {
    // (SM64DS_PERF_PASS: each stage in its own command buffer, its GPU time summed by stage -- debugging)
    static const bool pass = std::getenv("SM64DS_PERF_PASS") != nullptr;
    if (static const bool cnt_on = std::getenv("SM64DS_PERF") != nullptr; cnt_on) {   // (pictures drawn a second, by renderer)
        static double t0 = plat::now(); static int c[4], up[4];
        ++c[std::clamp(_split_index, 0, 3)];
        if (plat::now() - t0 >= 2.0) { std::fprintf(stderr, "renders/2s: %d %d %d %d (%dx%d)\n", c[0], c[1], c[2], c[3], W, H); c[0] = c[1] = c[2] = c[3] = 0; t0 = plat::now(); (void)up; }
    }
    static double sum[3]; static int cnt;
    auto stage = [&](int k, id<MTLCommandBuffer> c) {
        [c addCompletedHandler:^(id<MTLCommandBuffer> b) {
            const double g = (b.GPUEndTime - b.GPUStartTime) * 1e3;
            plat::tasks().post_main([=] {
                sum[k] += g;
                if (k == 2 && ++cnt == 240) { std::fprintf(stderr, "pass: puts+prescale %.2f, 3D+post %.2f, 2D+compose %.2f ms a picture\n", sum[0] / cnt, sum[1] / cnt, sum[2] / cnt); sum[0] = sum[1] = sum[2] = 0; cnt = 0; }
            });
        }];
        [c commit];
        [c waitUntilCompleted];   // (alone on the GPU: its own time)
    };
    if (pass) { id<MTLCommandBuffer> c = [_queue commandBuffer]; [self flushPuts:c]; [self prescale:c]; [self compose2D:c width:(float)W height:(float)H]; stage(0, c); }
    else { [self flushPuts:cb]; [self prescale:cb]; [self compose2D:cb width:(float)W height:(float)H]; }
    if (_hires) {
        const Box b3 = [self threeDBox:(float)W height:(float)H];
        if (pass) { id<MTLCommandBuffer> c = [_queue commandBuffer]; [self render3D:c width:(int)b3.w height:(int)b3.h]; stage(1, c); }
        else [self render3D:cb width:(int)b3.w height:(int)b3.h];
    }
    if (pass) {
        id<MTLCommandBuffer> c = [_queue commandBuffer];
        MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
        pd.colorAttachments[0].texture = target;
        pd.colorAttachments[0].loadAction = MTLLoadActionClear;
        pd.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
        pd.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> enc = [c renderCommandEncoderWithDescriptor:pd];
        [self encode:enc width:(float)W height:(float)H];
        [enc endEncoding];
        stage(2, c);
        return;
    }
    MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = target;
    pd.colorAttachments[0].loadAction = MTLLoadActionClear;
    pd.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    pd.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pd];
    [self encode:enc width:(float)W height:(float)H];
    [enc endEncoding];
}

// (what this frame gives the GPU, for the stall guard's message)
- (void)gpuNote:(const char *)kind {
    gpu_note("%s, game frame %u, sublevel %u, %d players, %u views, %u ray-traced triangles (%u coordinates not finite, farthest %.0f)",
             kind, _hp.frame, (unsigned)_hp.sublevel, std::max(1, g_opt.split), _gpu_views, _gpu_rt_tris, _gpu_rt_bad, _gpu_rt_far);
    if (static const bool tr = std::getenv("SM64DS_GPU_TRACE") != nullptr; tr) std::fprintf(stderr, "gpu: %s\n", g_gpu_what[g_gpu_what_i.load()]);
    _gpu_rt_tris = _gpu_rt_bad = _gpu_views = 0; _gpu_rt_far = 0;
}

- (void)pace:(MTKView *)view cb:(id<MTLCommandBuffer>)cb cpuFrom:(double)t0 {
    static const bool fixed = std::getenv("SM64DS_FIXED_PACE") != nullptr;
    if (fixed) return;
    // (the CPU's: the main thread's, or the render thread's hand-off if that took longer -- it runs beside the next step)
    g_pacer.cpu.push_back(std::max((plat::now() - t0) * 1e3, cb ? 0.0 : _render_ms));
    if (cb) pace_gpu_hook(cb);   // (the render thread's pictures hook their own)
    if (int rate; g_pacer.eval((int)view.preferredFramesPerSecond, rate)) view.preferredFramesPerSecond = rate;   // (core/app/pacing.cpp)
}

// (SM64DS_RENDER_THREAD_TEST: what the hand-off reads, fingerprinted -- taken when it is handed over and again before the
- (void)renderWait {
    if (_render_q) _render_q->wait();
}

// The render thread: in plain one-view play only -- not split screen, co-op, the VS link or its boards, nor with a menu up
// (more of what the hand-off reads changes in the game's step there)
- (bool)renderThreaded {
    static const bool off = std::getenv("SM64DS_NO_RENDER_THREAD") != nullptr;
    return !off && g_set.render_thread && _hires && g_opt.split <= 0 && g_coop_n <= 1 && local_players() <= 1 && netlink_role() == NET_NONE &&
           !vs_choice_open() && !menu_open();
}

- (void)drawThreaded:(MTKView *)view from:(double)t0 {
    MTLRenderPassDescriptor *pd = view.currentRenderPassDescriptor;   // (the view's, taken here on the main thread)
    id<CAMetalDrawable> drawable = view.currentDrawable;
    if (!pd || !drawable) return;
    const float W = (float)view.drawableSize.width, H = (float)view.drawableSize.height;
    const Box b3 = [self threeDBox:W height:H];
    if (!_render_q) _render_q = plat::tasks().serial("sm64ds.render", plat::Priority::interactive);
    id<MTLCommandQueue> queue = _queue;
    _render_q->post([=] {
        const double r0 = plat::now();
        id<MTLCommandBuffer> cb = [queue commandBuffer];
        [self flushPuts:cb];   // (the 2D's updates first)
        [self prescale:cb];
        [self compose2D:cb width:W height:H];
        [self render3D:cb width:(int)b3.w height:(int)b3.h];
        id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pd];
        [self encode:enc width:W height:H];
        [enc endEncoding];
        [self gpuNote:"one"];
        pace_gpu_hook(cb);
        [cb presentDrawable:drawable];
        gpu_track(cb);
        [cb commit];
        self->_render_ms = (plat::now() - r0) * 1e3;
    });
    [self pace:view cb:nil cpuFrom:t0];
}

- (void)drawInMTKView:(MTKView *)view {
    const double pace_t0 = plat::now();   // (the picture's CPU cost from here: the game's steps too -- pace)
    g_window_w = _draw_w = (int)view.drawableSize.width; g_window_h = _draw_h = (int)view.drawableSize.height;
    static const bool perf = std::getenv("SM64DS_PERF") != nullptr;   // (a live window's cost: every 2 s)
    const double pt0 = perf ? plat::now() : 0;
    [self tick];
    if (perf) {
        static double last = 0, cpu = 0, cpu_max = 0, gap_max = 0, t_start = 0; static int frames = 0;
        const double now = plat::now(), c = (now - pt0) * 1e3;
        if (last > 0) gap_max = std::max(gap_max, (now - last) * 1e3);
        last = now; cpu += c; cpu_max = std::max(cpu_max, c); ++frames;
        if (t_start == 0) t_start = now;
        if (now - t_start >= 2.0) {
            std::fprintf(stderr, "perf: %.1f fps (%dx%d, %d views), game+upload %.2f ms avg %.2f max, longest gap %.1f ms, gpu %.2f ms avg %.2f max\n",
                         frames / (now - t_start), _draw_w, _draw_h, std::max(1, g_opt.split), cpu / frames, cpu_max, gap_max,
                         g_perf_gpu_n ? g_perf_gpu / g_perf_gpu_n : 0.0, g_perf_gpu_max);
            frames = 0; cpu = cpu_max = gap_max = 0; t_start = now; g_perf_gpu = g_perf_gpu_max = 0; g_perf_gpu_n = 0;
        }
    }
    if (g_opt.split > 0) [self vsHowtoCheck];   // (How to Play up before this frame: the countdown's banner showed a frame first)
    // split screen's pacing (core/app/split_pace.h): the window's rate while split -- 60, or 30 when the DS's 30 is what
    // fits (the one-picture pacer's 40 had stayed on into the split: the DS's 30 pictures came unevenly, and the try
    // that decides native 60 counted 40 frames a second and gave up); on a merge, the one picture's rate from before
    if (const int r = [self splitProbe:[self splitShown] rate:(int)view.preferredFramesPerSecond]; r > 0 && (int)view.preferredFramesPerSecond != r)
        view.preferredFramesPerSecond = r;
    {   // an in-between frame (a pause opening or closing, before the game's page is up: the wrong layout for a frame
        // or two): not drawn -- the window keeps the last picture it showed. A few refreshes at most in a row
        static int held = 0;
        uint32_t hold = 0;
        if (!g_trapped && ok(game_call_hold_frame(&g_game, &hold), "game_hold_frame") && hold && held < 8) { ++held; return; }
        held = 0;
    }
    if ([self splitShown]) {
        [self renderWait];
        g_split_t0 = pace_t0;
        [self drawSplit:view];   // (its CPU time: splitPaceCpu)
        g_pacer.gpu.clear(); g_pacer.cpu.clear(); g_pacer.room_since = 0;   // (the one picture's own again after: none of before the split)
        return;
    }
    const double now = plat::now();
    if ([self renderThreaded]) {   // (the hand-off on the render thread: the main thread back to the game)
        [self drawThreaded:view from:pace_t0];
        [self countFps:view now:now];
        return;
    }
    [self renderWait];
    id<MTLCommandBuffer> cb = [_queue commandBuffer];
    [self flushPuts:cb];   // (the 2D's updates first)
    [self prescale:cb];
    [self compose2D:cb width:(float)view.drawableSize.width height:(float)view.drawableSize.height];
    if (_hires) {
        const Box b3 = [self threeDBox:(float)view.drawableSize.width height:(float)view.drawableSize.height];
        [self render3D:cb width:(int)b3.w height:(int)b3.h];
    }
    MTLRenderPassDescriptor *pd = view.currentRenderPassDescriptor;
    if (!pd) { gpu_track(cb); [cb commit]; return; }
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pd];
    [self encode:enc width:(float)view.drawableSize.width height:(float)view.drawableSize.height];
    [enc endEncoding];
    if (g_coop_n > 1 && view.framebufferOnly) view.framebufferOnly = NO;   // (co-op's fades copy the frame: from the next one on)
    else [self coopFade:cb target:view.framebufferOnly ? nil : view.currentDrawable.texture width:(float)view.drawableSize.width height:(float)view.drawableSize.height];
    [self gpuNote:"one"];
    [self pace:view cb:cb cpuFrom:pace_t0];
    [cb presentDrawable:view.currentDrawable];
    gpu_track(cb);
    [cb commit];
    [self countFps:view now:now];
}

- (void)countFps:(MTKView *)view now:(double)now {
    ++_fps_n;
    if (now - _fps_t >= 1.0) {
        view.window.title = [NSString stringWithFormat:@"SM64DS DX — %s%s — %.0f fps%@%s", layout_name(_layout),
                             _swapped ? " (swapped)" : "", _fps_n / (now - _fps_t),
                             !_in.pad_name.empty() ? [@" — " stringByAppendingString:@(_in.pad_name.c_str())] : @"", g_trapped ? " — stopped" : ""];
        _fps_t = now;
        _fps_n = 0;
    }
}

@end

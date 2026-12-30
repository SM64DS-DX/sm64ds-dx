// The Mac's sound out: AVAudioEngine (platform/platform.h, AudioOut). Plain: stereo source -> EQ -> peak limiter ->
// output Spatial: the game's left and right as two mono sources -- virtual speakers 30 degrees either side -- in an
// AVAudioEnvironmentNode with Apple's high-quality HRTF (headphones) or its speaker rendering, then the EQ and limiter.
// With headphones that report head motion (AirPods and the like), the listener turns with the head, so the sound stays
// put in front: CMHeadphoneMotionManager. The placed sounds go into the same environment node, each at its place.
#import <AVFoundation/AVFoundation.h>
#import <CoreMotion/CoreMotion.h>
#import <Foundation/Foundation.h>

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "platform/platform.h"

namespace plat {

namespace {
AVAudioEngine *g_engine;
AudioFeed *g_feed;
AVAudioEnvironmentNode *g_env;
AVAudioSourceNode *g_src_stereo, *g_src_l, *g_src_r;
AVAudioSourceNode *g_src_pos[AudioOut::kPlaced];   // the positioned effects (one a DS sound player), then the ambient bed's 6; placed each frame
AVAudioMixerNode *g_conv;     // 32768 Hz -> the device's rate, before the EQ
AVAudioUnitReverb *g_reverb;  // per stage (set_reverb)
AVAudioUnitEQ *g_eq;
AVAudioUnitEffect *g_limiter;
CMHeadphoneMotionManager *g_head API_AVAILABLE(macos(14.0));
bool g_spatial;
bool g_phones;                // the game's Headphones option

AVAudioUnitReverbPreset av_preset(ReverbPreset p) {
    switch (p) {
    case ReverbPreset::small_room: return AVAudioUnitReverbPresetSmallRoom;
    case ReverbPreset::medium_room: return AVAudioUnitReverbPresetMediumRoom;
    case ReverbPreset::large_hall: return AVAudioUnitReverbPresetLargeHall;
    case ReverbPreset::medium_hall: return AVAudioUnitReverbPresetMediumHall;
    case ReverbPreset::large_chamber: return AVAudioUnitReverbPresetLargeChamber;
    case ReverbPreset::cathedral: return AVAudioUnitReverbPresetCathedral;
    case ReverbPreset::plate: return AVAudioUnitReverbPresetPlate;
    }
    return AVAudioUnitReverbPresetSmallRoom;
}

// A connection, through the error-reporting call where the system has it.
void link_nodes(AVAudioNode *a, AVAudioNode *b, AVAudioFormat *f) {
    if (@available(macOS 27.0, *)) {
        NSError *e = nil;
        if (![g_engine connect:a to:b format:f error:&e]) NSLog(@"sm64ds: audio graph: %@", e);
    } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [g_engine connect:a to:b format:f];
#pragma clang diagnostic pop
    }
}

void audio_connect() {
    AVAudioFormat *stereo = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:32768 channels:2];
    AVAudioFormat *mono = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:32768 channels:1];
    for (AVAudioNode *n in @[g_src_stereo, g_src_l, g_src_r, g_env, g_conv, g_reverb]) [g_engine disconnectNodeOutput:n];
    for (int i = 0; i < AudioOut::kPlaced; ++i) [g_engine disconnectNodeOutput:g_src_pos[i]];
    AVAudioFormat *out = [g_engine.outputNode inputFormatForBus:0];
    AVAudioFormat *mid = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:out.sampleRate channels:2];
    if (g_spatial) {
        link_nodes(g_src_l, g_env, mono);
        link_nodes(g_src_r, g_env, mono);
        // Surround: wide virtual speakers (45 degrees), rendered for whatever
        // is attached; Headphones: 30 degrees, always the HRTF
        const bool phones = g_phones;
        const float x = phones ? 0.85f : 1.2f, z = phones ? -1.5f : -1.2f;
        g_src_l.position = AVAudioMake3DPoint(-x, 0.0f, z);
        g_src_r.position = AVAudioMake3DPoint(x, 0.0f, z);
        g_env.outputType = phones ? AVAudioEnvironmentOutputTypeHeadphones : AVAudioEnvironmentOutputTypeAuto;
        g_src_l.renderingAlgorithm = g_src_r.renderingAlgorithm = AVAudio3DMixingRenderingAlgorithmAuto;
    } else {
        link_nodes(g_src_stereo, g_env, stereo);   // (a stereo input passes through unplaced)
    }
    // the positioned effects: placed in 3D -- with spatial audio by the HRTF (headphones) or the
    // speakers' own rendering, else panned between the two speakers
    for (int i = 0; i < AudioOut::kPlaced; ++i) {
        link_nodes(g_src_pos[i], g_env, mono);
        g_src_pos[i].renderingAlgorithm = !g_spatial ? AVAudio3DMixingRenderingAlgorithmEqualPowerPanning
                                         : g_phones ? AVAudio3DMixingRenderingAlgorithmHRTFHQ
                                                    : AVAudio3DMixingRenderingAlgorithmAuto;
        g_src_pos[i].position = AVAudioMake3DPoint(0, 0, -2);
    }
    link_nodes(g_env, g_reverb, mid);
    link_nodes(g_reverb, g_eq, mid);
    link_nodes(g_eq, g_limiter, mid);
    link_nodes(g_limiter, g_engine.mainMixerNode, mid);
}

// Headphone motion is privacy-gated against the *responsible* app: run from
// a terminal that is the terminal, which has no usage string, and macOS
// kills the process. So only the bundled app (build/game/SM64DS.app) started
// by Launch Services -- Finder, open -- asks; elsewhere spatial audio runs
// without head tracking.
bool head_tracking_allowed() {
    NSBundle *b = [NSBundle mainBundle];
    return [b.bundlePath hasSuffix:@".app"] && b.infoDictionary[@"NSMotionUsageDescription"] && getppid() == 1;
}

void audio_head_tracking() {
    if (!head_tracking_allowed()) return;
    if (@available(macOS 14.0, *)) {
        if (!g_head) g_head = [CMHeadphoneMotionManager new];
        if (!g_head.isDeviceMotionAvailable) return;
        if (g_spatial && !g_head.isDeviceMotionActive) {
            [g_head startDeviceMotionUpdatesToQueue:[NSOperationQueue mainQueue]
                                        withHandler:^(CMDeviceMotion *m, NSError *) {
                if (!m || !g_env) return;
                const double k = 180.0 / M_PI;   // the listener turns with the head
                g_env.listenerAngularOrientation = AVAudioMake3DAngularOrientation(
                    static_cast<float>(-m.attitude.yaw * k), static_cast<float>(m.attitude.pitch * k),
                    static_cast<float>(m.attitude.roll * k));
            }];
        } else if (!g_spatial && g_head.isDeviceMotionActive) {
            [g_head stopDeviceMotionUpdates];
            g_env.listenerAngularOrientation = AVAudioMake3DAngularOrientation(0, 0, 0);
        }
    }
}

// The EQ by audio quality: Original flat (the DS's sound), Enhanced a gentle lift of the low end
// and the air the DS's speakers never had, Cinematic more of both
void audio_apply_quality(int q) {
    if (!g_eq) return;
    g_eq.bypass = q == 0;
    g_eq.bands[0].gain = q == 2 ? 4.5f : 2.5f;
    g_eq.bands[1].gain = q == 2 ? 2.5f : 1.5f;
}

// a render cycle's stage, as the device stamps it
void feed_fill(const AudioTimeStamp *ts, AVAudioFrameCount n) {
    g_feed->fill(ts != nullptr, ts && (ts->mFlags & kAudioTimeStampSampleTimeValid), ts ? ts->mSampleTime : 0.0, n);
}

struct AppleAudioOut final : AudioOut {
    AVAudioPCMBuffer *offline_buf = nil;   // (render_offline's)
    void set_spatial(bool on, bool headphones) override {
        g_spatial = on;
        g_phones = headphones;
        const bool running = g_engine.isRunning;
        if (running) [g_engine pause];
        audio_connect();
        if (running) [g_engine startAndReturnError:nil];
        audio_head_tracking();
    }
    void set_quality(int q) override { audio_apply_quality(q); }
    void set_volume(float v) override { g_engine.mainMixerNode.outputVolume = v; }
    void place(int i, float x, float y, float z) override { g_src_pos[i].position = AVAudioMake3DPoint(x, y, z); }
    void occlude(int i, float db) override { g_src_pos[i].occlusion = db; }
    void set_reverb(ReverbPreset p, bool load, float wet, bool bypass) override {
        if (load) [g_reverb loadFactoryPreset:av_preset(p)];
        g_reverb.wetDryMix = wet;
        g_reverb.bypass = bypass;
    }
    void render_offline(uint32_t frames, std::vector<int16_t> &out) override {
        if (!offline_buf) offline_buf = [[AVAudioPCMBuffer alloc] initWithPCMFormat:g_engine.manualRenderingFormat frameCapacity:4096];
        AVAudioPCMBuffer *buf = offline_buf;
        NSError *e = nil;
        if ([g_engine renderOffline:(AVAudioFrameCount)frames toBuffer:buf error:&e] == AVAudioEngineManualRenderingStatusSuccess)
            for (AVAudioFrameCount i = 0; i < buf.frameLength; ++i)
                for (int c = 0; c < 2; ++c)
                    out.push_back((int16_t)std::clamp(buf.floatChannelData[std::min<int>(c, (int)buf.format.channelCount - 1)][i] * 32767.0f, -32768.0f, 32767.0f));
    }
};
}  // namespace

std::unique_ptr<AudioOut> start_audio_out(AudioFeed &feed, bool offline, bool spatial, bool headphones, int quality) {
    if (g_engine) return nullptr;   // (one at a time)
    g_feed = &feed;
    g_engine = [AVAudioEngine new];
    if (offline) {   // SM64DS_AUDIO_RENDER (batch): no device; render_offline renders the graph into a file
        AVAudioFormat *f48 = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:48000 channels:2];
        NSError *e = nil;
        if (![g_engine enableManualRenderingMode:AVAudioEngineManualRenderingModeOffline format:f48 maximumFrameCount:4096 error:&e])
            NSLog(@"sm64ds: offline audio: %@", e);
    }
    AVAudioFormat *stereo = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:32768 channels:2];
    AVAudioFormat *mono = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:32768 channels:1];
    g_src_stereo = [[AVAudioSourceNode alloc] initWithFormat:stereo
        renderBlock:^OSStatus(BOOL *, const AudioTimeStamp *ts, AVAudioFrameCount n, AudioBufferList *o) {
            feed_fill(ts, n);
            const uint32_t k = std::min<uint32_t>(n, 4096) * 4;
            std::memcpy(o->mBuffers[0].mData, g_feed->channel(0), k);
            if (o->mNumberBuffers > 1) std::memcpy(o->mBuffers[1].mData, g_feed->channel(1), k);
            return noErr;
        }];
    auto side = [&](bool right) {
        return [[AVAudioSourceNode alloc] initWithFormat:mono
            renderBlock:^OSStatus(BOOL *, const AudioTimeStamp *ts, AVAudioFrameCount n, AudioBufferList *o) {
                feed_fill(ts, n);
                std::memcpy(o->mBuffers[0].mData, g_feed->channel(right ? 1 : 0), std::min<uint32_t>(n, 4096) * 4);
                return noErr;
            }];
    };
    g_src_l = side(false);
    g_src_r = side(true);
    for (int i = 0; i < AudioOut::kPlaced; ++i)   // the positioned effects, one mono source each (then the ambient bed's)
        g_src_pos[i] = [[AVAudioSourceNode alloc] initWithFormat:mono
            renderBlock:^OSStatus(BOOL *, const AudioTimeStamp *ts, AVAudioFrameCount n, AudioBufferList *o) {
                feed_fill(ts, n);
                std::memcpy(o->mBuffers[0].mData, g_feed->channel(2 + i), std::min<uint32_t>(n, 4096) * 4);
                return noErr;
            }];
    g_env = [AVAudioEnvironmentNode new];
    g_env.outputType = AVAudioEnvironmentOutputTypeAuto;   // headphones: HRTF; speakers: their own rendering
    g_env.distanceAttenuationParameters.referenceDistance = 3.0f;
    g_env.reverbParameters.enable = NO;                    // the game brings its own
    // a gentle lift of the low end and the air the DS's speakers never had
    g_eq = [[AVAudioUnitEQ alloc] initWithNumberOfBands:2];
    g_eq.bands[0].filterType = AVAudioUnitEQFilterTypeLowShelf;
    g_eq.bands[0].frequency = 120;
    g_eq.bands[0].gain = 2.5f;
    g_eq.bands[0].bypass = NO;
    g_eq.bands[1].filterType = AVAudioUnitEQFilterTypeHighShelf;
    g_eq.bands[1].frequency = 9000;
    g_eq.bands[1].gain = 1.5f;
    g_eq.bands[1].bypass = NO;
    audio_apply_quality(quality);
    // Apple's peak limiter, so loud passages compress instead of clipping
    AudioComponentDescription lim{kAudioUnitType_Effect, kAudioUnitSubType_PeakLimiter, kAudioUnitManufacturer_Apple, 0, 0};
    g_limiter = [[AVAudioUnitEffect alloc] initWithAudioComponentDescription:lim];
    g_conv = [AVAudioMixerNode new];
    g_reverb = [AVAudioUnitReverb new];
    g_reverb.wetDryMix = 0;
    for (AVAudioNode *n in @[g_src_stereo, g_src_l, g_src_r, g_env, g_conv, g_reverb, g_eq, g_limiter]) [g_engine attachNode:n];
    for (int i = 0; i < AudioOut::kPlaced; ++i) [g_engine attachNode:g_src_pos[i]];
    // the game sets each positioned sound's loudness by its distance itself: none added here
    g_env.distanceAttenuationParameters.rolloffFactor = 0;
    g_spatial = spatial;
    g_phones = headphones;
    audio_connect();
    NSError *err = nil;
    if (![g_engine startAndReturnError:&err]) {
        NSLog(@"sm64ds: no audio output: %@", err);
        g_engine = nil;
        return nullptr;
    }
    audio_head_tracking();
    if (std::getenv("SM64DS_AUDIO_METER")) {   // debugging: the output's level every ~2 s
        AVAudioMixerNode *mix = g_engine.mainMixerNode;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [mix installTapOnBus:0 bufferSize:8192 format:[mix outputFormatForBus:0]
                       block:^(AVAudioPCMBuffer *b, AVAudioTime *) {
            static double sum, n;
            static double t0 = plat::now();
            for (AVAudioFrameCount i = 0; i < b.frameLength; ++i) {
                const float v = b.floatChannelData[0][i];
                sum += v * v;
            }
            n += b.frameLength;
            if (plat::now() - t0 > 2.0) {
                g_feed->meter(std::sqrt(sum / std::max(n, 1.0)), g_spatial);
                sum = n = 0;
                t0 = plat::now();
            }
        }];
#pragma clang diagnostic pop
    }
    return std::make_unique<AppleAudioOut>();
}

}  // namespace plat

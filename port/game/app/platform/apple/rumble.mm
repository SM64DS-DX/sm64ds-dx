// Controller rumble's player (plat::pad_rumble, platform/apple/input_gc.mm, hands it each event): a pattern per kind of moment, through the
// controller's own haptics. Kept in a file of its own: with AVFoundation imported, CoreHaptics' header fails to build
// on macOS (its AVAudioSession initializer is marked unavailable there)
#import <GameController/GameController.h>
#import <CoreHaptics/CoreHaptics.h>

#include <algorithm>
#include <cstdio>

enum RumbleKind { RB_HURT = 1, RB_HURT_WATER, RB_BURN, RB_SHOCK, RB_SQUISH, RB_DEAD, RB_FALL_OUT, RB_BONK, RB_QUAKE, RB_STAR, RB_COIN, RB_LAND, RB_CANNON, RB_STUCK, RB_POUND };
static NSMapTable<GCController *, CHHapticEngine *> *g_haptic_engines;
static CHHapticEngine *haptic_engine(GCController *c) {
    if (!c || !c.haptics) return nil;
    if (!g_haptic_engines) g_haptic_engines = [NSMapTable weakToStrongObjectsMapTable];
    CHHapticEngine *e = [g_haptic_engines objectForKey:c];
    if (e) return e;
    e = [c.haptics createEngineWithLocality:GCHapticsLocalityDefault];
    if (!e) return nil;
    e.playsHapticsOnly = YES;
    e.autoShutdownEnabled = YES;   // (idle, it stops; a player started starts it again)
    __weak CHHapticEngine *we = e;
    e.resetHandler = ^{ [we startAndReturnError:nil]; };
    NSError *err = nil;
    if (![e startAndReturnError:&err]) {
        std::fprintf(stderr, "sm64ds: rumble: the controller's haptics would not start (%s)\n", err.localizedDescription.UTF8String);
        return nil;
    }
    [g_haptic_engines setObject:e forKey:c];
    return e;
}
void rumble_play(GCController *c, int kind, float s) {
    CHHapticEngine *eng = haptic_engine(c);
    if (!eng) return;
    NSMutableArray<CHHapticEvent *> *ev = [NSMutableArray array];
    NSMutableArray<CHHapticParameterCurve *> *curves = [NSMutableArray array];
    auto tap = [&](float t, float i, float sh) {
        [ev addObject:[[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticTransient parameters:@[
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:std::clamp(i * s, 0.f, 1.f)],
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:sh]] relativeTime:t]];
    };
    auto hum = [&](float t, float len, float i, float sh, bool fade) {   // (fade: its strength falling to nothing by its end)
        [ev addObject:[[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous parameters:@[
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:std::clamp(i * s, 0.f, 1.f)],
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:sh]] relativeTime:t duration:len]];
        if (fade)
            [curves addObject:[[CHHapticParameterCurve alloc] initWithParameterID:CHHapticDynamicParameterIDHapticIntensityControl controlPoints:@[
                [[CHHapticParameterCurveControlPoint alloc] initWithRelativeTime:t value:1],
                [[CHHapticParameterCurveControlPoint alloc] initWithRelativeTime:t + len value:0]] relativeTime:0]];
    };
    switch (kind) {
    case RB_HURT: tap(0, 1, 0.5f); hum(0, 0.22f, 0.75f, 0.3f, true); break;
    case RB_HURT_WATER: hum(0, 0.25f, 0.55f, 0.2f, true); break;
    case RB_BURN: tap(0, 1, 0.7f); hum(0, 0.55f, 0.65f, 0.6f, true); for (int i = 1; i < 5; ++i) tap(0.1f * i, 0.5f, 0.8f); break;
    case RB_SHOCK: hum(0, 0.6f, 0.7f, 1, false); for (int i = 0; i < 12; ++i) tap(0.05f * i, 0.6f, 1); break;
    case RB_SQUISH: tap(0, 1, 0.2f); hum(0, 0.3f, 0.85f, 0.1f, true); break;
    case RB_DEAD: hum(0, 0.7f, 0.85f, 0.2f, true); break;
    case RB_FALL_OUT: hum(0, 0.45f, 0.5f, 0.1f, true); break;
    case RB_BONK: tap(0, 0.9f, 0.6f); break;
    case RB_QUAKE: tap(0, 1, 0.1f); hum(0, 1.1f, 0.9f, 0.05f, true); break;
    case RB_STAR: tap(0, 0.6f, 0.9f); tap(0.12f, 0.75f, 0.9f); tap(0.24f, 1, 0.9f); hum(0.24f, 0.35f, 0.5f, 0.8f, true); break;
    case RB_COIN: tap(0, 0.3f, 1); break;
    case RB_LAND: tap(0, 1, 0.3f); hum(0, 0.1f, 0.6f, 0.2f, true); break;
    case RB_CANNON: tap(0, 1, 0.4f); hum(0, 0.35f, 0.85f, 0.2f, true); break;
    case RB_STUCK: tap(0, 0.85f, 0.2f); hum(0, 0.2f, 0.6f, 0.1f, true); break;
    case RB_POUND: tap(0, 1, 0.35f); hum(0, 0.16f, 0.75f, 0.15f, true); break;
    default: return;
    }
    NSError *err = nil;
    CHHapticPattern *pat = [[CHHapticPattern alloc] initWithEvents:ev parameterCurves:curves error:&err];
    id<CHHapticPatternPlayer> pl = pat ? [eng createPlayerWithPattern:pat error:&err] : nil;
    if (!pl || ![pl startAtTime:CHHapticTimeImmediate error:&err]) {
        static int warned;
        if (warned++ < 3) std::fprintf(stderr, "sm64ds: rumble: %s\n", err ? err.localizedDescription.UTF8String : "no pattern");
    }
}

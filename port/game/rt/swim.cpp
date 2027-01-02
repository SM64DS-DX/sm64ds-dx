// Modern 3D's swimming (Controls -> Movement), after Super Mario Odyssey's: the stick swims him level toward where it is
// pushed, jump swims up (each press a kick, held it keeps rising), crouch is a ground pound straight down, crouch then
// attack a quick dash, and with nothing pressed he sinks slowly or floats at the surface. He keeps his speed going in, and out with
// a jump. The stick only: the d-pad, the
// other modes, VS and Play as on the DS swim as the DS does. The attack, and the shell once he holds it, stay the DS's
// states; so do the air meter, the currents and the height of the jump out of the water.
// daPly_c::St_Swim_Main calls these (hostfix_manual.json); units are the game's, 20.12 a DS step
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "Sound.h"
#include "dExtAnm2Model_c.h"
#include "daPly_c.h"
#include "movement.h"
#include "runtime.h"

extern "C" uint8_t gActivePlayerSlot;
extern "C" uint8_t data_0209f498[];   // (ControllerInput[4], 0x18 each)
extern int data_0209f32c;             // (the water's surface)
using rt::g_frames;

namespace {
// Odyssey's numbers (OdysseyDecomp PlayerConst, a 60 fps frame's) at the DS's scale: two frames a step, and the DS's run
// of 36 a step against Odyssey's 14 a frame
constexpr double kV = 2 * 9 / 7.0, kA = 2 * kV;
constexpr double kTop = 7.5 * kV, kAccel = 0.25 * kA, kGlide = 0.975 * 0.975;   // (level: SwimHighSpeedMaxH, AccelH, BrakeRateH)
constexpr double kTopFloating = 9 * kV, kEnter = 0.95 * 0.95;                   // (at the surface: SwimSurfaceSpeedMaxH; over the top: FallInBrakeH)
constexpr double kRise = 7.5 * kV, kRiseAccel = 0.6 * kA, kRiseSteps = 5;       // (SwimRiseSpeedMax, RisePower, RiseFrame 10)
constexpr double kSinkAccel = 0.25 * kA;                                        // (SwimGravity)
// Sinking is slower than Odyssey's 6.5 a frame, and none while the stick swims him: the DS's water is small, with level
// tunnels to swim along. Crouch held sinks him at the DS's fastest
constexpr double kSink = 5, kSinkHeld = 12;
// The ground pound (SwimDive): a moment's wind-up, 26.5 a frame for 15 frames, then x0.875 a frame to 1.25. Its speed is
// not scaled up by the run: 585 units down is deep for the DS's water already. Crouch let go slows it at once: a tap is a short drop, for the DS's tunnels
// and rings
constexpr double kPoundWind = 4, kPound = 26.5 * 2, kPoundHold = 7.5, kPoundBrake = 0.875 * 0.875, kPoundEnd = 1.25 * 2;
constexpr double kPoundCancel = 5;                                              // (ButtonValidFrame 10: jump ends it from here)
// The dash (SwimHeadSliding, Quick Swim): 15 a frame for 15 frames, easing to 10 over 45; no turning, no sinking
constexpr double kDash = 15 * kV, kDashHold = 7.5, kDashEnd = 10 * kV, kDashBrake = 15;
constexpr double kFloat = 60;      // (this far under his floating height, and not diving, he is drawn up to it)
constexpr double kDeg = 32768.0 / 180.0;
constexpr int kAnimIn = 0xa7, kAnimWait = 0xa8, kAnimStroke = 0xa9, kAnimKick = 0xa6, kAnimRest = 0xab;
constexpr int kAnimPoundWind = 0x3b, kAnimPoundFall = 0x3d, kOnce = 0x40000000;
constexpr double kOut = 18;        // (the jump out of the water's own speed along, the DS's)
constexpr uint16_t kAttack = 1, kJump = 0x802, kJumpPress = 2, kCrouch = 0x400;

enum Phase { kSwim, kPounding, kDashing };
struct Swim { const void *pl; uint64_t seen; Phase phase; double vy, t, rise; };
Swim g_swim[4];
int32_t g_swim_in[4];   // (each player's speed along as he went in)

const uint8_t *pad() { return data_0209f498 + (gActivePlayerSlot & 3) * 0x18; }
uint16_t held() { return *reinterpret_cast<const uint16_t *>(pad() + 4); }
uint16_t pressed() { return *reinterpret_cast<const uint16_t *>(pad() + 6); }
double toward(double v, double to, double by) { return v < to ? std::min(to, v + by) : std::max(to, v - by); }

// whether Modern swims him now: not with a shell held or grabbed (mStateStep 7, 8), nor for a player on the d-pad
bool swim_on(const daPly_c *pl) {
    return rt::move_mode() == 2 && !rt::move_dpad() && pl->mStateStep != 7 && pl->mStateStep != 8;
}
// his state, picked up from the DS's speed and pitch when Modern takes over: the fall into the water, a shell let go
Swim &swim_of(daPly_c *pl) {
    Swim &s = g_swim[gActivePlayerSlot & 3];
    if (s.pl != pl || s.seen + 4 < g_frames || pl->mStateStep == 0) {
        const double a = pl->mPrevAngleX / kDeg * 3.14159265358979 / 180, v = pl->mPrevVertSpeed / 4096.0;
        s = {pl, g_frames, kSwim, 0, 0, 0};
        if (pl->mStateStep == 0) {   // (St_Swim_Init: the fall's speed, straight down)
            s.vy = v;
            pl->mPrevVertSpeed = g_swim_in[gActivePlayerSlot & 3];
            g_swim_in[gActivePlayerSlot & 3] = 0;
            pl->mStateStep = 1;
            pl->mStateTimer = 0;
        } else {
            s.vy = -v * std::sin(a);
            pl->mPrevVertSpeed = static_cast<int>(v * std::cos(a) * 4096);
        }
        pl->mPrevAngleX = 0;
    }
    s.seen = g_frames;
    return s;
}
void anim(daPly_c *pl, int id, int flags, double speed, int ease) {
    if (!pl->IsAnim(id)) rt::move_pose_ease(pl, ease);
    pl->SetAnim(id, flags, static_cast<int>(speed * 4096), 0);
}
// the pose for what he is doing: kicking along or up, a stroke at each press of jump, treading water
void pose(daPly_c *pl, const Swim &s, double v, bool stroke) {
    const bool moving = rt::move_tilt() > 0 || s.rise > 0 || (held() & kJump) || v > 6;
    if (stroke) {
        pl->SetAnim(kAnimStroke, kOnce, 0x1000, 0);
        rt::move_pose_ease(pl, 2);
        Sound::PlayBank0(0x14, pl->mCamSpacePos);
    } else if (pl->IsAnim(kAnimStroke) && !pl->FinishedAnim() && moving) {
    } else if (moving) {
        anim(pl, kAnimKick, 0, std::clamp(std::hypot(v, s.vy) / 12, 0.7, 2.0), 4);
        if (pl->mModels.mBodyModels[pl->GetBodyModelID(static_cast<uint8_t>(pl->param1), 0)]->WillHitFrame(0)) Sound::PlayBank0(0x15, pl->mCamSpacePos);
    } else if (pl->IsAnim(kAnimWait) || ((pl->IsAnim(kAnimRest) || pl->IsAnim(kAnimIn)) && pl->FinishedAnim())) {
        anim(pl, kAnimWait, 0, 1, 4);
    } else if (!pl->IsAnim(kAnimRest) && !pl->IsAnim(kAnimIn)) {
        anim(pl, kAnimRest, kOnce, 1, 5);
    }
    pl->mStateStep = moving ? 3 : 1;
}
}  // namespace

extern "C" int sm64ds_swim_modern(const void *pl) { return swim_on(static_cast<const daPly_c *>(pl)); }
// the same for a player whose stick is being read (sm64ds_stick_apply: whoever is active)
extern "C" int sm64ds_swim_stick(const void *pl) {
    const int step = static_cast<const daPly_c *>(pl)->mStateStep;
    return rt::move_mode_set() == 2 && step != 7 && step != 8;
}

// daPly_c::St_Swim_Init, before it stops him: the speed he goes in with, along the way he faces
extern "C" void sm64ds_swim_in(const daPly_c *pl) {
    const double a = static_cast<int16_t>(pl->mPrevAngleY - pl->mAngleY) / kDeg * 3.14159265358979 / 180;
    g_swim_in[gActivePlayerSlot & 3] = static_cast<int>(std::clamp(pl->mHorzSpeed * std::cos(a), 0.0, 48.0 * 4096));
}
// daPly_c::St_SideFlip_Main, which is the jump out of the water's too: 1 when Modern steers it as any jump
extern "C" int sm64ds_swim_jump() { return rt::move_mode_set() == 2 && !rt::move_dpad(); }

// daPly_c::func_ov002_020cd71c: his heading turned to the stick's, at most 15 degrees a step (SwimRotSpeedMax), quicker to
// answer a turn about; banked a little into it. 1 when it did
extern "C" int sm64ds_swim_turn(daPly_c *pl) {
    if (!swim_on(pl)) return 0;
    const Swim &s = swim_of(pl);
    const double share = rt::move_share(), gap = static_cast<int16_t>(pl->mDesiredAngleY - pl->mAngleY) / kDeg;
    const bool steer = rt::move_tilt() > 0 && s.phase != kDashing;
    const double want = steer ? std::clamp(gap / 3, -15.0, 15.0) : 0.0;
    double w = toward(pl->mAngleYSpeed / kDeg, want, (std::fabs(gap) > 80 ? 6.0 : 3.0) * share);
    if (steer && std::fabs(w * share) > std::fabs(gap)) w = gap;
    pl->mAngleYSpeed = static_cast<int16_t>(std::lround(w * kDeg));
    pl->mAngleY = static_cast<int16_t>(pl->mAngleY + std::lround(w * share * kDeg));
    pl->mPrevAngleY = pl->mAngleY;
    pl->mAngleZ = static_cast<int16_t>(std::lround(std::clamp(-2.0 * w, -25.0, 25.0) * kDeg));
    return 1;
}
// daPly_c::func_ov002_020cd550: the pitch he is drawn at (and travels at, for what reads it): along his own path
extern "C" int sm64ds_swim_pitch(daPly_c *pl, int ds) {
    if (!swim_on(pl)) return ds;
    const Swim &s = swim_of(pl);
    if (s.phase != kSwim) return 0;
    const double v = std::max(pl->mPrevVertSpeed / 4096.0, 0.0);
    if (s.vy < 0 ? s.vy > -kSink - 1 || v < 3 : s.vy < 2) return 0;   // (sinking slowly, or drawn up to the surface: level)
    return static_cast<int>(std::clamp(-std::atan2(s.vy, v + 3) * 180 / 3.14159265358979, -60.0, 45.0) * kDeg);
}

// A step of Modern's swimming, in place of the DS's strokes: 1 when it was the whole step. The attack (mStateStep 5, 6)
// and the throw (9) are left to the DS's states; sm64ds_swim_drift keeps them level
extern "C" int sm64ds_swim_step(daPly_c *pl) {
    if (!swim_on(pl)) return 0;
    Swim &s = swim_of(pl);
    if (pl->mStateStep >= 5) { s.phase = kSwim; s.rise = 0; return 0; }
    const double share = rt::move_share(), k = 0.5 + 0.5 * pl->func_ov002_020cedb0(0x10000) / 65536.0;   // (each
    // character's own swimming, half the DS's gap: its Luigi, half as fast again, is a blur at Odyssey's speeds)
    const double tilt = rt::move_tilt(), under = (data_0209f32c - 0x50000 - pl->mPosY) / 4096.0;   // (under where he floats)
    const uint16_t press = pressed(), hold = held();
    double v = pl->mPrevVertSpeed / 4096.0;
    const bool ground = pl->mMeshClsn.IsOnGround() != 0;
    bool stroke = false;

    if (s.phase != kDashing && (press & kAttack) && (s.phase == kPounding || (hold & kCrouch))) {
        if (tilt > 0) pl->mAngleY = pl->mPrevAngleY = pl->mDesiredAngleY;
        s.phase = kDashing; s.t = 0; s.vy = 0; s.rise = 0;
        v = kDash * k;
        pl->mAngleYSpeed = 0;
        Sound::PlayBank0(0x14, pl->mCamSpacePos);
    } else if (s.phase == kSwim && (press & kAttack)) {   // (the DS's own attack and grab)
        rt::move_pose_ease(pl, 2);
        s.rise = 0;
        pl->func_ov002_020cd364();
        return 0;
    } else if (s.phase == kSwim && (press & kCrouch) && !ground) {
        s.phase = kPounding; s.t = 0; s.vy = 0; s.rise = 0;
        rt::move_pose_ease(pl, 2);
        pl->SetAnim(kAnimPoundWind, kOnce, 0x1000, 0);
        Sound::PlayBank0(6, pl->mCamSpacePos);
    }
    if (s.phase != kSwim) s.t += share;

    if (s.phase == kPounding) {
        v *= std::pow(0.6, share);
        if (s.t >= kPoundWind) {
            if (s.vy == 0) { s.vy = -kPound; anim(pl, kAnimPoundFall, kOnce, 1, 2); Sound::PlayBank0(0x14, pl->mCamSpacePos); }
            else if (s.t > kPoundWind + kPoundHold || !(hold & kCrouch)) s.vy *= std::pow(kPoundBrake, share);
            if (ground || s.vy > -kPoundEnd || (s.t > kPoundWind + kPoundCancel && (press & kJumpPress))) {
                if (ground) s.vy = 0;
                s.phase = kSwim;
            }
        }
    }
    if (s.phase == kDashing) {
        if (s.t > kDashHold) v = toward(v, kDashEnd * k, (kDash - kDashEnd) * k / kDashBrake * share);
        s.vy = 0;
        anim(pl, kAnimKick, 0, 2.2, 3);
        pl->mStateStep = 3;
        if ((press & kJumpPress) || s.t > kDashHold + kDashBrake || (s.t > kDashHold && tilt == 0)) s.phase = kSwim;
    }
    if (s.phase == kSwim) {
        if (pl->func_ov002_020ce324()) {   // (jump at the surface: out of the water, straight up with the stick let go)
            pl->mHorzSpeed = static_cast<int>(std::max(v, tilt > 0 ? kOut : 0.0) * 4096);
            return 1;
        }
        if (press & kJumpPress) { stroke = s.rise <= 0; s.rise = kRiseSteps; }
        if (tilt > 0) {   // (pushed away from where he faces he slows first, and turns)
            const double ahead = std::cos(static_cast<int16_t>(pl->mDesiredAngleY - pl->mAngleY) / kDeg * 3.14159265358979 / 180);
            const double top = (under < kFloat ? kTopFloating : kTop) * k, want = top * tilt * std::max(0.0, ahead);
            v = v > top && want > top * 0.5 ? std::max(want, v * std::pow(kEnter, share)) : toward(v, want, (v > want ? 1.5 : 1.0) * kAccel * k * share);
        } else {
            v = std::max(0.0, v * std::pow(kGlide, share) - 0.1 * share);
        }
        const bool dive = (hold & kCrouch) != 0;
        if (s.rise > 0 || (hold & kJump)) {
            s.vy = toward(s.vy, kRise * k, (s.vy < 0 ? 2 : 1) * kRiseAccel * share);
            s.rise -= share;
        } else if (under < kFloat && !dive && s.vy > -kSinkHeld) {
            s.vy = toward(s.vy, 1.5, kSinkAccel * share);   // (the DS's own rise to the surface)
        } else {
            const double want = dive ? -kSinkHeld : tilt > 0 ? 0 : -kSink;
            s.vy = toward(s.vy, want, (s.vy < want ? 5.0 : kSinkAccel) * share);   // (a fall into the water stops as the DS's)
        }
        if (ground && s.vy < 0) s.vy = 0;
        pose(pl, s, v, stroke);
    }

    pl->mPrevVertSpeed = static_cast<int>(std::lround(v * 4096));
    pl->mHorzSpeed = pl->mPrevVertSpeed;
    pl->mVertSpeed = static_cast<int>(std::lround(s.vy * 4096));
    pl->mTerminalVelocity = s.phase == kPounding ? -0x40000 : -0x32000;   // (the DS's swim stops at 12 a step)
    if (pl->func_ov002_020ce5f8()) return 1;
    if (pl->mVertSpeed == 0 && s.vy > 0 && under <= 0) s.vy = 0;   // (held at the surface)
    pl->AdvanceAnims();
    return 1;
}
// the attack and the throw: the DS's speed, level, his rise or fall dying away. 1 when it set them
extern "C" int sm64ds_swim_drift(daPly_c *pl) {
    if (!swim_on(pl)) { pl->mTerminalVelocity = -0xc000; return 0; }
    Swim &s = swim_of(pl);
    s.vy = toward(s.vy, 0, kAccel * 2 * rt::move_share());
    pl->mHorzSpeed = pl->mPrevVertSpeed;
    pl->mVertSpeed = static_cast<int>(std::lround(s.vy * 4096));
    return 1;
}

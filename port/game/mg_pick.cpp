// Touchless mode's minigames: what a game lets you pick, for the D-pad's cursor (game_rt.cpp mg_pad). On the DS
// you touched a head, a card, a cup; here the D-pad moves a halo between them and A touches the one it is on. Each
// game's list comes from its own scene, read through its header's members, and only while that game reads touches
// there (the state its touch check runs in); a thing that moves (Wanted's heads, the Wigglers, the Bob-ombs) is
// listed where it is now, and keeps its id so the cursor stays on it.
#include <algorithm>
#include <cstdlib>
#include "dScMgLuigi_c.h"
#include "dScMgCup_c.h"
#include "dScMgSlot1_c.h"
#include "dScMgSlot3_c.h"
#include "dScMgSound_c.h"
#include "dScMgRoulette_c.h"
#include "dScMg3DEsp_c.h"
#include "dScMgHanachan_c.h"
#include "dScMgFlower_c.h"
#include "dScMgBomroom_c.h"
#include "dScMgMemory_c.h"
#include "dScMgMemory2_c.h"
#include "dScMgCard_c.h"
#include "dScMgBSC_c.h"
#include "dScMgMCarlo_c.h"
#include "dScMgMCarlo2_c.h"
#include "dScMgPanel_c.h"
#include "dScMgCoin_c.h"
#include "dMgJump3DMario_c.h"
#include "dScMgAmida_c.h"
#include "dScMgTeresa_c.h"
#include "dScMgPachinko_c.h"
#include "dScMgPachinko2_c.h"
#include "TrmpLine.h"
#include "dMgTrmpln3DMario_c.h"
#include "dMgTrmpln2Mario_c.h"
#include "dFdBrightness_c.h"

#include <cmath>
#include <cstdint>
#include <cstdio>

extern int sHanaFieldWigglerCount;
extern int sMCarloPickAllowed, sMCarloDealProgress, sMCarlo2PickAllowed, sMCarlo2DealProgress;
extern dMgMCarloCardObj_c *sMCarloCards;
extern dMgMCarlo2CardObj_c *sMCarlo2Cards;
extern Vector2 sRouletteTiles[37];
extern "C" int sMgCoinsBetPlaced, gMgCoinsInPlay;
// BET is on screen only while MgCoins_Draw draws it: coins in play and the bet not yet placed (a cleared table
// between hands has neither, and a halo there would ring empty felt)
static bool bet_shown() { return sMgCoinsBetPlaced == 0 && gMgCoinsInPlay != 0; }
extern int sJump3DMarioCount;
extern char *sJump3DMarioPool;
extern Jump3DState pmf_dMgJump3DMario_c_StateMove, pmf_dMgJump3DMario_c_StateHold;

// x, y the tap point; w, h the thing's own size round its middle, x + vx, y + vy (the cursor's halo hugs it); r its
// corners' round (-1 the halo's own guess), a its long side's turn (256 a full turn, clockwise: the flower's petals)
// trace: the halo round the thing's own outline, from the sprites drawing it (game_rt.cpp mg_trace) -- 1 the sprites
// mostly in its box, 2 only those in the main one's colours, 0 the box (a thing the backgrounds draw, a point)
struct MgPick { int16_t x, y, w, h, id; int16_t vx = 0, vy = 0, r = -1, a = 0, trace = 1; };

namespace {
struct Out {
    MgPick *p;
    int n, max;
    void add(int x, int y, int w, int h, int id, int r = -1, int vx = 0, int vy = 0, int a = 0, int trace = 1) {
        if (n >= max) return;
        if (x < 0 || x > 255 || y < 0 || y > 191) return;   // (off the touch screen: drifted past an edge)
        p[n++] = {(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, (int16_t)id, (int16_t)vx, (int16_t)vy, (int16_t)r, (int16_t)a, (int16_t)trace};
    }
};
}

// A Wiggler's place to pick it by: its head while on the screen, else its segment on the screen nearest the head --
// the game takes a touch within 20 dots of any of its five segments (Wiggler::HitTest). false: none of it
// on the screen
static bool hana_point(const dScMgHanachan_c::Wiggler &w, int &x, int &y) {
    for (int k = 0; k < 5; ++k) {
        const int sx = w.seg[k].x >> 12, sy = w.seg[k].y >> 12;
        if (sx >= 6 && sx <= 249 && sy >= 6 && sy <= 185) { x = sx; y = sy; return true; }
    }
    return false;
}

// scene: the minigame's scene id; sc its scene (gMgScene). Returns how many, 0 when nothing can be picked now
extern "C" int sm64ds_mg_pick(int scene, void *sc, MgPick *out, int max) {
    if (!sc) return 0;
    Out o{out, 0, max};
    switch (scene) {
    case 0x16e: {   // Wanted: the heads (CheckTouch: +-16 round each; a flashing miss is not one)
        dScMgLuigi_c *s = static_cast<dScMgLuigi_c *>(sc);
        if (s->mState != dScMgLuigi_c::STATE_PLAY) break;
        // SM64DS_MG_WANTED_TARGET (scripted test runs): only the wanted one, so A on the cursor wins each round
        static const bool only_target = std::getenv("SM64DS_MG_WANTED_TARGET") != nullptr;
        // a head half off an edge (level 10's row along the top) can be picked as on the DS: the touch on the screen's
        // edge, still within its +-16, the halo on the head itself (you can't actually select any)
        auto head = [&](int i) {
            if (s->mActive[i] != 1 || s->mKind[i] == dScMgLuigi_c::PICTURE_FLASH) return;
            const int x = s->mPosX[i] >> 12, y = s->mPosY[i] >> 12, tx = std::clamp(x, 0, 255), ty = std::clamp(y, 0, 191);
            if (std::abs(x - tx) < 16 && std::abs(y - ty) < 16) o.add(tx, ty, 32, 32, i, 16, x - tx, y - ty);
        };
        if (only_target && s->mTarget >= 1 && s->mTarget <= 120) { head(s->mTarget - 1); break; }
        for (int i = 0; i < 120; ++i) head(i);
        break;
    }
    case 0x169: {   // Where's Yoshi: the three blocks (their touch box sits left of and above the point: x -40..+16, y -32..+24)
        dScMgCup_c *s = static_cast<dScMgCup_c *>(sc);
        if (s->mState != 4) break;
        for (int i = 0; i < 3; ++i) o.add((s->mCup[i].x >> 12) - 12, (s->mCup[i].y >> 12) - 4, 56, 56, i, 6, 0, 0, 0, 2);   // (not its shadow)
        break;
    }
    case 0x16c: {   // the slot machine: the spinning reels, and BET before the first reel stops
        dScMgSlot1_c *s = static_cast<dScMgSlot1_c *>(sc);
        if (s->mState != 3) break;
        static const int rx[3] = {56, 128, 200};
        for (int i = 0; i < 3; ++i) if (s->mReelSpinning[i] == 1 && s->mStoppedReelCount < 3) o.add(rx[i], 120, 64, 64, i, 6, 0, 0, 0, 0);   // (the reel's window: its pictures scroll through it)
        if (s->mStoppedReelCount == 0) o.add(0x90, 0xb0, 34, 20, 10, 3);
        break;
    }
    case 0x16d: {   // the face slider: the three strips (any x)
        dScMgSlot3_c *s = static_cast<dScMgSlot3_c *>(sc);
        if (s->mState != 1) break;
        for (int i = 0; i < 3; ++i) if (s->mReelSpinning[i] == 1) o.add(128, 76 + 24 * i, 250, 24, i, 3);   // (the strip edge to edge)
        break;
    }
    case 0x16f: {   // the sound game: the closed chests, two opens a turn
        dScMgSound_c *s = static_cast<dScMgSound_c *>(sc);
        if (s->mState != 1 || s->mTouchCount >= 2) break;
        for (int i = 0; i < 10; ++i)
            if (s->mNotes[i].alive && s->mNotes[i].state == 0) o.add(s->mNotes[i].x >> 12, s->mNotes[i].y >> 12, 46, 36, i, 4, 0, 7);   // (the chest sits below its point)
        break;
    }
    case 0x17f: {   // roulette: the board's squares, while a racer is still to be placed (a tap puts the next one there)
        dScMgRoulette_c *s = static_cast<dScMgRoulette_c *>(sc);
        if (s->mPhase != 2) break;
        bool waiting = false;
        for (int i = 0; i < s->mRacerCount && i < 5; ++i) if (s->mRacers[i].state == 1 && s->mRacers[i].tile == 0x25) waiting = true;
        if (!waiting) break;
        for (int i = 0; i < 37; ++i) {
            int x = sRouletteTiles[i].x >> 12, y = sRouletteTiles[i].y >> 12;
            if (i == 0x23 || i == 0x24) { o.add(72, y, 28, 76, i, 4); continue; }   // (the two long bets: their listed x fails the test)
            if (i < 12) o.add(x, y, 44, 36, i, 3);   // a square: inside its lines
            else o.add(x, y, 14, 14, i, 7, 0, 0, 0, 0);   // a line or a corner between squares: a ring on the point
        }
        break;
    }
    case 0x185: {   // the cards in the water
        dScMg3DEsp_c *s = static_cast<dScMg3DEsp_c *>(sc);
        if (s->mRoundState != 1 || s->mPhase != 2) break;
        for (int i = 0; i < 5; ++i)
            if (s->mCards[i].mActive && s->mCards[i].mState == 1) o.add(s->mCards[i].mX >> 12, s->mCards[i].mY >> 12, 30, 52, i, 4, 0, 0, 0, 2);   // (not the bubbles passing)
        break;
    }
    case 0x182: {   // Hanachan: the Wigglers' heads (a 20-dot round each segment; the head's)
        dScMgHanachan_c *s = static_cast<dScMgHanachan_c *>(sc);
        if (s->mPhase != &dScMgHanachan_c::Phase_Play) break;
        for (int i = 0; i < sHanaFieldWigglerCount && i < 15; ++i) {
            int x, y;
            if (s->mWiggler[i].IsStarVisible() && hana_point(s->mWiggler[i], x, y)) o.add(x, y, 34, 34, i, 17);
        }
        break;
    }
    case 0x186: {   // the flower: the petals still on it
        dScMgFlower_c *s = static_cast<dScMgFlower_c *>(sc);
        if (s->mState != 0 || s->mHoldTimer > 0x14 || s->mHeldPetal != -1) break;
        for (int i = 0; i < 22; ++i)
            if (s->mPetals[i].active && !s->mPetals[i].released && s->mPetals[i].held != 1) {
                // a petal points out from the flower's middle (128, 96; DealPetals): the halo an oval along it, past the face
                const int x = s->mPetals[i].x >> 12, y = s->mPetals[i].y >> 12;
                const float ang = std::atan2((float)(y - 96), (float)(x - 128));
                o.add(x, y, 44, 32, i, 16, (int)std::lround(2 * std::cos(ang)), (int)std::lround(2 * std::sin(ang)),
                      (int)std::lround(ang * 128 / 3.14159265f) & 255);
            }
        break;
    }
    case 0x172: {   // Bob-omb sorting: the walking Bob-ombs (A takes one, then Left / Right carries it to that pen -- mg_pad)
        dScMgBomroom_c *s = static_cast<dScMgBomroom_c *>(sc);
        if (s->mSceneState != 2 || s->mDispatchDelay != 0 || s->mHeldColor != 0xff || s->mFusesFrozen) break;
        for (int i = 0; i < 0x70; ++i) {
            const dScMgBomroom_Bomb &b = s->mBombs[i];
            if (b.active && b.visible && b.state == 1 && b.fuse != 0) o.add(b.x >> 12, b.y >> 12, 26, 32, i, 10);
        }
        break;
    }
    case 0x16a: {   // Memory Match: the face-down cards
        dScMgMemory_c *s = static_cast<dScMgMemory_c *>(sc);
        if (s->mState != 2 || s->mSelectedCount >= 2) break;
        for (int i = 0; i < 12; ++i) if (s->mCards[i].active && s->mCards[i].state == 2) o.add(s->mCards[i].x >> 12, s->mCards[i].y >> 12, 32, 46, i, 4);
        break;
    }
    case 0x16b: {
        dScMgMemory2_c *s = static_cast<dScMgMemory2_c *>(sc);
        if (s->mState != 2 || s->mSelectedCount >= 2) break;
        for (int i = 0; i < 20; ++i) if (s->mCards[i].active && s->mCards[i].state == 2) o.add(s->mCards[i].x >> 12, s->mCards[i].y >> 12, 32, 46, i, 4);
        break;
    }
    case 0x17b: {   // Picture Poker: BET, the hand (each card toggles to be swapped), DRAW / HOLD
        dScMgCard_c *s = static_cast<dScMgCard_c *>(sc);
        if (s->mState > 4) break;
        if (bet_shown()) o.add(30, 42, 36, 36, 20, 6, -9, 7);   // BET (MgCoins: x < 64, y < 80): the halo round its triangle, not the coins
        if (s->mState == 4) {
            for (int i = 0; i < 5; ++i)
                if (s->mArray1[i].mState == 2 || s->mArray1[i].mState == 3) o.add((s->mArray1[i].mX >> 12) + 24, (s->mArray1[i].mY >> 12) + 24, 32, 48, i, 4);
            // (DRAW / HOLD / HIT: the box -- the button is its two end sprites and its word sprite over a bar the
            // backgrounds draw, so a trace of the sprites broke the halo in three)
            o.add(0x80, 0x58, 144, 30, 10, 5, 0, 0, 0, 0);
        }
        break;
    }
    case 0x184: {   // Lucky Stars: the two cards (and BET while you can)
        dScMgBSC_c *s = static_cast<dScMgBSC_c *>(sc);
        if (s->mState > 2) break;
        if (bet_shown()) o.add(30, 42, 36, 36, 20, 6, -9, 7);
        if (s->mState == 2) { o.add(88, 96, 32, 48, 0, 4); o.add(168, 96, 32, 48, 1, 4); }
        break;
    }
    case 0x17d: {   // the card pairs: the dealt cards, in board order (a list, not the array)
        if (sMCarloPickAllowed != 1) break;
        int k = 0, cnt = sMCarloDealProgress >> 12;
        for (dMgMCarloCardObj_c *c = sMCarloCards; c && k < cnt && k < 20; c = c->mNext, ++k)
            if ((c->mState == 2 || c->mState == 3) && c->mSlot == k) o.add((c->mX >> 12) + 24, (c->mY >> 12) + 25, 32, 48, k, 4);
        break;
    }
    case 0x17e: {
        if (sMCarlo2PickAllowed != 1) break;
        int k = 0, cnt = sMCarlo2DealProgress >> 12;
        for (dMgMCarlo2CardObj_c *c = sMCarlo2Cards; c && k < cnt && k < 20; c = c->mNext, ++k)
            if ((c->mState == 2 || c->mState == 3) && c->mSlot == k) o.add((c->mX >> 12) + 24, (c->mY >> 12) + 25, 32, 48, k, 4);
        break;
    }
    case 0x17c: {   // the panels
        dScMgPanel_c *s = static_cast<dScMgPanel_c *>(sc);
        if (s->mState != 2) break;
        for (int i = 0; i < s->mCount && i < 0x24; ++i) o.add(s->mX[i] >> 12, s->mY[i] >> 12, 32, 32, i, 4);
        break;
    }
    case 0x17a: {   // Coincentration: the coins still to take (Coin_StateWaitTouch: phase 2, +-16 round each)
        dScMgCoin_c *s = static_cast<dScMgCoin_c *>(sc);
        if (s->mPhase != 2) break;
        for (int i = 0; i < 24; ++i) {
            const dScMgCoin_Coin &c = s->mCoins[i];
            if (c.placed && c.visible && !c.collected && c.state == 0) o.add(c.x >> 12, c.y >> 12, 32, 32, i, 3);   // (the block it hides in)
        }
        break;
    }
    default: break;
    }
    return o.n;
}

// The two Bounce games (0x174, 0x175): the Marios a tap would bounce now -- falling (StateMove reads a tap within 24
// dots of him across, and from 70 above his feet to 6 below) or tumbling off a Shy Guy (StateHold: a tap there cuts the
// tumble short) -- while on the touch screen. x, y: his screen point (his feet); id: his slot in the pool (the game's
// own stride, 0xb8)
extern "C" const void *sm64ds_mg_jump_mario(int id) { return sJump3DMarioPool && id >= 0 && id < 3 ? sJump3DMarioPool + id * 0xb8 : nullptr; }
extern "C" int sm64ds_mg_jump(int scene, MgPick *out, int max) {
    if ((scene != 0x174 && scene != 0x175) || !sJump3DMarioPool) return 0;
    int n = 0;
    for (int i = 0; i < sJump3DMarioCount && i < 3 && n < max; ++i) {
        const dMgJump3DMario_c *m = reinterpret_cast<const dMgJump3DMario_c *>(sJump3DMarioPool + i * 0xb8);
        if (!m->mVisible || !(m->mState == pmf_dMgJump3DMario_c_StateMove || m->mState == pmf_dMgJump3DMario_c_StateHold)) continue;
        if (m->mScreenY < 4 || m->mScreenY >= 0xbc || m->mScreenX < 0 || m->mScreenX > 255) continue;
        out[n++] = {m->mScreenX, m->mScreenY, 0, 0, (int16_t)i};
    }
    return n;
}

// Mario's Slides (Amida, both entries): what the pad's rung needs of the board (game_rt.cpp mg_pad). out[0] whether
// a rung can be drawn now (in play, GO! not pressed, under the game's 255), [1] the drawing's foot (the pen's y stops
// short of it), [2] the GO! entry (Rec Room row 24: drawn first, then GO!), [3] GO! pressed
extern "C" void sm64ds_mg_slides(void *sc, int *out) {
    const dScMgAmida_c *s = static_cast<const dScMgAmida_c *>(sc);
    out[0] = s && s->mState == 1 && !s->mHurry && s->mLineCount < 0xff;
    out[1] = s ? s->mLineEndY : 0;
    out[2] = s && (s->param1 & 0xff) == 2;
    out[3] = s && s->mHurry;
}
// Whether the game would take a rung across gap g (lanes 0x20 + 0x40 g and the next) from y0 on the left to y1 on
// the right: HandlePen's own checks on letting go -- the probe lane to lane, the probe 2 dots in from each lane, and
// the ink just past each end on the far side of its lane (another rung meeting the lane there). Run only while the
// pen is up (the probe leaves its last cell in mPrev, the pen's stroke's)
extern "C" int sm64ds_mg_slides_ok(void *sc, int g, int y0, int y1) {
    dScMgAmida_c *s = static_cast<dScMgAmida_c *>(sc);
    if (!s || g < 0 || g > 2 || s->mPen.x != -1) return 0;
    dScMgAmida_c::Point a, b;
    a.x = 0x20 + 0x40 * g; a.y = y0; b.x = a.x + 0x40; b.y = y1;
    if (s->ProbeRung(a, b)) return 0;
    dScMgAmida_c::Point ai, bi;
    ai.x = a.x + 2; ai.y = a.y; bi.x = b.x - 2; bi.y = b.y;
    if (s->ProbeRung(ai, bi)) return 0;
    const int r = b.x, l = a.x;   // (HandlePen: start on the left, end on the right -- the lanes' rows of the ink grid)
    if (r + 1 < 0x100 && y1 + 0xc0 >= 0 && y1 + 0xc0 < 0x158 && s->mInkGrid[(r + 1) * 0x158 + y1 + 0xc0]) return 0;
    if (l - 1 >= 0 && y0 + 0xc0 >= 0 && y0 + 0xc0 < 0x158 && s->mInkGrid[(l - 1) * 0x158 + y0 + 0xc0]) return 0;
    return 1;
}

// The slingshots (0x170 Bob-omb Squad, 0x171 the basket throw): the band their DrawAimLine plots on the touch screen's
// BG2 -- a line from each of the fork's tips to 4 dots beside the ball, 4 below it (above the tips: 4 above) -- as it was
// last drawn (the ball's place it keeps, prevX and prevY). out: x of the left and the right strand's lower end, their y, 1;
// left as it is with none drawn. (The line's pixels stay the game's: the host shows its own only where they are.)
extern "C" void sm64ds_mg_sling(void *sc, int scene, float out[4]) {
    if (!sc) return;
    int32_t x, y;
    if (scene == 0x170) {
        const dScMgPachinko_c *s = static_cast<const dScMgPachinko_c *>(sc);
        if (!s->mAimShot || s->mAimShot > 48) return;
        x = s->mShot[s->mAimShot - 1].prevX; y = s->mShot[s->mAimShot - 1].prevY;
    } else {
        const dScMgPachinko2_c *s = static_cast<const dScMgPachinko2_c *>(sc);
        if (!s->mHeldBall || s->mHeldBall > 0x30) return;
        x = s->mBalls[s->mHeldBall - 1].prevX; y = s->mBalls[s->mHeldBall - 1].prevY;
    }
    x >>= 12; y >>= 12;   // (whole dots, as the ball's sprite is drawn)
    out[0] = static_cast<float>(x - 4);
    out[1] = static_cast<float>(x + 4);
    out[2] = static_cast<float>(y >= 0x22 ? y + 4 : y - 4);
    out[3] = 1;
}

// Hide and Boo Seek: whether the dark can be rubbed now (the play state, the Boos hidden, time not up --
// UpdateRubbing's own gates), for the pad's torch (game_rt.cpp mg_pad)
extern "C" int sm64ds_mg_boo(void *sc) {
    const dScMgTeresa_c *s = static_cast<const dScMgTeresa_c *>(sc);
    return s && s->mSceneState == 2 && s->mRevealDone && !s->mRubLocked;
}

// The two Trampoline games (0x180 Trampoline Time, 0x181 Trampoline Terror; as the Bounce
// games): the Marios in the air on the touch screen -- rising off a trampoline or falling (Time's Bounce, HardBounce and
// Fall; Terror's Bounce, WallBounce and Fall) -- x, y his screen point (Camera_ProjectToScreen16 of his position, the
// touch screen's camera), id his slot (the pools' own strides: 0xd0, 0xdc)
extern TrmpLine sTrmpLines[4];
extern "C" {
extern int sTrmp3DMarioCount, sTrmp2MarioCount;
extern unsigned char *sTrmp3DMarios;
extern char *sTrmp2Marios;
extern int pmf_Trmp3DMario_StateFall[2], pmf_Trmp3DMario_StateBounce[2], pmf_Trmp3DMario_StateHardBounce[2];
extern int pmf_Trmp2Mario_StateFall[2], pmf_Trmp2Mario_StateBounce[2], pmf_Trmp2Mario_StateWallBounce[2];
}
namespace {
bool pmf_is(const s32 *st, const int *pmf) { return st[0] == pmf[0] && st[1] == pmf[1]; }
// the ROM's 32-bit product's sign (it wraps: the two crosses multiplied as ints)
bool wrap_le0(int a, int b) { return static_cast<int32_t>(static_cast<uint32_t>(a) * static_cast<uint32_t>(b)) <= 0; }
}
extern "C" const void *sm64ds_mg_trmp_mario(int scene, int id) {
    if (scene == 0x180) return sTrmp3DMarios && id >= 0 && id < sTrmp3DMarioCount ? sTrmp3DMarios + id * 0xd0 : nullptr;
    if (scene == 0x181) return sTrmp2Marios && id >= 0 && id < sTrmp2MarioCount ? sTrmp2Marios + id * 0xdc : nullptr;
    return nullptr;
}
extern "C" int sm64ds_mg_trmp(int scene, MgPick *out, int max) {
    int n = 0;
    if (scene == 0x180 && sTrmp3DMarios) {
        for (int i = 0; i < sTrmp3DMarioCount && i < 5 && n < max; ++i) {
            const dMgTrmpln3DMario_c *m = reinterpret_cast<const dMgTrmpln3DMario_c *>(sTrmp3DMarios + i * 0xd0);
            if (!(pmf_is(m->mState, pmf_Trmp3DMario_StateFall) || pmf_is(m->mState, pmf_Trmp3DMario_StateBounce) ||
                  pmf_is(m->mState, pmf_Trmp3DMario_StateHardBounce))) continue;
            if (m->mScreenPos[1] < 0 || m->mScreenPos[1] >= 0xc0 || m->mScreenPos[0] < 0 || m->mScreenPos[0] > 255) continue;
            out[n++] = {m->mScreenPos[0], m->mScreenPos[1], 0, 0, (int16_t)i};
        }
    } else if (scene == 0x181 && sTrmp2Marios) {
        for (int i = 0; i < sTrmp2MarioCount && i < 8 && n < max; ++i) {
            const dMgTrmpln2Mario_c *m = reinterpret_cast<const dMgTrmpln2Mario_c *>(sTrmp2Marios + i * 0xdc);
            if (!m->mVisible || !(pmf_is(m->mState, pmf_Trmp2Mario_StateFall) || pmf_is(m->mState, pmf_Trmp2Mario_StateBounce) ||
                                  pmf_is(m->mState, pmf_Trmp2Mario_StateWallBounce))) continue;
            if (m->mScreenPos[1] < 0 || m->mScreenPos[1] >= 0xc0 || m->mScreenPos[0] < 0 || m->mScreenPos[0] > 255) continue;
            out[n++] = {m->mScreenPos[0], m->mScreenPos[1], 0, 0, (int16_t)i};
        }
    }
    return n;
}
// Whether TrmpLine_Create would take a line from (x0, y0) to (x1, y1) (touch dots): a free slot of the three, none it
// crosses among those flexing (the start line's too) -- its own test, the cross products' signs both ways. (The
// length, the slope and the side walls the caller keeps inside: the shortest 48, at most 50 degrees, both ends never
// past one wall.)
extern "C" int sm64ds_mg_trmp_ok(int x0, int y0, int x1, int y1) {
    int slot = -1;
    for (int i = 0; i < 3; ++i) if (sTrmpLines[i].mStatus == 0) { slot = i; break; }
    if (slot < 0) return 0;
    for (int j = 0; j < 4; ++j) {
        if (j == slot || sTrmpLines[j].mStatus != 1) continue;
        const TrmpLine &L = sTrmpLines[j];
        const int ax = (s16)(x1 - x0), ay = (s16)(y1 - y0);
        int c1 = ax * (s16)(L.mStart[1] - y0) - ay * (s16)(L.mStart[0] - x0);
        int c2 = ax * (s16)(L.mEnd[1] - y0) - ay * (s16)(L.mEnd[0] - x0);
        if (wrap_le0(c1, c2)) {
            const int bx = (s16)(L.mEnd[0] - L.mStart[0]), by = (s16)(L.mEnd[1] - L.mStart[1]);
            c1 = bx * (s16)(y0 - L.mStart[1]) - by * (s16)(x0 - L.mStart[0]);
            c2 = bx * (s16)(y1 - L.mStart[1]) - by * (s16)(x1 - L.mStart[0]);
            if (wrap_le0(c1, c2)) return 0;
        }
    }
    return 1;
}

// SM64DS_MG_BOT (scripted test runs: a touchless player, rt/minigames.cpp's mg_pad): the pick a player would go for
// now -- its id as sm64ds_mg_pick gives it and where it is -- or 0 for none. The value, n: stop after n finds (so the
// clock can run out and the game's end screens show)
extern dFdBrightness_c *gSceneFader;
// Whether a scene fade or wipe is running (the star / circle between rounds, the fade out after PLAY AGAIN): the game
// takes no picks then (dScMgBase_c::BeforeBehavior stops unless the fader is at its start). (A game that runs on
// through it keeps its halo)
extern "C" int sm64ds_mg_fading(void *sc) {
    const dScMgBase_c *s = static_cast<const dScMgBase_c *>(sc);
    return s && !s->mRunDuringFade && gSceneFader && !gSceneFader->IsAtStart();
}

extern "C" int sm64ds_mg_bot_goal(int scene, void *sc, int *id, int *x, int *y) {
    if (!sc || sm64ds_mg_fading(sc)) return 0;   // (a wipe between rounds: no picks -- its D-pad presses had paused Wiggler)
    static const int stop_after = std::getenv("SM64DS_MG_BOT") ? std::atoi(std::getenv("SM64DS_MG_BOT")) : 0;
    switch (scene) {
    case 0x16e: {   // Wanted: the wanted head
        dScMgLuigi_c *s = static_cast<dScMgLuigi_c *>(sc);
        if (s->mState != dScMgLuigi_c::STATE_PLAY || s->mTarget < 1 || s->mTarget > 120) return 0;
        if (stop_after > 0 && s->mClears >= stop_after) return 0;
        const int i = s->mTarget - 1;
        if (s->mActive[i] != 1) return 0;
        *id = i; *x = std::clamp(s->mPosX[i] >> 12, 0, 255); *y = std::clamp(s->mPosY[i] >> 12, 0, 191);
        return 1;
    }
    case 0x182: {   // Wiggler: the starred one (mTarget), so a run reaches the win (its heads looking up, smiling)
        dScMgHanachan_c *s = static_cast<dScMgHanachan_c *>(sc);
        if (s->mPhase != &dScMgHanachan_c::Phase_Play || !s->mTarget) return 0;
        for (int i = 0; i < sHanaFieldWigglerCount && i < 15; ++i)
            if (&s->mWiggler[i] == s->mTarget && s->mWiggler[i].IsStarVisible()) {
                int px, py;
                if (!hana_point(s->mWiggler[i], px, py)) return 0;
                *id = i; *x = px; *y = py;
                return 1;
            }
        return 0;
    }
    case 0x17d: case 0x17e: {   // the card pairs: the partner of a picked card, else the first card of any pair on
        // the board (IsPairWith: the same face, next to it across, down or corner to corner); none, a card at random
        struct C { int k, face, state, x, y; } c[20];
        int n = 0;
        auto scan = [&](auto *head, int allowed, int deal) {
            if (allowed != 1) return;
            int k = 0;
            for (auto *q = head; q && k < (deal >> 12) && k < 20; q = q->mNext, ++k)
                if ((q->mState == 2 || q->mState == 3) && q->mSlot == k)
                    c[n++] = {k, q->mFace, q->mState, (q->mX >> 12) + 24, (q->mY >> 12) + 25};
        };
        if (scene == 0x17d) scan(sMCarloCards, sMCarloPickAllowed, sMCarloDealProgress);
        else scan(sMCarlo2Cards, sMCarlo2PickAllowed, sMCarlo2DealProgress);
        if (!n) return 0;
        auto pair = [](const C &a, const C &b) { return a.k != b.k && a.face == b.face && std::abs(a.k % 5 - b.k % 5) < 2 && std::abs(a.k / 5 - b.k / 5) < 2; };
        const C *go = nullptr;
        for (int i = 0; i < n && !go; ++i)
            if (c[i].state == 3)
                for (int j = 0; j < n && !go; ++j) if (pair(c[i], c[j]) && c[j].state != 3) go = &c[j];
        for (int i = 0; i < n && !go; ++i)
            for (int j = 0; j < n && !go; ++j) if (pair(c[i], c[j])) go = &c[i];
        if (!go) go = &c[0];
        *id = go->k; *x = go->x; *y = go->y;
        return 1;
    }
    }
    // any other game with picks (the cards, chests, cups, panels, petals, reels, coins, Wigglers ...): one of them at
    // random, kept until it is gone or about a second and a half has passed (a pick that stays -- a poker card toggled,
    // a panel -- is not pressed again and again), as a player trying the game would
    static MgPick p[128];
    const int k = sm64ds_mg_pick(scene, sc, p, 128);
    if (k <= 0) return 0;
    static int chosen = -1, age;
    static uint32_t rnd = 2463534242u;
    int at = -1;
    for (int i = 0; i < k; ++i)
        if (p[i].id == chosen) at = i;
    if (at < 0 || ++age > 90) {
        rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5;
        at = static_cast<int>(rnd % static_cast<uint32_t>(k));
        chosen = p[at].id; age = 0;
    }
    *id = p[at].id; *x = p[at].x; *y = p[at].y;
    return 1;
}

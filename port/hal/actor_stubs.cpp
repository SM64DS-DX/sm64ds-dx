// Stand-ins for the subsystems an actor slice calls into but does not host:
// the player (d_a_ply_methods.cpp, the largest TU in the tree), the stage
// scene's bookkeeping (d_s_stage_methods.cpp), particles, sound, and the star
// objects. Each is the inert answer a lone actor in an empty world would get:
// no sound, no particles, nothing collected, every death-table bit clear.
// Hosting any of these for real retires its stubs here.
//
// Also the hand-written ARM primitives the actor code reaches (asm TUs can
// never compile for a host), reimplemented in C.
#include <cstring>
#include <stdint.h>

#include "types.h"
#include "Sound.h"
#include "Particle__System.h"
#include "daPly_c.h"
#include "daStarBase_c.h"
#include "daStar_c.h"
#include "dCamera_c.h"
#include "Event.h"
#include "hal_player.h"

// The player state the stubs below keep (hal_player.h).
extern "C" HalPlayer hal_player = {0, 0, 8, 0, 0, 0, {0, 0, 0}, 0};

// ---- toolchain soft-float (ITCM asm) -----------------------------------------
extern "C" {
// _fflt: (float)i, as IEEE-754 bits
s32 func_01ffa4bc(s32 a) {
    const float f = (float)a;
    s32 bits;
    std::memcpy(&bits, &f, sizeof bits);
    return bits;
}
// the float `a < b` predicate of the compare block at 0x01ff97d8 (call sites:
// cstd::atan2's x<0 branch, the player's "speed below -16" check)
s32 func_01ff98f4(s32 a, s32 b) {
    float fa, fb;
    std::memcpy(&fa, &a, sizeof fa);
    std::memcpy(&fb, &b, sizeof fb);
    return fa < fb;
}
}

// ARM EABI integer division, which mwccarm-era sources reach by name
// (src/ApproachAngle.cpp under SM64DS_HOST's "no divider" path).
extern "C" int __aeabi_idiv(int a, int b) { return b ? a / b : 0; }

// ---- 4x3 rotations from (sin, cos), NitroSDK MTX_Rot*43 (asm in the ROM) ----
struct Matrix4x3;
extern "C" {
void MTX_RotX43_(Matrix4x3 *mtx, int s, int c) {
    int *m = (int *)mtx;
    m[0] = 0x1000; m[1] = 0;  m[2] = 0;
    m[3] = 0;      m[4] = c;  m[5] = s;
    m[6] = 0;      m[7] = -s; m[8] = c;
    m[9] = m[10] = m[11] = 0;
}
void MTX_RotY43_(Matrix4x3 *mtx, int s, int c) {
    int *m = (int *)mtx;
    m[0] = c; m[1] = 0;      m[2] = -s;
    m[3] = 0; m[4] = 0x1000; m[5] = 0;
    m[6] = s; m[7] = 0;      m[8] = c;
    m[9] = m[10] = m[11] = 0;
}
void MTX_RotZ43_(Matrix4x3 *mtx, int s, int c) {
    int *m = (int *)mtx;
    m[0] = c;  m[1] = s; m[2] = 0;
    m[3] = -s; m[4] = c; m[5] = 0;
    m[6] = 0;  m[7] = 0; m[8] = 0x1000;
    m[9] = m[10] = m[11] = 0;
}
}

// ---- stage scene bookkeeping (d_s_stage_methods.cpp) ------------------------
// C linkage: the callers declare them extern "C" (their link log names them
// unmangled).
struct dActor_c;
extern "C" {
void DeathTable_ClearBit(int) {}
unsigned int DeathTable_GetBit(int) { return 0; }
void DeathTable_SetBit(int) {}
void GiveCoins(s32, s32 n) { hal_player.coins += n; }
u8 IsAreaShowing(int) { return 1; }
int IsStarCollectedInCurLevel(s32) { return 0; }
void SetStarMarker(s32, dActor_c *, s32) {}
void LoadSilverStarAndNumber(void) {}     // d_a_star.cpp
void UnloadSilverStarAndNumber(void) {}
void func_02012694(unsigned int, const Vector3 *) {}   // Sound::Play at a camera-space position
// red coins and cannons (Bob-omb Buddies open the cannons; red coins count up)
int GiveRedCoins(int, int n) { return hal_player.red_coins += n; }
int IsCannonOpenInCurLevel(void) { return 0; }
s8 NumRedCoins(void) { return (s8)hal_player.red_coins; }
void OpenCannonInCurLevel(void) {}
// more Sound.cpp entry points: silent
void func_0201267c(unsigned int, const Vector3 *) {}
unsigned int func_0201277c(int) { return 0; }
unsigned int func_02012790(unsigned int) { return 0; }
// the player, by a C name (d_a_ply_methods.cpp)
int func_ov002_020e496c(daPly_c *) { return 0; }
}

// ---- event flags (d_s_stage_methods.cpp): nothing has happened yet ----------------
s32 Event::GetBit(u32) { return 0; }

// ---- the camera (d_camera.cpp): the viewer owns the view ------------------------
void dCamera_c::SetFlag_3() {}
void dCamera_c::SetLookAt(const Vector3 &) {}
void dCamera_c::SetPos(const Vector3 &) {}

// ---- stars (d_a_star.cpp) ----------------------------------------------------
void daStarBase_c::LinkSilverStarAndStarMarker(char *) {}
void daStarBase_c::SpawnRedCoinStarIfNecessary() {}
void daStar_c::AddStarMarker() {}

// ---- sound and particles: silent ----------------------------------------------
namespace Sound {
void PlayBank3(u32, const Vector3 &) {}
void PlayBank0(u32, const Vector3 &) {}
}

void *Particle::System::NewSimple(u32, Fix12i, Fix12i, Fix12i) { return nullptr; }
int Particle::System::New(u32, u32, Fix12i, Fix12i, Fix12i, const Vector3_16f *,
                          dPa_c::level_c::callback_c *) { return 0; }
u32 Particle::System::NewCleanParticle(u32, u32, Fix12i, Fix12i, Fix12i, const Vector3_16f *) { return 0; }
void Particle::System::NewBigSplash(Fix12i, Fix12i, Fix12i) {}
namespace Sound {
int PlayLong(u32, u32, u32, const Vector3 &, s16) { return 0; }
}

// ---- the player (d_a_ply_methods.cpp): an actor touching Mario -----------------
// Contact outcomes are recorded in hal_player for the embedder to act on.
void daPly_c::Bounce(Fix12i speed) { hal_player.bounce = speed; }
// amount in 1/256 wedges (a coin heals 0x100: one wedge)
int daPly_c::Heal(int amount) {
    const int before = hal_player.health;
    hal_player.health += amount >= 0x100 ? amount >> 8 : 1;
    if (hal_player.health > 8) hal_player.health = 8;
    return hal_player.health != before;
}
// Refused (0) while the last hit's invulnerability lasts, as the player's own is.
int daPly_c::Hurt(const Vector3 &from, u32 damage, Fix12i speed, u8, u8, u8) {
    if (hal_player.invuln > 0) return 0;
    hal_player.hurt = 1;
    hal_player.hurt_from[0] = from.x;
    hal_player.hurt_from[1] = from.y;
    hal_player.hurt_from[2] = from.z;
    hal_player.hurt_speed = speed;
    const int wedges = damage == 0 ? 1 : damage > 8 ? 8 : (int)damage;
    hal_player.health -= wedges;
    if (hal_player.health <= 0) hal_player.health = 8;   // no game over in a viewer
    hal_player.invuln = 90;
    return 1;
}
int daPly_c::StartClimb(dCc_c *) { return 0; }   // poles and trees: not climbable yet
void daPly_c::IncMegaKillCount() {}
int daPly_c::IsCollectingCap() { return 0; }
int daPly_c::IsOnShell() { return 0; }
void daPly_c::RegisterEggCoinCount(unsigned int, bool, bool) {}
// grabbing and talking: Mario never holds or talks to anything in the viewer
int daPly_c::DropActor() { return 0; }
int daPly_c::GetTalkState() { return 0; }
int daPly_c::IsBeingShotOutOfCannon() { return 0; }
int daPly_c::IsFrontSliding() { return 0; }
int daPly_c::IsInsideOfCannon() { return 0; }
int daPly_c::LostGrabbedObject() { return 0; }
int daPly_c::ShowMessage(fBase_c &, unsigned int, const Vector3 *, unsigned char, unsigned char) { return 0; }
int daPly_c::StartTalk(fBase_c &, bool) { return 0; }
int daPly_c::TryGrab(dActor_c &) { return 0; }
void daPly_c::func_ov002_020d718c() {}

// ---- Goomba King (d_a_kuri_king.cpp): where a minion should head ----------------
extern "C" void func_ov074_0212087c(Vector3 *out, void *, u8) { out->x = out->y = out->z = 0; }

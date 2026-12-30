// What the actors did to the player this session, as the hosted daPly_c
// entry points (hal/actor_stubs.cpp) record it: the player class itself is not
// hosted, so an embedder (the viewer) turns these into movement and HUD.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct HalPlayer {
    int32_t coins;          // GiveCoins total
    int32_t red_coins;      // GiveRedCoins total
    int32_t health;         // wedges, 0..8: Hurt takes, Heal (coins) gives back
    int32_t invuln;         // frames left in which Hurt is refused; the embedder counts down
    int32_t bounce;         // Bounce speed this frame (fx12 gameplay units/frame), 0 if none
    int32_t hurt;           // 1 on the frame Hurt landed
    int32_t hurt_from[3];   // Hurt's origin (fx12 gameplay units)
    int32_t hurt_speed;     // Hurt's knockback speed (fx12 gameplay units/frame)
};

extern struct HalPlayer hal_player;

#ifdef __cplusplus
}
#endif

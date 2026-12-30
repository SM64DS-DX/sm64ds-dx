// What the other files use of camera.cpp: the left stick (game_stick is its only writer), the right stick's turn and
// tilt, and the camera state present and coop read. g_cam_x and g_cam_y have other writers too.
#pragma once
#include <cstdint>

namespace rt {
extern const int32_t &g_stick_x, &g_stick_y;   // player one's left stick (controls; game_stick writes it)
extern const int32_t &g_cam_x;                  // player one's camera turn, the right stick's
extern int32_t &g_cam_y;                        // writable: player one's camera tilt, the right stick's; split_view's game_cam sets it
namespace rw { extern int32_t &g_cam_x; }      // writable: g_cam_x for split_view's game_cam and coop's sm64ds_coop_inputs
extern const int32_t &g_cam_turned;             // the DS-exact camera's lead: its turn this step (present)
extern const float &g_cam_pitched;              // ... and its pitch (present)
extern const int32_t (&g_cam_at)[3];            // the camera's look-at as it last drew (20.12), the lead's pivot (present)
extern const bool &g_cam_at_ok;
extern const uint64_t &g_uw_at;                 // the underwater tracking (present's water look): g_frames when last kept
extern const bool &g_uw_have;
extern const int32_t &g_uw_surf;
extern const uint32_t &g_uwv_steps;
void cam_ctx_reset();                         // each camera's right-stick state reset
void cam_ctx_move(int from, int to);   // (co-op's leave: the last player takes the place)
void cam_ctx_in(int pid);                     // player pid's right-stick state swapped in
void cam_ctx_out(int pid);                    // ... and out
void cam_free_forget_k(int k);                // the no-swing camera's held yaw taken afresh
float sm64ds_water_surface(bool *have);         // the water's surface over player one, world units
double cfrac(double f);                         // an ease's fraction for this call of the chain (coop)
double cstep(double x);                         // ... and a step's share (coop)
void cam_ctx_from(int k, int from);             // player k's right-stick state taken from another's camera (split_cam)
bool look_on_now();                             // the Modern camera's look is on (coop)
}

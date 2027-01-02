// What the movement mode's files share (movement.cpp: the ground and the air; swim.cpp: Modern's swimming).
#pragma once
namespace rt {
int move_mode_set();   // the mode in force: 0 DS, 1 N64, 2 Modern (0 in VS and as on the DS)
int move_mode();       // the active player's mode now: that, or 0 with the d-pad held
bool move_dpad();      // the active player last moved with the d-pad or the keyboard, not a stick
double move_tilt();    // the active player's stick, 0..1
double move_share();   // this call's share of a DS step (native 60/120's sub-steps; 1 otherwise)
void move_pose_ease(const void *pl, int steps);   // his bones fade from the pose last shown over that many steps
}

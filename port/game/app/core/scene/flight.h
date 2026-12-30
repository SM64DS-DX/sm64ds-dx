// Graphics -> Cannon flight (what a picture needs of the players' flights from a cannon,
// by game time -- how strongly player one's flight shows (its speed, eased: off at once on landing or a grab), the way
// he is heading, and each flying player's path over the last second (the faint trail). Worked out once a picture from
// the game's HiresPresent (cannon bits 8-11: players[i] flying); the renderer draws it (flight_kernel), the sound takes
// the rush (g_amb.rush).
#pragma once
#include <cstdint>
#include <deque>

struct HiresPresent;

namespace scene {

struct FlightPt { float p[3]; float t; };   // a point of a path (view units) and when it was there (game seconds)
struct FlightState {
    float k = 0;             // 0-1: player one's flight, eased
    float heading[3] = {};   // the way player one moves (view units a second, the world's axes)
    float speed = 0;
    float flash = 0;          // the shot's flash (0-1: up at once, gone in ~0.2 s)
    float shot_t = -1;        // when player one's flight began (game seconds)
    std::deque<FlightPt> trail[4];   // each player's path (players[] order), newest last; kept a second
    // (between pictures)
    float last_t = -1, lp[3] = {};
    bool flew = false;
};
// once a picture (in-between ones too: they leave it as it was); on: the setting. Returns whether anything shows
bool flight_update(FlightState &st, const HiresPresent &hp, bool on);
constexpr float kFlightTrail = 1.0f;   // (seconds a path is kept: its fade)

}  // namespace scene

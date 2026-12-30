// What the other files use of present.cpp: a read-only view for the camera, and mg_trace.
#pragma once
#include <cstdint>

namespace rt {
bool in_painting(int k);                       // player k inside a painting (their own pass's): their camera left as the game has it
}

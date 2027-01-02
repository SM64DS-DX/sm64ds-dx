// std::lround and std::floor without the call into the C library.
#pragma once

#include <cmath>
#include <cstdint>

namespace scene {

// std::lround and std::floor of a float, to an integer: on a PC each is a call into the C library (no instruction of a plain
// x86-64's does it), and the scene build's keys are made of them by the ten thousand; the same answers without one
inline int64_t iround(float x) {
#if defined(__x86_64__) || defined(_M_X64)
    return (int64_t)((double)x + (x < 0 ? -0.5 : 0.5));   // (in double: exact for every float)
#else
    return (int64_t)std::lround(x);
#endif
}
inline int64_t ifloor(float x) {
#if defined(__x86_64__) || defined(_M_X64)
    const int64_t i = (int64_t)x;
    return i - ((float)i > x);
#else
    return (int64_t)std::floor(x);
#endif
}

}  // namespace scene

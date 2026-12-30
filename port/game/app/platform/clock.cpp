// The clock in use: the platform's, or one a test run set (platform/platform.h).
#include "platform/platform.h"

namespace plat {

static Clock *g_clock = nullptr;   // (nullptr: the platform's)

Clock &clock() { return g_clock ? *g_clock : platform_clock(); }
void set_clock(Clock *c) { g_clock = c; }

}  // namespace plat

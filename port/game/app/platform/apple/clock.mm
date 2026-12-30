// The Mac's clock: CACurrentMediaTime (mach_absolute_time in seconds; it stops while the Mac sleeps).
#import <QuartzCore/QuartzCore.h>

#include "platform/platform.h"

namespace plat {

namespace {
struct AppleClock final : Clock {
    double now() override { return CACurrentMediaTime(); }
};
}  // namespace

Clock &platform_clock() {
    static AppleClock c;
    return c;
}

}  // namespace plat

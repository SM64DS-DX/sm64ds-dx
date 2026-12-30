// What this Mac can do (platform/platform.h): Metal, MetalFX, the displays.
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <MetalFX/MetalFX.h>

#include "platform/platform.h"

namespace plat {

MachineCaps machine_caps() {
    MachineCaps c;
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    c.gpu = dev != nil;
    if (dev) c.gpu_name = dev.name.UTF8String;
    c.rt = !dev || !dev.supportsRaytracing ? 0 : [dev supportsFamily:MTLGPUFamilyApple9] ? 2 : 1;
    c.upscaler = dev && [MTLFXSpatialScalerDescriptor supportsDevice:dev];
    c.hdr = false;
    for (NSScreen *sc in NSScreen.screens) c.hdr |= sc.maximumPotentialExtendedDynamicRangeColorComponentValue > 1.0;
    return c;
}

}  // namespace plat

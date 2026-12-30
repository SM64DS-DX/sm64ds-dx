// The samplers the Slang shaders read at slots 10-15 (renderer/shaders/lib/samplers.slang): what the Metal shaders
// made inline (constexpr sampler), made once a device. Bind them on every encoder whose shader is in Slang.
#pragma once
#import <Metal/Metal.h>

void sm64ds_bind_samplers(id<MTLDevice> dev, id<MTLComputeCommandEncoder> e);
void sm64ds_bind_samplers(id<MTLDevice> dev, id<MTLRenderCommandEncoder> e);   // the fragment and vertex stages

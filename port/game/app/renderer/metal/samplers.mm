// The Slang shaders' samplers (samplers.h); slots and kinds as renderer/shaders/lib/samplers.slang.
#include "renderer/metal/samplers.h"

namespace {
constexpr NSUInteger kFirst = 10, kCount = 6;

id<MTLSamplerState> make(id<MTLDevice> dev, MTLSamplerMinMagFilter f, MTLSamplerAddressMode a,
                         MTLSamplerMipFilter mip = MTLSamplerMipFilterNotMipmapped, MTLCompareFunction cmp = MTLCompareFunctionNever) {
    MTLSamplerDescriptor *d = [MTLSamplerDescriptor new];
    d.minFilter = d.magFilter = f;
    d.mipFilter = mip;
    d.sAddressMode = d.tAddressMode = d.rAddressMode = a;
    d.compareFunction = cmp;
    return [dev newSamplerStateWithDescriptor:d];
}

// (one device in the app: made the first time)
const __strong id<MTLSamplerState> *states(id<MTLDevice> dev) {
    static __strong id<MTLSamplerState> s[kCount];
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        s[0] = make(dev, MTLSamplerMinMagFilterLinear, MTLSamplerAddressModeClampToEdge);    // s_linear
        s[1] = make(dev, MTLSamplerMinMagFilterNearest, MTLSamplerAddressModeClampToEdge);   // s_nearest
        s[2] = make(dev, MTLSamplerMinMagFilterLinear, MTLSamplerAddressModeMirrorRepeat);   // s_linear_mirror
        s[3] = make(dev, MTLSamplerMinMagFilterLinear, MTLSamplerAddressModeRepeat, MTLSamplerMipFilterLinear);   // s_linear_mip_repeat
        s[4] = make(dev, MTLSamplerMinMagFilterLinear, MTLSamplerAddressModeClampToEdge, MTLSamplerMipFilterNotMipmapped,
                    MTLCompareFunctionLessEqual);                                             // s_cmp
        s[5] = make(dev, MTLSamplerMinMagFilterNearest, MTLSamplerAddressModeMirrorRepeat);  // s_nearest_mirror
    });
    return s;
}
}  // namespace

void sm64ds_bind_samplers(id<MTLDevice> dev, id<MTLComputeCommandEncoder> e) {
    [e setSamplerStates:states(dev) withRange:NSMakeRange(kFirst, kCount)];
}

void sm64ds_bind_samplers(id<MTLDevice> dev, id<MTLRenderCommandEncoder> e) {
    [e setFragmentSamplerStates:states(dev) withRange:NSMakeRange(kFirst, kCount)];
    [e setVertexSamplerStates:states(dev) withRange:NSMakeRange(kFirst, kCount)];
}

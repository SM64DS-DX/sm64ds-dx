// The samplers the Metal shaders made inline (constexpr sampler), which Slang cannot: the renderer makes these
// once and binds them at slots 10-15 of every pass whose shader is in Slang (renderer/metal/samplers.mm).
// Keep the slots and kinds in step with that file.
module samplers;

public SamplerState s_linear : register(s10);              // filter linear, clamp to edge
public SamplerState s_nearest : register(s11);             // filter nearest, clamp to edge
public SamplerState s_linear_mirror : register(s12);       // filter linear, mirrored repeat
public SamplerState s_linear_mip_repeat : register(s13);   // filter linear, mipmaps linear, repeat
public SamplerComparisonState s_cmp : register(s14);       // filter linear, clamp to edge, compare less-or-equal
public SamplerState s_nearest_mirror : register(s15);      // filter nearest, mirrored repeat

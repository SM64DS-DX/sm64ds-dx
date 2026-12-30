// post_after.metal's helpers that more than one of its kernels used.
module post_after_common;

// depth of field's weight: how far past the focus (d.x) a point stands, over the ramp (d.y)
public float dof_w(float4 P, float4 d) { return saturate(((P.w != 0.0 ? length(P.xyz) : 1e5) - d.x) / d.y); }

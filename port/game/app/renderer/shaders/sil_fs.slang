// The silhouette's player depth (sil_vs): eye z into a float target, the nearest kept (was weather_fx.metal).
struct SilOut { float4 pos : SV_Position; float z : ZEYE; };

[shader("fragment")]
float4 sil_fs(SilOut i) : SV_Target { return float4(i.z, 0, 0, 1); }

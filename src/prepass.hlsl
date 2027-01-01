/* Copies of the prepass pixel shaders of the game. SV_Target0 is unchanged.
 * SV_Target1 adds motion: previous position minus current position, in UV. */
#include "src/common.hlsli"

cbuffer Camera : register(b0) { float4 cam[48]; };
cbuffer Material : register(b1) { float4 mat[1]; };
Texture2D albedo : register(t0);
SamplerState samp : register(s0);

struct Out { float4 normal_motion : SV_Target0; float2 motion : SV_Target1; };

Out shade(float2 normal, float3 prev, float4 pos)
{
    Out o;
    float2 prev_ndc = prev.xy / prev.z;
    float2 ndc = pos.xy * cam[10].xy * float2(2, -2) + float2(-1, 1);
    o.normal_motion = float4(normal, (ndc - prev_ndc) * 0.25 + 0.5);
    o.motion = prev_ndc * float2(0.5, -0.5) + 0.5 - (pos.xy - jitter) * texel;
    return o;
}

Out opaque(float2 normal : TEXCOORD7, float3 prev : TEXCOORD9, float4 pos : SV_Position)
{
    return shade(normal, prev, pos);
}

Out const_alpha(float2 normal : TEXCOORD7, float3 prev : TEXCOORD9, float4 pos : SV_Position)
{
    if (mat[0].x <= 0)
        discard;
    return shade(normal, prev, pos);
}

Out tex_alpha(float2 uv : TEXCOORD0, float2 normal : TEXCOORD7, float3 prev : TEXCOORD9, float4 pos : SV_Position)
{
    if (albedo.Sample(samp, uv).w - mat[0].x <= 0)
        discard;
    return shade(normal, prev, pos);
}

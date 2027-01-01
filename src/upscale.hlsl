/* Passes before and after the upscaler. They run in place of the last SMAA pass of the game. */
#include "src/common.hlsli"

cbuffer Camera : register(b12) { float4 cam[48]; };
Texture2D color : register(t0);
Texture2D<float2> object_motion : register(t2);
Texture2D<float> depth : register(t3); /* view distance / far plane */
Texture2D upscaled : register(t4);

/* Motion of a still surface, from depth and the camera of this frame and the last one. */
float2 camera_motion(float2 uv, float d)
{
    float w = d * cam[5].w;
    float2 ndc = uv * float2(2, -2) + float2(-1, 1);
    float3 view = float3(ndc.x * w / cam[12].x, ndc.y * w / cam[13].y, -w);
    float3 world = view.x * cam[20].xyz + view.y * cam[21].xyz + view.z * cam[22].xyz + cam[23].xyz;
    float4 prev = world.x * cam[28] + world.y * cam[29] + world.z * cam[30] + cam[31];
    return prev.xy / prev.w * float2(0.5, -0.5) + 0.5 - uv;
}

bool has_object_motion(float2 mv)
{
    return mv.x < NO_MOTION * 0.5;
}

float2 pixel_motion(int2 p, float d)
{
    float2 mv = object_motion.Load(int3(p, 0));
    if (has_object_motion(mv))
        return mv;
    return camera_motion((float2(p) + 0.5 - jitter) * texel, d);
}

struct Inputs { float4 color : SV_Target0; float2 motion : SV_Target1; float depth : SV_Target2; };

Inputs prepare(float4 pos : SV_Position)
{
    Inputs o;
    int2 p = int2(pos.xy);
    float d = depth.Load(int3(p, 0)), near = cam[5].z, far = cam[5].w;
    o.color = float4(color.Load(int3(p, 0)).rgb, 1);
    o.motion = pixel_motion(p, d);
    o.depth = saturate(near / (far - near) * (1.0 / max(d, 1e-6) - 1.0));
    return o;
}

float4 finish(float4 pos : SV_Position) : SV_Target
{
    int2 p = int2(pos.xy);
    float4 c = float4(upscaled.Load(int3(p, 0)).rgb, color.Load(int3(p, 0)).a);
    if (debug == 1)
        c.rgb = float3(pixel_motion(p, depth.Load(int3(p, 0))) / texel / 16.0 + 0.5, 0.5);
    else if (debug == 2)
        c.rgb = has_object_motion(object_motion.Load(int3(p, 0))) ? float3(0, c.g, 0) : float3(c.g, 0, 0);
    return c;
}

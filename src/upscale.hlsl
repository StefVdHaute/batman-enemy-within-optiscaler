/* Passes before and after the upscaler, in place of the last SMAA pass of the game,
 * and the pass that smooths the input of the depth of field. */
#include "src/common.hlsli"

cbuffer Camera : register(b12) { float4 cam[48]; };
Texture2D color : register(t0);
Texture2D<float2> object_motion : register(t2);
Texture2D<float> depth : register(t3); /* view distance / far plane */
Texture2D upscaled : register(t4);
Texture2D blur : register(t5);       /* alpha: -1 (near) to 1 (far), stored as 0 to 1 */
Texture2D foreground : register(t6); /* blurred foreground at a lower resolution, alpha: coverage */
Texture2D<float> old_cover : register(t7); /* foreground_cover() of the last frame */
Texture2DArray frames : register(t8);           /* results of reduce() for the last frames */
Texture2DArray<float2> frame_motion : register(t9);
cbuffer Blur : register(b11) { float4 dof[48]; }; /* all 0 without depth of field */

/* Motion from outside the image: the upscaler has no old color for it. */
static const float2 OUTSIDE = 2;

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

/* The camera moved 0.5 m or turned 20 degrees in one frame: no pixel has a past. */
bool camera_cut()
{
    float4 pos = cam[23].x * cam[28] + cam[23].y * cam[29] + cam[23].z * cam[30] + cam[31];
    float4 ahead = -(cam[22].x * cam[28] + cam[22].y * cam[29] + cam[22].z * cam[30]);
    return length(float3(pos.x / cam[12].x, pos.y / cam[13].y, pos.w)) > 0.5 || ahead.w < 0.94;
}

/* Part of the pixel that the blurred foreground covers. */
float foreground_cover(float2 uv)
{
    uint2 size;
    foreground.GetDimensions(size.x, size.y);
    float2 from = uv * size - 0.5, f = from - floor(from);
    int2 q = int2(floor(from));
    float a = lerp(lerp(foreground.Load(int3(q, 0)).a, foreground.Load(int3(q + int2(1, 0), 0)).a, f.x),
                   lerp(foreground.Load(int3(q + int2(0, 1), 0)).a, foreground.Load(int3(q + int2(1, 1), 0)).a, f.x), f.y);
    return saturate(a * dof[40].w) * min(dof[12].x, 0.05) * 20;
}

/* The blurred edge of a near object moves over a surface that has its own depth and
 * motion, so the upscaler does not see that the old color is wrong. */
static const float COVER_CHANGE = 0.008;

struct Inputs
{
    float4 color : SV_Target0;
    float2 motion : SV_Target1;
    float depth : SV_Target2;
    float cover : SV_Target3;
};

Inputs prepare(float4 pos : SV_Position)
{
    Inputs o;
    int2 p = int2(pos.xy);
    float d = depth.Load(int3(p, 0)), near = cam[5].z, far = cam[5].w;
    o.color = float4(color.Load(int3(p, 0)).rgb, 1);
    o.motion = camera_cut() ? OUTSIDE : pixel_motion(p, d);
    o.cover = foreground_cover(pos.xy * texel);
    if (abs(o.cover - old_cover.Load(int3(pos.xy + o.motion / texel, 0))) > COVER_CHANGE)
        o.motion = OUTSIDE;
    o.depth = saturate(near / (far - near) * (1.0 / max(d, 1e-6) - 1.0));
    return o;
}

static const float MAX_COLOR = 4096;

float3 scene_color(int2 p)
{
    return clamp(color.Load(int3(p, 0)).rgb, 0, MAX_COLOR);
}

bool same_surface(float a, float b)
{
    return abs(a - b) < 0.1 * min(a, b);
}

struct Reduced
{
    float4 color : SV_Target0;  /* alpha: depth */
    float2 motion : SV_Target1; /* in pixels of half the size */
};

/* The scene at half the size. At an edge, only the surface behind: a mix would carry the
 * light behind a moving object along with the object. */
Reduced reduce(float4 pos : SV_Position)
{
    Reduced o;
    int2 p = int2(pos.xy) * 2;
    float4 sum = 0;
    float near[4];
    uint back = 0;
    for (uint i = 0; i < 4; i++) {
        near[i] = depth.Load(int3(p + int2(i & 1, i >> 1), 0));
        if (near[i] > near[back])
            back = i;
    }
    float d = near[back];
    for (uint j = 0; j < 4; j++)
        if (j == back || same_surface(near[j], d))
            sum += float4(scene_color(p + int2(j & 1, j >> 1)), 1);
    o.color = float4(sum.rgb / sum.a, d);
    o.motion = (camera_cut() ? OUTSIDE : pixel_motion(p + int2(back & 1, back >> 1), d)) / texel / 2;
    return o;
}

/* Color of a stored frame at the position "from", and alpha 1 if it is the surface with depth d.
 * Then moves the position to the frame before it. */
float4 stored_color(uint age, float d, inout float2 from, inout float2 step)
{
    uint slot = (frame_slot + FRAMES - age) % FRAMES;
    float4 c = frames.Load(int4(floor(from), slot, 0)); /* outside the image, the depth is 0 */
    c.a = same_surface(c.a, d);
    if (c.a && age > 0)
        step = frame_motion.Load(int4(floor(from), slot, 0));
    from += step;
    return c;
}

/* Average of the last frames, for the depth of field. The jitter moves small bright spots
 * between the pixels, which makes the blur flicker. Over one cycle of the jitter, the average
 * of a still surface is constant.
 * Effects and lights can move without depth and motion, and would leave a trail of copies.
 * Where nothing moves, a frame is equal to the frame one cycle before it. Elsewhere, limit the
 * old colors to the colors around the pixel now. */
float4 smooth(float4 pos : SV_Position) : SV_Target
{
    int2 p = int2(pos.xy);
    float d = depth.Load(int3(p, 0));
    float2 from = pos.xy / 2, step = (camera_cut() ? OUTSIDE : pixel_motion(p, d)) / texel / 2;
    float4 old[CYCLE] = (float4[CYCLE])0;
    for (uint i = 0; i < min(frame_count, CYCLE); i++)
        old[i] = stored_color(i, d, from, step);

    float4 sum = old[0].a ? old[0] : float4(scene_color(p), 1);
    float3 low = sum.rgb, high = sum.rgb;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            int2 q = clamp(p / 2 + int2(x, y), 0, int2(0.5 / texel) - 1);
            float3 c = frames.Load(int4(q, frame_slot, 0)).rgb;
            low = min(low, c);
            high = max(high, c);
        }

    bool limit = false;
    for (uint j = 1; j < CYCLE; j++)
        limit = limit || (old[j].a && any(old[j].rgb < low || old[j].rgb > high));
    if (limit && frame_count == FRAMES) {
        limit = false;
        for (uint k = CYCLE; k < FRAMES && !limit; k++) {
            float4 c = stored_color(k, d, from, step);
            limit = !c.a || any(abs(c.rgb - old[k - CYCLE].rgb) > 0.02 + 0.1 * c.rgb);
        }
    }
    for (uint n = 1; n < CYCLE; n++)
        sum += float4(limit ? clamp(old[n].rgb, low, high) : old[n].rgb, 1) * old[n].a;
    return float4(sum.rgb / sum.a, 1);
}

float blur_at(int2 p)
{
    float b = blur.Load(int3(p, 0)).a * 2 - 1;
    b = b < 0 ? max(b * dof[14].x, -1) * min(dof[12].y, 0.05) : b * min(dof[12].x, 0.05);
    return saturate(abs(b) * 40);
}

/* How much the depth of field of the game changed the pixel: 1 from a quarter blurred.
 * Includes the pixels near a blurred foreground, because it can have moved away. */
float blurred_part(int2 p)
{
    float b = 1, cover = 0;
    uint2 size;
    if (dof[12].x == 0 && dof[12].y == 0)
        return 0;
    foreground.GetDimensions(size.x, size.y);
    int2 f = int2((float2(p) + 0.5) * texel * size);
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            b = min(b, blur_at(p + int2(x, y)));
            cover = max(cover, foreground.Load(int3(f + int2(x, y) * 2, 0)).a);
        }
    cover = saturate(cover * dof[40].w) * min(dof[12].x, 0.05) * 20;
    return saturate(4 * (1 - (1 - b) * (1 - cover)));
}

/* The upscaler follows depth and motion, but a blurred pixel mixes surfaces that
 * move differently, which leaves trails. Limit it to the colors around the pixel now.
 * Colors directly next to the pixel move with the jitter, which makes small lights flicker. */
float3 limit_trails(int2 p, float3 c)
{
    float3 low = 1, high = 0;
    float part = blurred_part(p);
    if (part == 0)
        return c;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            float3 near = color.Load(int3(p + int2(x, y) * 3, 0)).rgb;
            low = min(low, near);
            high = max(high, near);
        }
    return lerp(c, clamp(c, low, high), part);
}

float4 finish(float4 pos : SV_Position) : SV_Target
{
    int2 p = int2(pos.xy);
    float4 c = float4(limit_trails(p, upscaled.Load(int3(p, 0)).rgb), color.Load(int3(p, 0)).a);
    if (debug == 1)
        c.rgb = float3(pixel_motion(p, depth.Load(int3(p, 0))) / texel / 16.0 + 0.5, 0.5);
    else if (debug == 2)
        c.rgb = has_object_motion(object_motion.Load(int3(p, 0))) ? float3(0, c.g, 0) : float3(c.g, 0, 0);
    return c;
}

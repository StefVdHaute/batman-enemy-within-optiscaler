/* Written by batman2.c. Jitter is in pixels: geometry is drawn at position + jitter. */
cbuffer Mod : register(b13)
{
    float2 jitter;
    float2 texel;
    uint debug;
    uint3 pad;
};

/* Value of the motion target where no prepass draw wrote motion. */
static const float NO_MOTION = 1000.0;

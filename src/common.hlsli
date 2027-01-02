/* Written by batman2.c. Jitter is in pixels: geometry is drawn at position + jitter. */
cbuffer Mod : register(b13)
{
    float2 jitter;
    float2 texel;
    uint debug;
    uint frame_slot;  /* slice of the current frame in frames */
    uint frame_count; /* slices with usable frames */
    uint pad;
};

#define CYCLE 8   /* frames in one cycle of the jitter */
#define FRAMES 16 /* stored frames */

/* Value of the motion target where no prepass draw wrote motion. */
static const float NO_MOTION = 1000.0;

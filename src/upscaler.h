/* Calls OptiScaler through the DLSS (NGX) interface, which it implements.
 * This part is independent of the game. */
#pragma once
#include "hook.h"

/* D3D11_TEXTURE2D_DESC.MiscFlags of color, depth and motion. OptiScaler copies a texture without it. */
#define UPSCALER_INPUT_MISC D3D11_RESOURCE_MISC_SHARED

typedef struct {
    ID3D11Resource *color;  /* jittered, no alpha */
    ID3D11Resource *depth;  /* device depth, near 1, far 0 */
    ID3D11Resource *motion; /* previous UV minus current UV, for each pixel */
    ID3D11Resource *output; /* needs D3D11_BIND_UNORDERED_ACCESS */
    float jitter[2];        /* in pixels: geometry is drawn at position + jitter */
    BOOL reset;             /* no usable history */
} UpscalerFrame;

/* Connect to OptiScaler. */
BOOL upscaler_init(ID3D11Device *dev);
/* Make the upscaler for a render size that equals the output size. */
BOOL upscaler_resize(ID3D11DeviceContext *ctx, UINT width, UINT height);
BOOL upscaler_run(ID3D11DeviceContext *ctx, const UpscalerFrame *f);

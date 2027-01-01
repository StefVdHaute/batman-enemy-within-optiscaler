#include "upscaler.h"
#include <psapi.h>

#define NGX_OK 1
#define NGX_SDK_VERSION 0x15
#define NGX_SUPER_SAMPLING 1
#define NGX_QUALITY_DLAA 5
#define NGX_MOTION_LOW_RES (1 << 1)
#define NGX_DEPTH_INVERTED (1 << 3)
#define NGX_DO_SHARPENING (1 << 5)

/* NVSDK_NGX_Parameter. MSVC puts a group of overloads in the vtable in reverse order. */
typedef struct NgxParams NgxParams;
typedef struct {
    void (*SetPointer)(NgxParams *, const char *, void *);
    void (*SetD3D12)(NgxParams *, const char *, void *);
    void (*SetD3D11)(NgxParams *, const char *, ID3D11Resource *);
    void (*SetInt)(NgxParams *, const char *, int);
    void (*SetUint)(NgxParams *, const char *, UINT);
    void (*SetDouble)(NgxParams *, const char *, double);
    void (*SetFloat)(NgxParams *, const char *, float);
    void (*SetUint64)(NgxParams *, const char *, unsigned long long);
} NgxParamsVtbl;
struct NgxParams { const NgxParamsVtbl *v; };
typedef struct NgxHandle NgxHandle;

static struct {
    int (*Init)(unsigned long long app, const wchar_t *data_dir, ID3D11Device *dev, int version, const void *info);
    int (*AllocateParameters)(NgxParams **out);
    int (*CreateFeature)(ID3D11DeviceContext *ctx, int feature, NgxParams *p, NgxHandle **out);
    int (*ReleaseFeature)(NgxHandle *h);
    int (*EvaluateFeature)(ID3D11DeviceContext *ctx, const NgxHandle *h, NgxParams *p, void *callback);
} ngx;

static NgxParams *g_params;
static NgxHandle *g_feature;
static UINT g_width, g_height;
static ID3D11Texture2D *g_exposure;

static HMODULE find_optiscaler(void)
{
    HMODULE mods[1024];
    DWORD bytes;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &bytes))
        return NULL;
    for (DWORD i = 0; i < min(bytes / sizeof *mods, ARRAYSIZE(mods)); i++) {
        if (GetProcAddress(mods[i], "NVSDK_NGX_D3D11_Init_Ext"))
            return mods[i];
    }
    return NULL;
}

/* The input is already exposed: one texel with the value 1. */
static BOOL make_exposure(ID3D11Device *dev)
{
    static const float one = 1;
    D3D11_TEXTURE2D_DESC d = { 1, 1, 1, 1, DXGI_FORMAT_R32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT,
                               D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    D3D11_SUBRESOURCE_DATA i = { &one, sizeof one, 0 };
    return SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &d, &i, &g_exposure));
}

BOOL upscaler_init(ID3D11Device *dev)
{
    HMODULE m = find_optiscaler();
    int r;
    if (!m) {
        plugin_log("ERROR OptiScaler is not loaded\n");
        return FALSE;
    }
    ngx.Init = (void *)GetProcAddress(m, "NVSDK_NGX_D3D11_Init_Ext");
    ngx.AllocateParameters = (void *)GetProcAddress(m, "NVSDK_NGX_D3D11_AllocateParameters");
    ngx.CreateFeature = (void *)GetProcAddress(m, "NVSDK_NGX_D3D11_CreateFeature");
    ngx.ReleaseFeature = (void *)GetProcAddress(m, "NVSDK_NGX_D3D11_ReleaseFeature");
    ngx.EvaluateFeature = (void *)GetProcAddress(m, "NVSDK_NGX_D3D11_EvaluateFeature");
    if (!ngx.AllocateParameters || !ngx.CreateFeature || !ngx.ReleaseFeature || !ngx.EvaluateFeature) {
        plugin_log("ERROR OptiScaler has no D3D11 interface\n");
        return FALSE;
    }
    r = ngx.Init(0, plugin_dir, dev, NGX_SDK_VERSION, NULL);
    if (r == NGX_OK)
        r = ngx.AllocateParameters(&g_params);
    if (r != NGX_OK || !make_exposure(dev)) {
        plugin_log("ERROR OptiScaler does not start: %x\n", r);
        return FALSE;
    }
    return TRUE;
}

BOOL upscaler_resize(ID3D11DeviceContext *ctx, UINT width, UINT height)
{
    const NgxParamsVtbl *v = g_params->v;
    int r;
    if (g_feature) {
        ngx.ReleaseFeature(g_feature);
        g_feature = NULL;
    }
    g_width = width;
    g_height = height;
    v->SetUint(g_params, "Width", width);
    v->SetUint(g_params, "Height", height);
    v->SetUint(g_params, "OutWidth", width);
    v->SetUint(g_params, "OutHeight", height);
    v->SetInt(g_params, "PerfQualityValue", NGX_QUALITY_DLAA);
    v->SetInt(g_params, "DLSS.Feature.Create.Flags", NGX_MOTION_LOW_RES | NGX_DEPTH_INVERTED | NGX_DO_SHARPENING);
    r = ngx.CreateFeature(ctx, NGX_SUPER_SAMPLING, g_params, &g_feature);
    plugin_log("upscaler %ux%u: %x\n", width, height, r);
    return r == NGX_OK && g_feature;
}

BOOL upscaler_run(ID3D11DeviceContext *ctx, const UpscalerFrame *f)
{
    const NgxParamsVtbl *v = g_params->v;
    v->SetD3D11(g_params, "Color", f->color);
    v->SetD3D11(g_params, "Depth", f->depth);
    v->SetD3D11(g_params, "MotionVectors", f->motion);
    v->SetD3D11(g_params, "Output", f->output);
    v->SetD3D11(g_params, "ExposureTexture", (ID3D11Resource *)g_exposure);
    v->SetFloat(g_params, "Jitter.Offset.X", f->jitter[0]);
    v->SetFloat(g_params, "Jitter.Offset.Y", f->jitter[1]);
    v->SetFloat(g_params, "MV.Scale.X", (float)g_width);
    v->SetFloat(g_params, "MV.Scale.Y", (float)g_height);
    v->SetUint(g_params, "DLSS.Render.Subrect.Dimensions.Width", g_width);
    v->SetUint(g_params, "DLSS.Render.Subrect.Dimensions.Height", g_height);
    v->SetUint(g_params, "Reset", f->reset != 0);
    return ngx.EvaluateFeature(ctx, g_feature, g_params, NULL) == NGX_OK;
}

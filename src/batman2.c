/* OptiScaler compatibility layer for Batman: The Enemy Within.
 *
 * Per frame, on the immediate context (the game uses no other):
 *   1. The first prepass draw starts the scene. Until the SMAA pass, indexed
 *      draws to the scene depth buffer get a viewport shifted by the jitter.
 *   2. The prepass pixel shaders are replaced by copies that also write motion.
 *   3. The first two SMAA passes are skipped. The last one runs the
 *      upscaler, with upscale.hlsl before and after it.
 *
 * F8 switches between the mod and the SMAA of the game. F7 selects a debug
 * view: off, motion, motion source (green: object, red: camera).
 */
#include "upscaler.h"
#include "shaders.h"
#include <stdio.h>

#define KEY_DEBUG VK_F7
#define KEY_TOGGLE VK_F8
#define DEBUG_VIEWS 3
#define JITTER_COUNT 8
#define CB_MOD 13
#define CB_CAMERA 12
#define FIRST_SRV 2

typedef ID3D11DeviceContext1 Ctx;
typedef ID3D11DeviceContext1Vtbl CtxVtbl;

typedef enum {
    PS_OTHER, PS_PRE_OPAQUE, PS_PRE_CONST_ALPHA, PS_PRE_TEX_ALPHA,
    PS_LINEAR_DEPTH, PS_SMAA_EDGES, PS_SMAA_WEIGHTS, PS_SMAA_FINAL
} PsKind;

static const struct { uint64_t hash; PsKind kind; } KNOWN_PS[] = {
    { 0x110b8ad24d484610, PS_PRE_OPAQUE },
    { 0x6538853175ee6e6c, PS_PRE_OPAQUE },
    { 0x3fb05c8d53db69b1, PS_PRE_CONST_ALPHA },
    { 0x83eb78ae907f9997, PS_PRE_TEX_ALPHA },
    { 0x6129dd1ae9279b19, PS_LINEAR_DEPTH },
    { 0xafaf8dc276ec23be, PS_SMAA_EDGES },
    { 0xd1314eca54ace5e9, PS_SMAA_WEIGHTS },
    { 0x1923ced873906aeb, PS_SMAA_FINAL },
};

static const GUID GUID_PsKind = { 0x1c5c0b52, 0x8f5e, 0x4f4a, { 0xa4, 0x35, 0x52, 0x0d, 0x1e, 0x7b, 0x90, 0x6c } };
static const float NO_MOTION[4] = { 1000, 1000, 0, 0 };

/* Same layout as cbuffer Mod in common.hlsli. */
typedef struct { float jitter[2], texel[2]; UINT debug, pad[3]; } ModConstants;

static ID3D11DeviceVtbl g_dev;
static CtxVtbl g_ctx;
static ID3D11Device *g_device;

static BOOL g_enabled = TRUE, g_failed;
static UINT g_debug;

/* Made once. */
static ID3D11PixelShader *g_ps_opaque, *g_ps_const_alpha, *g_ps_tex_alpha, *g_ps_prepare, *g_ps_finish;
static ID3D11Buffer *g_cb;

/* Made for the resolution of the scene. */
static UINT g_width, g_height;
typedef struct { ID3D11Resource *res; ID3D11RenderTargetView *rtv; ID3D11ShaderResourceView *srv; } Target;
static Target g_object_motion, g_color, g_motion, g_depth, g_output;
static ID3D11Resource *g_depth_res; /* linear depth target of the game */
static ID3D11ShaderResourceView *g_depth_srv;

/* State that the game set. */
static ID3D11PixelShader *g_game_ps;
static PsKind g_kind;
static ID3D11Resource *g_bound_depth; /* compared only, holds no reference */
static D3D11_VIEWPORT g_viewport;
static BOOL g_viewport_shifted, g_motion_bound;

/* Current frame. */
static BOOL g_in_scene, g_have_depth;
static ID3D11Resource *g_scene_depth; /* compared only, holds no reference */
static ID3D11Buffer *g_camera;
static UINT g_camera_first, g_camera_count;
static ModConstants g_constants;
static UINT g_frame, g_last_resolved_frame;

#define RELEASE(p) do { if (p) { IUnknown_Release((IUnknown *)(p)); (p) = NULL; } } while (0)

static BOOL is_prepass(PsKind k)
{
    return k == PS_PRE_OPAQUE || k == PS_PRE_CONST_ALPHA || k == PS_PRE_TEX_ALPHA;
}

static BOOL active(void)
{
    return g_enabled && !g_failed;
}

static float halton(UINT i, UINT base)
{
    float f = 1, r = 0;
    for (; i; i /= base) {
        f /= (float)base;
        r += f * (float)(i % base);
    }
    return r;
}

/* ---- resources ---- */

static BOOL make_target(Target *t, DXGI_FORMAT fmt, UINT extra_bind, UINT misc)
{
    D3D11_TEXTURE2D_DESC d = { g_width, g_height, 1, 1, fmt, { 1, 0 }, D3D11_USAGE_DEFAULT,
                               D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | extra_bind, 0, misc };
    RELEASE(t->rtv);
    RELEASE(t->srv);
    RELEASE(t->res);
    return SUCCEEDED(g_dev.CreateTexture2D(g_device, &d, NULL, (ID3D11Texture2D **)&t->res)) &&
           SUCCEEDED(g_dev.CreateRenderTargetView(g_device, t->res, NULL, &t->rtv)) &&
           SUCCEEDED(g_dev.CreateShaderResourceView(g_device, t->res, NULL, &t->srv));
}

static BOOL resize(Ctx *ctx, UINT w, UINT h)
{
    if (w == g_width && h == g_height)
        return TRUE;
    g_width = w;
    g_height = h;
    g_last_resolved_frame = 0;
    plugin_log("scene size %ux%u\n", w, h);
    return make_target(&g_object_motion, DXGI_FORMAT_R16G16_FLOAT, 0, 0) &&
           make_target(&g_color, DXGI_FORMAT_R16G16B16A16_FLOAT, 0, UPSCALER_INPUT_MISC) &&
           make_target(&g_motion, DXGI_FORMAT_R16G16_FLOAT, 0, UPSCALER_INPUT_MISC) &&
           make_target(&g_depth, DXGI_FORMAT_R32_FLOAT, 0, UPSCALER_INPUT_MISC) &&
           make_target(&g_output, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_UNORDERED_ACCESS, 0) &&
           upscaler_resize((ID3D11DeviceContext *)ctx, w, h);
}

static BOOL make_pipeline(void)
{
    D3D11_BUFFER_DESC cb = { sizeof(ModConstants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    ID3D11Device *d = g_device;
    return SUCCEEDED(g_dev.CreatePixelShader(d, prepass_opaque, sizeof prepass_opaque, NULL, &g_ps_opaque)) &&
           SUCCEEDED(g_dev.CreatePixelShader(d, prepass_const_alpha, sizeof prepass_const_alpha, NULL, &g_ps_const_alpha)) &&
           SUCCEEDED(g_dev.CreatePixelShader(d, prepass_tex_alpha, sizeof prepass_tex_alpha, NULL, &g_ps_tex_alpha)) &&
           SUCCEEDED(g_dev.CreatePixelShader(d, upscale_prepare, sizeof upscale_prepare, NULL, &g_ps_prepare)) &&
           SUCCEEDED(g_dev.CreatePixelShader(d, upscale_finish, sizeof upscale_finish, NULL, &g_ps_finish)) &&
           SUCCEEDED(g_dev.CreateBuffer(d, &cb, NULL, &g_cb));
}

static void fail(const char *why)
{
    plugin_log("ERROR %s, the mod is off\n", why);
    g_failed = TRUE;
    g_in_scene = FALSE;
}

/* ---- scene ---- */

static void upload_constants(Ctx *ctx)
{
    g_ctx.UpdateSubresource(ctx, (ID3D11Resource *)g_cb, 0, NULL, &g_constants, 0, 0);
}

static void begin_scene(Ctx *ctx)
{
    D3D11_TEXTURE2D_DESC d;
    if (!g_bound_depth)
        return;
    ID3D11Texture2D_GetDesc((ID3D11Texture2D *)g_bound_depth, &d);
    if (!resize(ctx, d.Width, d.Height)) {
        fail("cannot make the targets");
        return;
    }
    g_scene_depth = g_bound_depth;
    g_have_depth = FALSE;
    g_in_scene = TRUE;
    g_frame++;

    RELEASE(g_camera);
    g_ctx.VSGetConstantBuffers1(ctx, 0, 1, &g_camera, &g_camera_first, &g_camera_count);

    g_constants = (ModConstants){
        .jitter = { halton(g_frame % JITTER_COUNT + 1, 2) - 0.5f, halton(g_frame % JITTER_COUNT + 1, 3) - 0.5f },
        .texel = { 1.0f / (float)d.Width, 1.0f / (float)d.Height },
        .debug = g_debug,
    };
    upload_constants(ctx);
    g_ctx.PSSetConstantBuffers(ctx, CB_MOD, 1, &g_cb);
    g_ctx.ClearRenderTargetView(ctx, g_object_motion.rtv, NO_MOTION);
}

static void end_scene(void)
{
    g_in_scene = FALSE;
    RELEASE(g_camera);
}

static void bind_motion(Ctx *ctx)
{
    ID3D11RenderTargetView *rtv[2] = { 0 };
    ID3D11DepthStencilView *dsv;
    g_ctx.OMGetRenderTargets(ctx, 1, rtv, &dsv);
    rtv[1] = g_object_motion.rtv;
    g_ctx.OMSetRenderTargets(ctx, 2, rtv, dsv);
    RELEASE(rtv[0]);
    RELEASE(dsv);
    g_motion_bound = TRUE;
}

static void shift_viewport(Ctx *ctx, BOOL shift)
{
    D3D11_VIEWPORT vp = g_viewport;
    if (shift == g_viewport_shifted)
        return;
    if (shift) {
        vp.TopLeftX += g_constants.jitter[0];
        vp.TopLeftY += g_constants.jitter[1];
    }
    g_ctx.RSSetViewports(ctx, 1, &vp);
    g_viewport_shifted = shift;
}

static void before_geometry(Ctx *ctx)
{
    if (active() && is_prepass(g_kind)) {
        if (!g_in_scene)
            begin_scene(ctx);
        if (g_in_scene && !g_motion_bound && g_bound_depth == g_scene_depth)
            bind_motion(ctx);
    }
    shift_viewport(ctx, g_in_scene && g_bound_depth == g_scene_depth &&
                        g_viewport.Width == (float)g_width && g_viewport.Height == (float)g_height);
}

/* ---- resolve ---- */

static void remember_linear_depth(Ctx *ctx)
{
    ID3D11RenderTargetView *rtv;
    ID3D11Resource *res;
    g_ctx.OMGetRenderTargets(ctx, 1, &rtv, NULL);
    if (!rtv)
        return;
    ID3D11RenderTargetView_GetResource(rtv, &res);
    if (res != g_depth_res) {
        RELEASE(g_depth_srv);
        RELEASE(g_depth_res);
        if (SUCCEEDED(g_dev.CreateShaderResourceView(g_device, res, NULL, &g_depth_srv))) {
            g_depth_res = res;
            ID3D11Resource_AddRef(res);
        }
    }
    g_have_depth = g_depth_srv != NULL;
    ID3D11Resource_Release(res);
    RELEASE(rtv);
}

static BOOL can_resolve(void)
{
    return active() && g_in_scene && g_have_depth && g_camera;
}

static void resolve(Ctx *ctx, UINT n, UINT start)
{
    ID3D11RenderTargetView *game_rtv, *inputs[3] = { g_color.rtv, g_motion.rtv, g_depth.rtv };
    ID3D11DepthStencilView *dsv;
    ID3D11ShaderResourceView *old_srv[3], *srv[3] = { g_object_motion.srv, g_depth_srv, NULL };
    ID3D11BlendState *old_blend;
    ID3D11Buffer *none = NULL;
    FLOAT factor[4];
    UINT mask;
    UpscalerFrame f = { g_color.res, g_depth.res, g_motion.res, g_output.res,
                        { g_constants.jitter[0], g_constants.jitter[1] }, g_last_resolved_frame + 1 != g_frame };

    g_ctx.OMGetRenderTargets(ctx, 1, &game_rtv, &dsv);
    g_ctx.PSGetShaderResources(ctx, FIRST_SRV, 3, old_srv);
    g_ctx.OMGetBlendState(ctx, &old_blend, factor, &mask);

    g_ctx.OMSetRenderTargets(ctx, 3, inputs, NULL);
    g_ctx.OMSetBlendState(ctx, NULL, NULL, 0xffffffff);
    g_ctx.PSSetShader(ctx, g_ps_prepare, NULL, 0);
    g_ctx.PSSetShaderResources(ctx, FIRST_SRV, 3, srv);
    g_ctx.PSSetConstantBuffers1(ctx, CB_CAMERA, 1, &g_camera, &g_camera_first, &g_camera_count);
    g_ctx.Draw(ctx, n, start);

    g_ctx.OMSetRenderTargets(ctx, 0, NULL, NULL);
    if (!upscaler_run((ID3D11DeviceContext *)ctx, &f))
        fail("the upscaler reports an error");

    srv[2] = g_output.srv;
    g_ctx.OMSetRenderTargets(ctx, 1, &game_rtv, dsv);
    g_ctx.PSSetShader(ctx, g_ps_finish, NULL, 0);
    g_ctx.PSSetShaderResources(ctx, FIRST_SRV, 3, srv);
    g_ctx.Draw(ctx, n, start);

    g_ctx.OMSetBlendState(ctx, old_blend, factor, mask);
    g_ctx.PSSetShader(ctx, g_game_ps, NULL, 0);
    g_ctx.PSSetShaderResources(ctx, FIRST_SRV, 3, old_srv);
    g_ctx.PSSetConstantBuffers(ctx, CB_CAMERA, 1, &none);

    for (int i = 0; i < 3; i++)
        RELEASE(old_srv[i]);
    RELEASE(old_blend);
    RELEASE(game_rtv);
    RELEASE(dsv);
    g_last_resolved_frame = g_frame;
}

static BOOL pressed(int key, BOOL *was_down)
{
    BOOL down = (GetAsyncKeyState(key) & 0x8000) != 0;
    BOOL hit = down && !*was_down;
    *was_down = down;
    return hit;
}

static void poll_keys(void)
{
    static BOOL toggle_down, debug_down;
    if (pressed(KEY_TOGGLE, &toggle_down)) {
        g_enabled = !g_enabled;
        plugin_log("frame %u: mod %s\n", g_frame, g_enabled ? "on" : "off");
    }
    if (pressed(KEY_DEBUG, &debug_down)) {
        g_debug = (g_debug + 1) % DEBUG_VIEWS;
        plugin_log("frame %u: debug view %u\n", g_frame, g_debug);
    }
}

/* ---- hooks ---- */

static HRESULT STDMETHODCALLTYPE dev_CreatePixelShader(ID3D11Device *self, const void *code, SIZE_T size,
                                                       ID3D11ClassLinkage *link, ID3D11PixelShader **out)
{
    HRESULT hr = g_dev.CreatePixelShader(self, code, size, link, out);
    if (SUCCEEDED(hr) && out) {
        uint64_t h = plugin_hash(code, size);
        for (size_t i = 0; i < ARRAYSIZE(KNOWN_PS); i++) {
            if (KNOWN_PS[i].hash == h) {
                ID3D11PixelShader_SetPrivateData(*out, &GUID_PsKind, sizeof KNOWN_PS[i].kind, &KNOWN_PS[i].kind);
                plugin_log("found shader %016llx\n", (unsigned long long)h);
            }
        }
    }
    return hr;
}

static void STDMETHODCALLTYPE ctx_PSSetShader(Ctx *self, ID3D11PixelShader *ps, ID3D11ClassInstance *const *ci, UINT n)
{
    UINT size = sizeof g_kind;
    g_game_ps = ps;
    if (!ps || FAILED(ID3D11PixelShader_GetPrivateData(ps, &GUID_PsKind, &size, &g_kind)))
        g_kind = PS_OTHER;
    if (active()) {
        switch (g_kind) {
        case PS_PRE_OPAQUE: ps = g_ps_opaque; break;
        case PS_PRE_CONST_ALPHA: ps = g_ps_const_alpha; break;
        case PS_PRE_TEX_ALPHA: ps = g_ps_tex_alpha; break;
        default: break;
        }
    }
    g_ctx.PSSetShader(self, ps, ci, n);
}

static void targets_changed(ID3D11DepthStencilView *dsv)
{
    g_motion_bound = FALSE;
    g_bound_depth = NULL;
    if (dsv) {
        ID3D11DepthStencilView_GetResource(dsv, &g_bound_depth);
        ID3D11Resource_Release(g_bound_depth);
    }
}

static void STDMETHODCALLTYPE ctx_OMSetRenderTargets(Ctx *self, UINT n, ID3D11RenderTargetView *const *rtvs,
                                                     ID3D11DepthStencilView *dsv)
{
    targets_changed(dsv);
    g_ctx.OMSetRenderTargets(self, n, rtvs, dsv);
}

static void STDMETHODCALLTYPE ctx_RSSetViewports(Ctx *self, UINT n, const D3D11_VIEWPORT *vp)
{
    if (n)
        g_viewport = *vp;
    else
        g_viewport = (D3D11_VIEWPORT){ 0 };
    g_viewport_shifted = FALSE;
    g_ctx.RSSetViewports(self, n, vp);
}

static void STDMETHODCALLTYPE ctx_DrawIndexed(Ctx *self, UINT n, UINT start, INT base)
{
    before_geometry(self);
    g_ctx.DrawIndexed(self, n, start, base);
}

static void STDMETHODCALLTYPE ctx_DrawIndexedInstanced(Ctx *self, UINT n, UINT inst, UINT start, INT base, UINT istart)
{
    before_geometry(self);
    g_ctx.DrawIndexedInstanced(self, n, inst, start, base, istart);
}

/* The game uses Draw only for full-screen passes. */
static void STDMETHODCALLTYPE ctx_Draw(Ctx *self, UINT n, UINT start)
{
    shift_viewport(self, FALSE);
    switch (g_kind) {
    case PS_LINEAR_DEPTH:
        if (g_in_scene)
            remember_linear_depth(self);
        break;
    case PS_SMAA_EDGES:
    case PS_SMAA_WEIGHTS:
        if (can_resolve())
            return;
        break;
    case PS_SMAA_FINAL:
        if (can_resolve())
            resolve(self, n, start);
        else
            g_ctx.Draw(self, n, start);
        end_scene();
        poll_keys();
        return;
    default:
        break;
    }
    g_ctx.Draw(self, n, start);
}

/* ---- installation ---- */

void plugin_on_load(void)
{
    wchar_t path[MAX_PATH + 16];
    _snwprintf(path, ARRAYSIZE(path), L"%ls\\batman2.log", plugin_dir);
    plugin_open_log(path);
}

void plugin_on_device(ID3D11Device *dev)
{
    ID3D11DeviceContext *base;
    Ctx *ctx;
    CtxVtbl *v;

    if (g_device)
        return;
    g_device = dev;
    g_dev = *dev->lpVtbl;
    ID3D11Device_GetImmediateContext(dev, &base);
    if (FAILED(ID3D11DeviceContext_QueryInterface(base, &IID_ID3D11DeviceContext1, (void **)&ctx))) {
        plugin_log("ERROR no ID3D11DeviceContext1, the mod is off\n");
        ID3D11DeviceContext_Release(base);
        return;
    }
    v = ctx->lpVtbl;
    ID3D11DeviceContext1_Release(ctx);
    ID3D11DeviceContext_Release(base);
    if (!make_pipeline() || !upscaler_init(dev)) {
        plugin_log("ERROR cannot start, the mod is off\n");
        return;
    }
    g_ctx = *v;
    plugin_patch(&v->PSSetShader, ctx_PSSetShader);
    plugin_patch(&v->OMSetRenderTargets, ctx_OMSetRenderTargets);
    plugin_patch(&v->RSSetViewports, ctx_RSSetViewports);
    plugin_patch(&v->DrawIndexed, ctx_DrawIndexed);
    plugin_patch(&v->DrawIndexedInstanced, ctx_DrawIndexedInstanced);
    plugin_patch(&v->Draw, ctx_Draw);
    plugin_patch(&dev->lpVtbl->CreatePixelShader, dev_CreatePixelShader);
    plugin_log("mod " VERSION " installed: F8 on/off, F7 debug view\n");
}

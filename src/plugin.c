/* OptiScaler loads this DLL from its plugin folder (*.asi) and calls InitializeASI
 * before the game starts. The D3D11 imports of the game then lead to us. */
#include "hook.h"
#include <string.h>

static PFN_D3D11_CREATE_DEVICE g_create_device;
static PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN g_create_device_and_swap_chain;

static HRESULT WINAPI create_device(IDXGIAdapter *adapter, D3D_DRIVER_TYPE type, HMODULE sw, UINT flags,
                                    const D3D_FEATURE_LEVEL *levels, UINT n, UINT sdk, ID3D11Device **dev,
                                    D3D_FEATURE_LEVEL *level, ID3D11DeviceContext **ctx)
{
    HRESULT hr = g_create_device(adapter, type, sw, flags, levels, n, sdk, dev, level, ctx);
    if (SUCCEEDED(hr) && dev)
        plugin_on_device(*dev);
    return hr;
}

static HRESULT WINAPI create_device_and_swap_chain(IDXGIAdapter *adapter, D3D_DRIVER_TYPE type, HMODULE sw, UINT flags,
                                                   const D3D_FEATURE_LEVEL *levels, UINT n, UINT sdk,
                                                   const DXGI_SWAP_CHAIN_DESC *desc, IDXGISwapChain **swap,
                                                   ID3D11Device **dev, D3D_FEATURE_LEVEL *level,
                                                   ID3D11DeviceContext **ctx)
{
    HRESULT hr = g_create_device_and_swap_chain(adapter, type, sw, flags, levels, n, sdk, desc, swap, dev, level, ctx);
    if (SUCCEEDED(hr) && dev)
        plugin_on_device(*dev);
    return hr;
}

/* Returns the number of imports of the game that now lead to us. */
static int patch_imports(void)
{
    BYTE *base = (BYTE *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *d =
        (void *)(base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    int count = 0;
    for (; d->Name; d++) {
        if (_stricmp((char *)base + d->Name, "d3d11.dll"))
            continue;
        IMAGE_THUNK_DATA *name = (void *)(base + d->OriginalFirstThunk), *slot = (void *)(base + d->FirstThunk);
        for (; name->u1.AddressOfData; name++, slot++) {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
                continue;
            const char *fn = (char *)((IMAGE_IMPORT_BY_NAME *)(base + name->u1.AddressOfData))->Name;
            if (!strcmp(fn, "D3D11CreateDevice")) {
                g_create_device = (void *)slot->u1.Function;
                plugin_patch(&slot->u1.Function, create_device);
                count++;
            } else if (!strcmp(fn, "D3D11CreateDeviceAndSwapChain")) {
                g_create_device_and_swap_chain = (void *)slot->u1.Function;
                plugin_patch(&slot->u1.Function, create_device_and_swap_chain);
                count++;
            }
        }
    }
    return count;
}

__declspec(dllexport) void InitializeASI(void)
{
    plugin_on_load();
    plugin_log("plugin loaded, %d import(s) patched\n", patch_imports());
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        GetModuleFileNameW(inst, plugin_dir, MAX_PATH);
        *wcsrchr(plugin_dir, L'\\') = 0;
        DisableThreadLibraryCalls(inst);
    }
    return TRUE;
}

// d3d11.dll proxy.
//
// Why d3d11.dll and not dinput8.dll: Wreckfest is a Direct3D 11 title, so it
// always imports d3d11.dll, which makes this the one proxy name guaranteed to
// load. It is also the same slot DXVK and ReShade use - so if either of those
// is already installed in the game folder, they collide and one has to go.
#include "common.h"
#include "hooks.h"
#include "engine.h"
#include "swapwrap.h"
#include <stdio.h>
#include <string.h>

static HMODULE g_real = NULL;
static HMODULE g_self = NULL;

typedef HRESULT (WINAPI *PFN_CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE,
        UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **,
        D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
typedef HRESULT (WINAPI *PFN_CoreCreateDevice)(IDXGIFactory *, IDXGIAdapter *, UINT,
        const D3D_FEATURE_LEVEL *, UINT, ID3D11Device **);
typedef HRESULT (WINAPI *PFN_CoreCreateLayeredDevice)(const void *, DWORD, const void *,
        REFIID, void **);
typedef SIZE_T (WINAPI *PFN_CoreGetLayeredDeviceSize)(const void *, DWORD);
typedef HRESULT (WINAPI *PFN_CoreRegisterLayers)(const void *, DWORD);
typedef HRESULT (WINAPI *PFN_On12CreateDevice)(IUnknown *, UINT, const D3D_FEATURE_LEVEL *,
        UINT, IUnknown *const *, UINT, UINT, ID3D11Device **, ID3D11DeviceContext **,
        D3D_FEATURE_LEVEL *);

static void *Real(const char *name)
{
    if (!g_real) {
        char path[MAX_PATH];
        UINT n = GetSystemDirectoryA(path, MAX_PATH);
        if (n == 0 || n >= MAX_PATH - 12) {
            Logf("proxy: GetSystemDirectory failed");
            return NULL;
        }
        strcat(path, "\\d3d11.dll");
        g_real = LoadLibraryA(path);
        if (!g_real) {
            Logf("proxy: FATAL could not load %s (%lu)", path, GetLastError());
            return NULL;
        }
        Logf("proxy: real d3d11 loaded from %s", path);
    }
    void *p = (void *)GetProcAddress(g_real, name);
    if (!p) Logf("proxy: export %s missing from real d3d11.dll", name);
    return p;
}

// Called from the first creation entry point the game uses.
static void MaybeInstallHooks(void)
{
    static int tried = 0;
    if (tried) return;
    tried = 1;

    if (!g_cfg.enabled) {
        Logf("proxy: Enabled=0, forwarding only, no hooks");
        return;
    }
    if (g_cfg.d3dHooks) {
        PFN_D3D11CreateDeviceAndSwapChain p =
            (PFN_D3D11CreateDeviceAndSwapChain)Real("D3D11CreateDeviceAndSwapChain");
        if (p) HooksInstall(p);
    } else {
        Logf("proxy: D3DHooks=0, Direct3D is forwarded untouched");
    }
    EngineInit();
}

extern "C" {

__declspec(dllexport) HRESULT WINAPI D3D11CreateDevice(
    IDXGIAdapter *adapter, D3D_DRIVER_TYPE type, HMODULE sw, UINT flags,
    const D3D_FEATURE_LEVEL *levels, UINT numLevels, UINT sdk,
    ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx)
{
    Logf("proxy: D3D11CreateDevice(type=%d flags=0x%X)", (int)type, flags);
    MaybeInstallHooks();
    PFN_CreateDevice p = (PFN_CreateDevice)Real("D3D11CreateDevice");
    if (!p) return E_FAIL;
    return p(adapter, type, sw, flags, levels, numLevels, sdk, dev, got, ctx);
}

__declspec(dllexport) HRESULT WINAPI D3D11CreateDeviceAndSwapChain(
    IDXGIAdapter *adapter, D3D_DRIVER_TYPE type, HMODULE sw, UINT flags,
    const D3D_FEATURE_LEVEL *levels, UINT numLevels, UINT sdk,
    const DXGI_SWAP_CHAIN_DESC *scd, IDXGISwapChain **swap,
    ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx)
{
    Logf("proxy: D3D11CreateDeviceAndSwapChain(type=%d flags=0x%X)", (int)type, flags);
    MaybeInstallHooks();
    PFN_D3D11CreateDeviceAndSwapChain p =
        (PFN_D3D11CreateDeviceAndSwapChain)Real("D3D11CreateDeviceAndSwapChain");
    if (!p) return E_FAIL;
    HRESULT hr = p(adapter, type, sw, flags, levels, numLevels, sdk, scd, swap, dev, got, ctx);

    // Hand the game a wrapped swapchain so Present can be intercepted without
    // patching DXGI. Only the game's own swapchain: the first one created.
    static int wrapped = 0;
    if (SUCCEEDED(hr) && swap && *swap && scd && !wrapped && g_cfg.enabled && g_cfg.engineHooks) {
        wrapped = 1;
        Logf("proxy: wrapping swapchain %p (%ux%u windowed=%d hwnd=%p)", *swap,
             scd->BufferDesc.Width, scd->BufferDesc.Height, scd->Windowed, scd->OutputWindow);
        *swap = WrapSwapChain(*swap);
    }
    // Record which graphics card the game ended up on.
    if (SUCCEEDED(hr) && dev && *dev) {
        IDXGIDevice *dxgiDev = NULL;
        if (SUCCEEDED((*dev)->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxgiDev)) && dxgiDev) {
            IDXGIAdapter *ad = NULL;
            if (SUCCEEDED(dxgiDev->GetAdapter(&ad)) && ad) {
                DXGI_ADAPTER_DESC d;
                if (SUCCEEDED(ad->GetDesc(&d))) {
                    char name[128];
                    WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof(name), NULL, NULL);
                    name[sizeof(name) - 1] = 0;
                    Logf("proxy: rendering on \"%s\" (vendor 0x%04X, %u MB dedicated)", name,
                         d.VendorId, (unsigned)(d.DedicatedVideoMemory >> 20));
                }
                ad->Release();
            }
            dxgiDev->Release();
        }
    }
    return hr;
}

__declspec(dllexport) HRESULT WINAPI D3D11CoreCreateDevice(
    IDXGIFactory *factory, IDXGIAdapter *adapter, UINT flags,
    const D3D_FEATURE_LEVEL *levels, UINT numLevels, ID3D11Device **dev)
{
    PFN_CoreCreateDevice p = (PFN_CoreCreateDevice)Real("D3D11CoreCreateDevice");
    if (!p) return E_FAIL;
    return p(factory, adapter, flags, levels, numLevels, dev);
}

__declspec(dllexport) HRESULT WINAPI D3D11CoreCreateLayeredDevice(
    const void *a, DWORD b, const void *c, REFIID riid, void **obj)
{
    PFN_CoreCreateLayeredDevice p =
        (PFN_CoreCreateLayeredDevice)Real("D3D11CoreCreateLayeredDevice");
    if (!p) return E_FAIL;
    return p(a, b, c, riid, obj);
}

__declspec(dllexport) SIZE_T WINAPI D3D11CoreGetLayeredDeviceSize(const void *a, DWORD b)
{
    PFN_CoreGetLayeredDeviceSize p =
        (PFN_CoreGetLayeredDeviceSize)Real("D3D11CoreGetLayeredDeviceSize");
    if (!p) return 0;
    return p(a, b);
}

__declspec(dllexport) HRESULT WINAPI D3D11CoreRegisterLayers(const void *a, DWORD b)
{
    PFN_CoreRegisterLayers p = (PFN_CoreRegisterLayers)Real("D3D11CoreRegisterLayers");
    if (!p) return E_FAIL;
    return p(a, b);
}

__declspec(dllexport) HRESULT WINAPI D3D11On12CreateDevice(
    IUnknown *d3d12dev, UINT flags, const D3D_FEATURE_LEVEL *levels, UINT numLevels,
    IUnknown *const *queues, UINT numQueues, UINT nodeMask,
    ID3D11Device **dev, ID3D11DeviceContext **ctx, D3D_FEATURE_LEVEL *got)
{
    PFN_On12CreateDevice p = (PFN_On12CreateDevice)Real("D3D11On12CreateDevice");
    if (!p) return E_FAIL;
    return p(d3d12dev, flags, levels, numLevels, queues, numQueues, nodeMask, dev, ctx, got);
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        g_self = (HMODULE)inst;
        DisableThreadLibraryCalls(inst);
        LogInit(g_self);
        ConfigLoad();
        break;
    case DLL_PROCESS_DETACH:
        LogShutdown();
        break;
    }
    return TRUE;
}

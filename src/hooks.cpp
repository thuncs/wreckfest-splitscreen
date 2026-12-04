#include "hooks.h"
#include "census.h"
#include "engine.h"
#include <stdio.h>

// ---- vtable slot indices -------------------------------------------------
// IDXGISwapChain: IUnknown(0-2) IDXGIObject(3-6) IDXGIDeviceSubObject(7)
#define VT_SWAP_PRESENT                 8
// ID3D11DeviceContext: IUnknown(0-2) ID3D11DeviceChild(3-6)
#define VT_CTX_DRAWINDEXED              12
#define VT_CTX_DRAW                     13
#define VT_CTX_DRAWINDEXEDINSTANCED     20
#define VT_CTX_DRAWINSTANCED            21
#define VT_CTX_OMSETRENDERTARGETS       33
#define VT_CTX_RSSETVIEWPORTS           44

typedef HRESULT (STDMETHODCALLTYPE *PFN_Present)(IDXGISwapChain *, UINT, UINT);
typedef void (STDMETHODCALLTYPE *PFN_DrawIndexed)(ID3D11DeviceContext *, UINT, UINT, INT);
typedef void (STDMETHODCALLTYPE *PFN_Draw)(ID3D11DeviceContext *, UINT, UINT);
typedef void (STDMETHODCALLTYPE *PFN_DrawIndexedInstanced)(ID3D11DeviceContext *, UINT, UINT, UINT, INT, UINT);
typedef void (STDMETHODCALLTYPE *PFN_DrawInstanced)(ID3D11DeviceContext *, UINT, UINT, UINT, UINT);
typedef void (STDMETHODCALLTYPE *PFN_OMSetRenderTargets)(ID3D11DeviceContext *, UINT, ID3D11RenderTargetView *const *, ID3D11DepthStencilView *);
typedef void (STDMETHODCALLTYPE *PFN_RSSetViewports)(ID3D11DeviceContext *, UINT, const D3D11_VIEWPORT *);

static PFN_Present              o_Present              = NULL;
static PFN_DrawIndexed          o_DrawIndexed          = NULL;
static PFN_Draw                 o_Draw                 = NULL;
static PFN_DrawIndexedInstanced o_DrawIndexedInstanced = NULL;
static PFN_DrawInstanced        o_DrawInstanced        = NULL;
static PFN_OMSetRenderTargets   o_OMSetRenderTargets   = NULL;
static PFN_RSSetViewports       o_RSSetViewports       = NULL;

static int g_installed    = 0;
static int g_describedSwap = 0;
static int g_hotkeyWasDown = 0;

// ---- hook bodies ---------------------------------------------------------

static void STDMETHODCALLTYPE h_DrawIndexed(ID3D11DeviceContext *ctx, UINT n,
                                            UINT start, INT base)
{
    CensusOnDraw(1, 0, n);
    o_DrawIndexed(ctx, n, start, base);
}

static void STDMETHODCALLTYPE h_Draw(ID3D11DeviceContext *ctx, UINT n, UINT start)
{
    CensusOnDraw(0, 0, n);
    o_Draw(ctx, n, start);
}

static void STDMETHODCALLTYPE h_DrawIndexedInstanced(ID3D11DeviceContext *ctx,
        UINT perInst, UINT instCount, UINT startIdx, INT baseVtx, UINT startInst)
{
    CensusOnDraw(1, 1, perInst * (instCount ? instCount : 1));
    o_DrawIndexedInstanced(ctx, perInst, instCount, startIdx, baseVtx, startInst);
}

static void STDMETHODCALLTYPE h_DrawInstanced(ID3D11DeviceContext *ctx,
        UINT perInst, UINT instCount, UINT startVtx, UINT startInst)
{
    CensusOnDraw(0, 1, perInst * (instCount ? instCount : 1));
    o_DrawInstanced(ctx, perInst, instCount, startVtx, startInst);
}

static void STDMETHODCALLTYPE h_OMSetRenderTargets(ID3D11DeviceContext *ctx,
        UINT num, ID3D11RenderTargetView *const *rtvs, ID3D11DepthStencilView *dsv)
{
    CensusOnRenderTargets(num, rtvs, dsv);
    o_OMSetRenderTargets(ctx, num, rtvs, dsv);
}

static void STDMETHODCALLTYPE h_RSSetViewports(ID3D11DeviceContext *ctx,
        UINT num, const D3D11_VIEWPORT *vps)
{
    CensusOnViewports(num, vps);
    o_RSSetViewports(ctx, num, vps);
}

static HRESULT STDMETHODCALLTYPE h_Present(IDXGISwapChain *swap, UINT sync, UINT flags)
{
    if (!g_describedSwap) {
        g_describedSwap = 1;
        DXGI_SWAP_CHAIN_DESC d;
        if (SUCCEEDED(swap->GetDesc(&d))) {
            Logf("swapchain: %ux%u fmt=%d windowed=%d buffers=%u hwnd=%p "
                 "refresh=%u/%u sampledesc=%u/%u",
                 d.BufferDesc.Width, d.BufferDesc.Height, (int)d.BufferDesc.Format,
                 d.Windowed, d.BufferCount, d.OutputWindow,
                 d.BufferDesc.RefreshRate.Numerator,
                 d.BufferDesc.RefreshRate.Denominator,
                 d.SampleDesc.Count, d.SampleDesc.Quality);
        } else {
            Logf("swapchain: GetDesc failed");
        }
    }

    // hotkey -> capture, on key-down edge only
    if (g_cfg.censusHotkey) {
        int down = (GetAsyncKeyState(g_cfg.censusHotkey) & 0x8000) != 0;
        if (down && !g_hotkeyWasDown) CensusRequestCapture("hotkey");
        g_hotkeyWasDown = down;
    }

    UINT frame = CensusOnPresent();
    (void)frame;
    if (g_cfg.logEveryPresent) Logf("present frame %u", frame);

    return o_Present(swap, sync, flags);
}

// ---- vtable patching ----------------------------------------------------

static int PatchSlot(void *iface, int index, void *newFn, void **origOut)
{
    if (!iface) return 0;
    void **vt = *(void ***)iface;
    if (!vt) return 0;

    DWORD oldProt = 0;
    if (!VirtualProtect(&vt[index], sizeof(void *), PAGE_READWRITE, &oldProt))
        return 0;
    *origOut = vt[index];
    vt[index] = newFn;
    VirtualProtect(&vt[index], sizeof(void *), oldProt, &oldProt);
    return 1;
}

void HooksInstall(PFN_D3D11CreateDeviceAndSwapChain realCreate)
{
    if (g_installed || !realCreate) return;
    g_installed = 1;   // set up front: never try twice, even on failure

    // A hidden window just to own the throwaway swapchain.
    WNDCLASSEXA wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = DefWindowProcA;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.lpszClassName = "WfssProbeWnd";
    RegisterClassExA(&wc);

    HWND hwnd = CreateWindowExA(0, "WfssProbeWnd", "wfss", WS_OVERLAPPEDWINDOW,
                                0, 0, 64, 64, NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        Logf("hooks: CreateWindowEx failed (%lu) - census disabled", GetLastError());
        return;
    }

    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount                        = 1;
    sd.BufferDesc.Width                   = 64;
    sd.BufferDesc.Height                  = 64;
    sd.BufferDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage                        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow                       = hwnd;
    sd.SampleDesc.Count                   = 1;
    sd.Windowed                           = TRUE;
    sd.SwapEffect                         = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain      *swap = NULL;
    ID3D11Device        *dev  = NULL;
    ID3D11DeviceContext *ctx  = NULL;
    D3D_FEATURE_LEVEL    got  = (D3D_FEATURE_LEVEL)0;

    HRESULT hr = realCreate(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0,
                            NULL, 0, D3D11_SDK_VERSION,
                            &sd, &swap, &dev, &got, &ctx);
    if (FAILED(hr) || !swap || !ctx) {
        Logf("hooks: probe device creation failed hr=0x%08lX - census disabled",
             (unsigned long)hr);
        if (swap) swap->Release();
        if (ctx)  ctx->Release();
        if (dev)  dev->Release();
        DestroyWindow(hwnd);
        return;
    }
    Logf("hooks: probe device ok, feature level 0x%04X", (unsigned)got);

    int ok = 0;
    ok += PatchSlot(swap, VT_SWAP_PRESENT, (void *)&h_Present, (void **)&o_Present);
    ok += PatchSlot(ctx, VT_CTX_DRAWINDEXED, (void *)&h_DrawIndexed, (void **)&o_DrawIndexed);
    ok += PatchSlot(ctx, VT_CTX_DRAW, (void *)&h_Draw, (void **)&o_Draw);
    ok += PatchSlot(ctx, VT_CTX_DRAWINDEXEDINSTANCED, (void *)&h_DrawIndexedInstanced, (void **)&o_DrawIndexedInstanced);
    ok += PatchSlot(ctx, VT_CTX_DRAWINSTANCED, (void *)&h_DrawInstanced, (void **)&o_DrawInstanced);
    ok += PatchSlot(ctx, VT_CTX_OMSETRENDERTARGETS, (void *)&h_OMSetRenderTargets, (void **)&o_OMSetRenderTargets);
    ok += PatchSlot(ctx, VT_CTX_RSSETVIEWPORTS, (void *)&h_RSSetViewports, (void **)&o_RSSetViewports);

    Logf("hooks: patched %d/7 vtable slots", ok);

    swap->Release();
    ctx->Release();
    dev->Release();
    DestroyWindow(hwnd);

    CensusInit();
    Logf("hooks: ready. press hotkey 0x%02X in game to capture %d frame(s)",
         g_cfg.censusHotkey, g_cfg.censusFrames);
}

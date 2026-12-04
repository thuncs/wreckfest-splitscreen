// IDXGISwapChain wrapper.
//
// The game gets this object instead of the real swapchain, so Present can be
// intercepted without patching any DXGI code or vtable. That matters: the
// Steam overlay inline-hooks the real Present, and an earlier build that
// patched the vtable ended up recursing with it until the stack overflowed.
// Here the overlay keeps its hook on the real object underneath and never
// sees ours.
#include "swapwrap.h"
#include "engine.h"
#include <d3d11.h>
#include <d3dcommon.h>

// ---- scaled blit ------------------------------------------------------------
// Draws a texture into a rectangle of the backbuffer with bilinear filtering.
// Shaders are compiled once at runtime with the system's d3dcompiler_47.dll.
typedef HRESULT (WINAPI *PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const void *, void *,
                                         LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);

static const char kShader[] =
    "Texture2D t : register(t0); SamplerState s : register(s0);\n"
    "struct V { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
    "V vs(uint id : SV_VertexID) { V o; o.uv = float2((id << 1) & 2, id & 2);\n"
    "  o.p = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
    "float4 ps(V i) : SV_Target { return float4(t.Sample(s, i.uv).rgb, 1); }\n";

struct Scaler {
    ID3D11VertexShader      *vs = NULL;
    ID3D11PixelShader       *ps = NULL;
    ID3D11SamplerState      *samp = NULL;
    ID3D11RasterizerState   *rast = NULL;
    ID3D11DepthStencilState *depth = NULL;
    ID3D11BlendState        *blend = NULL;
    int tried = 0, ok = 0;

    void Init(ID3D11Device *dev)
    {
        if (tried) return;
        tried = 1;
        HMODULE comp = LoadLibraryA("d3dcompiler_47.dll");
        if (!comp) comp = LoadLibraryA("d3dcompiler_43.dll");
        PFN_D3DCompile compile = comp ? (PFN_D3DCompile)(void *)GetProcAddress(comp, "D3DCompile") : NULL;
        if (!compile) { Logf("scaler: no shader compiler available"); return; }

        ID3DBlob *vb = NULL, *pb = NULL, *err = NULL;
        HRESULT h1 = compile(kShader, sizeof(kShader) - 1, "wfss", NULL, NULL, "vs", "vs_4_0", 0, 0, &vb, &err);
        if (err) { Logf("scaler: vs: %s", (const char *)err->GetBufferPointer()); err->Release(); err = NULL; }
        HRESULT h2 = compile(kShader, sizeof(kShader) - 1, "wfss", NULL, NULL, "ps", "ps_4_0", 0, 0, &pb, &err);
        if (err) { Logf("scaler: ps: %s", (const char *)err->GetBufferPointer()); err->Release(); err = NULL; }
        if (SUCCEEDED(h1) && SUCCEEDED(h2) && vb && pb) {
            h1 = dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), NULL, &vs);
            h2 = dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), NULL, &ps);
        }
        if (vb) vb->Release();
        if (pb) pb->Release();

        D3D11_SAMPLER_DESC sd; ZeroMemory(&sd, sizeof(sd));
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        dev->CreateSamplerState(&sd, &samp);

        D3D11_RASTERIZER_DESC rd; ZeroMemory(&rd, sizeof(rd));
        rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
        dev->CreateRasterizerState(&rd, &rast);

        D3D11_DEPTH_STENCIL_DESC dd; ZeroMemory(&dd, sizeof(dd));
        dev->CreateDepthStencilState(&dd, &depth);

        D3D11_BLEND_DESC bd; ZeroMemory(&bd, sizeof(bd));
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        dev->CreateBlendState(&bd, &blend);

        ok = vs && ps && samp && rast && depth && blend;
        Logf("scaler: %s (vs=0x%08lX ps=0x%08lX)", ok ? "ready" : "FAILED to initialise",
             (unsigned long)h1, (unsigned long)h2);
    }

    // One-pixel textures for the marker over the other player's car: its
    // colour and a black edge. Drawn with the same shader as the halves, as a
    // stack of thin rectangles that narrow downwards into a point.
    ID3D11Texture2D *dotTex[2] = {NULL, NULL};
    ID3D11ShaderResourceView *dotSrv[2] = {NULL, NULL};
    unsigned dotRgb = 0xFFFFFFFF;
    void MakeDots(ID3D11Device *dev, unsigned rgb)
    {
        if (dotSrv[0] && dotSrv[1] && rgb == dotRgb) return;
        for (int i = 0; i < 2; i++) {
            if (dotSrv[i]) { dotSrv[i]->Release(); dotSrv[i] = NULL; }
            if (dotTex[i]) { dotTex[i]->Release(); dotTex[i] = NULL; }
        }
        dotRgb = rgb;
        // B8G8R8A8 byte order: blue, green, red, alpha
        unsigned px[2] = {0xFF000000u | (rgb & 0xFFFFFF), 0xFF000000u};
        for (int i = 0; i < 2; i++) {
            D3D11_TEXTURE2D_DESC t; ZeroMemory(&t, sizeof(t));
            t.Width = t.Height = 1; t.MipLevels = 1; t.ArraySize = 1;
            t.Format = DXGI_FORMAT_B8G8R8A8_UNORM; t.SampleDesc.Count = 1;
            t.Usage = D3D11_USAGE_IMMUTABLE; t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA d; d.pSysMem = &px[i]; d.SysMemPitch = 4; d.SysMemSlicePitch = 4;
            if (SUCCEEDED(dev->CreateTexture2D(&t, &d, &dotTex[i])) && dotTex[i])
                dev->CreateShaderResourceView(dotTex[i], NULL, &dotSrv[i]);
        }
    }
    struct Marker { int show; float x, y, size; };   // x, y in that half's frame, -1..1, y up; size in frame heights

    static void Rect(ID3D11DeviceContext *ctx, FLOAT x0, FLOAT y0, FLOAT x1, FLOAT y1,
                     FLOAT cx0, FLOAT cy0, FLOAT cx1, FLOAT cy1)
    {
        if (x0 < cx0) x0 = cx0;
        if (y0 < cy0) y0 = cy0;
        if (x1 > cx1) x1 = cx1;
        if (y1 > cy1) y1 = cy1;
        if (x1 - x0 < 0.5f || y1 - y0 < 0.5f) return;
        D3D11_VIEWPORT vp = {x0, y0, x1 - x0, y1 - y0, 0.f, 1.f};
        ctx->RSSetViewports(1, &vp);
        ctx->Draw(3, 0);
    }

    // Draw srv[0] into the top half and srv[1] into the bottom half of rtv.
    // fit = 0: each picture fills its half edge to edge (the game rendered it
    //          at twice the aspect ratio for this).
    // fit = 1: each picture keeps its own proportions - half size, centred,
    //          black to the left and right.
    // mode: 0 full width, 2 true proportions, 1 = the halves are already in
    // place (cropped copy) and only the markers are drawn.
    void DrawHalves(ID3D11DeviceContext *ctx, ID3D11RenderTargetView *rtv,
                    ID3D11ShaderResourceView *srv[2], UINT w, UINT h, int mode, const Marker *mk)
    {
        int fit = mode == 2;
        // save the pipeline state we touch
        ID3D11RenderTargetView *oRtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {0};
        ID3D11DepthStencilView *oDsv = NULL;
        ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oRtv, &oDsv);
        UINT nVp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        D3D11_VIEWPORT oVp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
        ctx->RSGetViewports(&nVp, oVp);
        ID3D11RasterizerState *oRast = NULL;           ctx->RSGetState(&oRast);
        ID3D11DepthStencilState *oDepth = NULL; UINT oRef = 0; ctx->OMGetDepthStencilState(&oDepth, &oRef);
        ID3D11BlendState *oBlend = NULL; FLOAT oBf[4]; UINT oMask = 0; ctx->OMGetBlendState(&oBlend, oBf, &oMask);
        ID3D11InputLayout *oIl = NULL;                 ctx->IAGetInputLayout(&oIl);
        D3D11_PRIMITIVE_TOPOLOGY oTopo;                ctx->IAGetPrimitiveTopology(&oTopo);
        ID3D11VertexShader *oVs = NULL; ID3D11ClassInstance *oVsCi[8]; UINT nVsCi = 8; ctx->VSGetShader(&oVs, oVsCi, &nVsCi);
        ID3D11PixelShader  *oPs = NULL; ID3D11ClassInstance *oPsCi[8]; UINT nPsCi = 8; ctx->PSGetShader(&oPs, oPsCi, &nPsCi);
        ID3D11GeometryShader *oGs = NULL; ID3D11ClassInstance *oGsCi[8]; UINT nGsCi = 8; ctx->GSGetShader(&oGs, oGsCi, &nGsCi);
        ID3D11HullShader *oHs = NULL; ID3D11ClassInstance *oHsCi[8]; UINT nHsCi = 8; ctx->HSGetShader(&oHs, oHsCi, &nHsCi);
        ID3D11DomainShader *oDs = NULL; ID3D11ClassInstance *oDsCi[8]; UINT nDsCi = 8; ctx->DSGetShader(&oDs, oDsCi, &nDsCi);
        ID3D11ShaderResourceView *oSrv = NULL;         ctx->PSGetShaderResources(0, 1, &oSrv);
        ID3D11SamplerState *oSamp = NULL;              ctx->PSGetSamplers(0, 1, &oSamp);

        // A predicate left set by the engine's occlusion queries would make the
        // two draws below vanish whenever that query came back "hidden",
        // leaving only the cleared (black) backbuffer.
        ID3D11Predicate *oPred = NULL; BOOL oPredVal = FALSE;
        ctx->GetPredication(&oPred, &oPredVal);
        ctx->SetPredication(NULL, FALSE);
        D3D11_RECT oSc[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]; UINT nSc = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        ctx->RSGetScissorRects(&nSc, oSc);

        FLOAT bf[4] = {0, 0, 0, 0};
        FLOAT black[4] = {0, 0, 0, 1};
        if (mode != 1) ctx->ClearRenderTargetView(rtv, black);      // leaves a thin black divider between the halves
        ctx->OMSetRenderTargets(1, &rtv, NULL);
        ctx->RSSetState(rast);
        ctx->OMSetDepthStencilState(depth, 0);
        ctx->OMSetBlendState(blend, bf, 0xFFFFFFFF);
        ctx->IASetInputLayout(NULL);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs, NULL, 0);
        ctx->PSSetShader(ps, NULL, 0);
        ctx->GSSetShader(NULL, NULL, 0);
        ctx->HSSetShader(NULL, NULL, 0);
        ctx->DSSetShader(NULL, NULL, 0);
        ctx->PSSetSamplers(0, 1, &samp);
        for (int i = 0; i < 2 && mode != 1; i++) {
            // one pixel short on the inner edge of each half: a two-pixel divider
            FLOAT bandH = (FLOAT)(h / 2) - 1.f;
            FLOAT bandW = fit ? bandH * (FLOAT)w / (FLOAT)h : (FLOAT)w;
            D3D11_VIEWPORT vp = {((FLOAT)w - bandW) * 0.5f, (FLOAT)(i ? (h / 2) + 1 : 0), bandW, bandH, 0.f, 1.f};
            ctx->RSSetViewports(1, &vp);
            ctx->PSSetShaderResources(0, 1, &srv[i]);
            ctx->Draw(3, 0);
        }
        // the marker over the other player's car, one per half
        for (int i = 0; mk && i < 2; i++) {
            if (!mk[i].show || !dotSrv[0] || !dotSrv[1]) continue;
            // the rectangle of the screen this half's picture occupies, and
            // where the whole frame would sit (the cropped view shows only
            // its middle band)
            FLOAT bandTop = (FLOAT)(i ? (h / 2) + (mode == 1 ? 0 : 1) : 0);
            FLOAT bandH   = (mode == 1) ? (FLOAT)(h / 2) : (FLOAT)(h / 2) - 1.f;
            FLOAT bandW   = fit ? bandH * (FLOAT)w / (FLOAT)h : (FLOAT)w;
            FLOAT bandL   = ((FLOAT)w - bandW) * 0.5f;
            FLOAT frameH  = (mode == 1) ? (FLOAT)h : bandH;
            FLOAT frameT  = (mode == 1) ? bandTop - (FLOAT)(h / 4) : bandTop;
            FLOAT px = bandL + (mk[i].x + 1.f) * 0.5f * bandW;
            FLOAT py = frameT + (1.f - mk[i].y) * 0.5f * frameH;      // the point of the marker
            FLOAT sz = mk[i].size * (FLOAT)h * 0.5f;                  // in pixels of a half
            if (sz < 6.f) sz = 6.f;                                    // the engine side sets the real limits
            if (px < bandL + sz) px = bandL + sz;                      // keep it whole at the edges
            if (px > bandL + bandW - sz) px = bandL + bandW - sz;
            if (py < bandTop + sz + 2.f) py = bandTop + sz + 2.f;
            if (py > bandTop + bandH - 2.f) py = bandTop + bandH - 2.f;
            const int strips = 8;
            FLOAT edge = sz > 24.f ? 3.f : 2.f;
            for (int pass = 0; pass < 2; pass++) {                     // black edge first, colour on top
                ctx->PSSetShaderResources(0, 1, &dotSrv[pass ? 0 : 1]);
                FLOAT grow = pass ? 0.f : edge;
                for (int k = 0; k < strips; k++) {
                    FLOAT y1 = py - sz * (FLOAT)k / strips;            // bottom of the strip
                    FLOAT y0 = py - sz * (FLOAT)(k + 1) / strips;
                    FLOAT halfW = sz * 0.5f * ((FLOAT)k + 1.f) / strips;
                    Rect(ctx, px - halfW - grow, y0 - grow, px + halfW + grow, y1 + grow,
                         bandL, bandTop, bandL + bandW, bandTop + bandH);
                }
            }
        }

        // restore
        ctx->SetPredication(oPred, oPredVal);
        if (oPred) oPred->Release();
        if (nSc) ctx->RSSetScissorRects(nSc, oSc);
        ctx->PSSetShaderResources(0, 1, &oSrv);
        ctx->PSSetSamplers(0, 1, &oSamp);
        ctx->VSSetShader(oVs, oVsCi, nVsCi);
        ctx->PSSetShader(oPs, oPsCi, nPsCi);
        ctx->GSSetShader(oGs, oGsCi, nGsCi);
        ctx->HSSetShader(oHs, oHsCi, nHsCi);
        ctx->DSSetShader(oDs, oDsCi, nDsCi);
        ctx->IASetPrimitiveTopology(oTopo);
        ctx->IASetInputLayout(oIl);
        ctx->OMSetBlendState(oBlend, oBf, oMask);
        ctx->OMSetDepthStencilState(oDepth, oRef);
        ctx->RSSetState(oRast);
        if (nVp) ctx->RSSetViewports(nVp, oVp);
        ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oRtv, oDsv);

        for (UINT i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; i++) if (oRtv[i]) oRtv[i]->Release();
        if (oDsv) oDsv->Release();
        if (oRast) oRast->Release();
        if (oDepth) oDepth->Release();
        if (oBlend) oBlend->Release();
        if (oIl) oIl->Release();
        if (oVs) oVs->Release();
        if (oPs) oPs->Release();
        if (oGs) oGs->Release();
        if (oHs) oHs->Release();
        if (oDs) oDs->Release();
        for (UINT i = 0; i < nVsCi && i < 8; i++) if (oVsCi[i]) oVsCi[i]->Release();
        for (UINT i = 0; i < nPsCi && i < 8; i++) if (oPsCi[i]) oPsCi[i]->Release();
        for (UINT i = 0; i < nGsCi && i < 8; i++) if (oGsCi[i]) oGsCi[i]->Release();
        for (UINT i = 0; i < nHsCi && i < 8; i++) if (oHsCi[i]) oHsCi[i]->Release();
        for (UINT i = 0; i < nDsCi && i < 8; i++) if (oDsCi[i]) oDsCi[i]->Release();
        if (oSrv) oSrv->Release();
        if (oSamp) oSamp->Release();
    }
};
static Scaler g_scaler;

class SwapChainWrap final : public IDXGISwapChain {
public:
    explicit SwapChainWrap(IDXGISwapChain *real) : m_real(real) {}

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **out) override
    {
        if (!out) return E_POINTER;
        if (IsEqualGUID(riid, __uuidof(IUnknown)) || IsEqualGUID(riid, __uuidof(IDXGIObject)) ||
            IsEqualGUID(riid, __uuidof(IDXGIDeviceSubObject)) ||
            IsEqualGUID(riid, __uuidof(IDXGISwapChain))) {
            *out = static_cast<IDXGISwapChain *>(this);
            AddRef();
            return S_OK;
        }
        // Newer interfaces (IDXGISwapChain1+) go straight to the real object.
        return m_real->QueryInterface(riid, out);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return m_real->AddRef(); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG left = m_real->Release();
        if (left == 0) { ReleaseTextures(); delete this; }
        return left;
    }

    // IDXGIObject
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID n, UINT s, const void *d) override { return m_real->SetPrivateData(n, s, d); }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID n, const IUnknown *u) override { return m_real->SetPrivateDataInterface(n, u); }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID n, UINT *s, void *d) override { return m_real->GetPrivateData(n, s, d); }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID riid, void **p) override { return m_real->GetParent(riid, p); }
    // IDXGIDeviceSubObject
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid, void **d) override { return m_real->GetDevice(riid, d); }

    // IDXGISwapChain
    HRESULT STDMETHODCALLTYPE Present(UINT sync, UINT flags) override
    {
        InterlockedIncrement(&g_presentCount);
        LARGE_INTEGER t0, t1;
        int hold = 0;
        if (!(flags & DXGI_PRESENT_TEST)) {
            QueryPerformanceCounter(&t0);
            hold = Compose(sync);
            QueryPerformanceCounter(&t1);
            g_tCompose.ticks += t1.QuadPart - t0.QuadPart;
            g_tCompose.calls++;
        }
        // The first frame of a pair is not shown by itself: the picture on
        // screen changes once per pair, with both halves new. The game then
        // waits for the display once per pair instead of once per frame, so
        // each player gets up to the display's full rate instead of half.
        if (hold && !m_heldLast) {
            m_heldLast = 1;
            InterlockedIncrement(&g_heldPresents);
            return S_OK;
        }
        int wasPair = m_heldLast;
        m_heldLast = 0;
        QueryPerformanceCounter(&t0);
        HRESULT hr = m_real->Present(sync, flags);
        QueryPerformanceCounter(&t1);
        g_tPresent.ticks += t1.QuadPart - t0.QuadPart;
        g_tPresent.calls++;
        // Even without vertical sync Present can hold the game back (the
        // graphics card has a queue of frames to work through). If that wait
        // is a large share of the time for two seconds running, the pairing
        // is skewing the two players' frame times the same way and is
        // switched off until the split next starts.
        if (!EngineSplitActive()) { m_pairsOff = 0; m_waitTicks = 0; m_waitSince = 0; m_waitBad = 0; }
        else if (wasPair && !m_pairsOff) {
            LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
            if (!m_waitSince) { m_waitSince = t0.QuadPart; m_waitTicks = 0; }
            m_waitTicks += t1.QuadPart - t0.QuadPart;
            LONGLONG span = t1.QuadPart - m_waitSince;
            if (span >= fq.QuadPart) {
                double share = (double)m_waitTicks / (double)span;
                m_waitBad = share > 0.30 ? m_waitBad + 1 : 0;
                if (m_waitBad >= 2) {
                    m_pairsOff = 1;
                    Logf("compose: Present is holding the game back %.0f%% of the time; frames go to the screen one at a time again", share * 100.0);
                }
                m_waitSince = 0;
            }
        }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE GetBuffer(UINT i, REFIID riid, void **s) override { return m_real->GetBuffer(i, riid, s); }
    HRESULT STDMETHODCALLTYPE SetFullscreenState(BOOL f, IDXGIOutput *t) override { return m_real->SetFullscreenState(f, t); }
    HRESULT STDMETHODCALLTYPE GetFullscreenState(BOOL *f, IDXGIOutput **t) override { return m_real->GetFullscreenState(f, t); }
    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_SWAP_CHAIN_DESC *d) override { return m_real->GetDesc(d); }
    HRESULT STDMETHODCALLTYPE ResizeBuffers(UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT fl) override
    {
        ReleaseTextures();
        return m_real->ResizeBuffers(n, w, h, f, fl);
    }
    HRESULT STDMETHODCALLTYPE ResizeTarget(const DXGI_MODE_DESC *d) override { return m_real->ResizeTarget(d); }
    HRESULT STDMETHODCALLTYPE GetContainingOutput(IDXGIOutput **o) override { return m_real->GetContainingOutput(o); }
    HRESULT STDMETHODCALLTYPE GetFrameStatistics(DXGI_FRAME_STATISTICS *s) override { return m_real->GetFrameStatistics(s); }
    HRESULT STDMETHODCALLTYPE GetLastPresentCount(UINT *c) override { return m_real->GetLastPresentCount(c); }

private:
    IDXGISwapChain  *m_real;
    ID3D11Texture2D *m_tex[2]   = {NULL, NULL};
    ID3D11ShaderResourceView *m_srv[2] = {NULL, NULL};
    int              m_lastMode = -1;
    int              m_have[2]  = {0, 0};
    UINT             m_w = 0, m_h = 0;
    int              m_warned = 0, m_announced = 0;
    int              m_heldLast = 0;      // the previous frame was kept back for its pair
    int              m_pairsOff = 0, m_waitBad = 0;
    LONGLONG         m_waitTicks = 0, m_waitSince = 0;

    void ReleaseTextures()
    {
        for (int i = 0; i < 2; i++) {
            if (m_srv[i]) { m_srv[i]->Release(); m_srv[i] = NULL; }
            if (m_tex[i]) { m_tex[i]->Release(); m_tex[i] = NULL; }
            m_have[i] = 0;
        }
        m_w = m_h = 0;
    }

    // The finished frame in the backbuffer is one player's full-screen view.
    // File it under that player, then rebuild the backbuffer as two bands:
    // the middle half of player 1's picture on top, player 2's underneath.
    // Returns 1 when this frame was only filed away and should not be shown
    // by itself.
    int Compose(UINT sync)
    {
        int hold = 0;
        // Always consume this frame's label, split or not, so the label queue
        // stays in step with the frames.
        int label = EnginePresentLabel();
        if (!EngineSplitActive()) {
            if (m_have[0] || m_have[1]) { m_have[0] = m_have[1] = 0; m_announced = 0; }
            if (!g_bbWidth) {            // the engine needs the size before the split starts
                DXGI_SWAP_CHAIN_DESC sd;
                if (SUCCEEDED(m_real->GetDesc(&sd))) {
                    g_bbWidth = (LONG)sd.BufferDesc.Width; g_bbHeight = (LONG)sd.BufferDesc.Height;
                }
            }
            return 0;
        }

        ID3D11Texture2D *bb = NULL;
        if (FAILED(m_real->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&bb)) || !bb) return 0;

        D3D11_TEXTURE2D_DESC d;
        bb->GetDesc(&d);
        g_bbWidth = (LONG)d.Width; g_bbHeight = (LONG)d.Height;
        ID3D11Device *dev = NULL;
        bb->GetDevice(&dev);
        ID3D11DeviceContext *ctx = NULL;
        if (dev) dev->GetImmediateContext(&ctx);

        if (dev && ctx && d.SampleDesc.Count == 1) {
            if (!m_tex[0] || d.Width != m_w || d.Height != m_h) {
                ReleaseTextures();
                D3D11_TEXTURE2D_DESC t = d;
                t.Usage = D3D11_USAGE_DEFAULT;
                t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                t.CPUAccessFlags = 0;
                t.MiscFlags = 0;
                t.MipLevels = 1;
                t.ArraySize = 1;
                HRESULT h0 = dev->CreateTexture2D(&t, NULL, &m_tex[0]);
                HRESULT h1 = dev->CreateTexture2D(&t, NULL, &m_tex[1]);
                if (FAILED(h0) || FAILED(h1)) {
                    if (!m_warned++) Logf("compose: CreateTexture2D failed 0x%08lX 0x%08lX",
                                          (unsigned long)h0, (unsigned long)h1);
                    ReleaseTextures();
                } else {
                    m_w = d.Width; m_h = d.Height;
                    dev->CreateShaderResourceView(m_tex[0], NULL, &m_srv[0]);
                    dev->CreateShaderResourceView(m_tex[1], NULL, &m_srv[1]);
                    Logf("compose: per-player textures %ux%u format %d (srv %p %p)", m_w, m_h,
                         (int)d.Format, m_srv[0], m_srv[1]);
                }
            }
            if (m_tex[0] && m_tex[1]) {
                int p = label;
                ctx->CopyResource(m_tex[p], bb);
                // Both halves already have a picture and this is the first
                // frame of a pair: keep it for the Present of the second.
                // Only where Present does not wait for the display (vertical
                // sync off). With it on, the one wait per pair falls after
                // player 2's frame every time: player 1's frames then follow a
                // long gap and player 2's a short one, and the HUD, which
                // counts its animations in frame time, ran at a fifth of its
                // speed for player 2 (26 Nov: "player 2's UI is glitched").
                if (p == 0 && m_have[0] && m_have[1] && !m_heldLast && sync == 0 && !m_pairsOff && EnginePairFrames()) {
                    hold = 1;
                    ctx->Flush();            // let the graphics card start on it now
                }
                m_have[p] = 1;

                if (m_have[0] && m_have[1] && !hold) {
                    UINT half = m_h / 2, top = m_h / 4;
                    int mode = EngineViewMode();
                    int drawn = 0;
                    Scaler::Marker mk[2] = {{0, 0, 0, 0}, {0, 0, 0, 0}};
                    unsigned rgb = 0x00E5FF;
                    for (int i = 0; i < 2; i++)
                        mk[i].show = EngineMarker(i, &mk[i].x, &mk[i].y, &mk[i].size, &rgb);
                    int anyMark = mk[0].show || mk[1].show;
                    if ((mode != 1 || anyMark) && m_srv[0] && m_srv[1]) g_scaler.Init(dev);
                    if (anyMark && g_scaler.ok) g_scaler.MakeDots(dev, rgb);
                    if (mode != 1 && m_srv[0] && m_srv[1]) {
                        // scale each whole frame into its half
                        ID3D11RenderTargetView *rtv = NULL;
                        if (g_scaler.ok && SUCCEEDED(dev->CreateRenderTargetView(bb, NULL, &rtv)) && rtv) {
                            g_scaler.DrawHalves(ctx, rtv, m_srv, m_w, m_h, mode, mk);
                            rtv->Release();
                            drawn = 1;
                        }
                    }
                    if (!drawn) {
                        // cropped view: the middle band of each frame, unscaled
                        D3D11_BOX box = {0, top, 0, m_w, top + half, 1};
                        ctx->CopySubresourceRegion(bb, 0, 0, 0,    0, m_tex[0], 0, &box);
                        ctx->CopySubresourceRegion(bb, 0, 0, half, 0, m_tex[1], 0, &box);
                        mode = 1;
                        ID3D11RenderTargetView *rtv = NULL;
                        if (anyMark && g_scaler.ok && SUCCEEDED(dev->CreateRenderTargetView(bb, NULL, &rtv)) && rtv) {
                            g_scaler.DrawHalves(ctx, rtv, m_srv, m_w, m_h, 1, mk);
                            rtv->Release();
                        }
                    }
                    if (mode != m_lastMode) {
                        m_lastMode = mode;
                        Logf("compose: two halves of %ux%u, %s", m_w, half,
                             mode == 0 ? "full width" : mode == 2 ? "true proportions, black borders" : "cropped view");
                    }
                }
            }
        } else if (!m_warned++) {
            Logf("compose: cannot split this backbuffer (dev=%p ctx=%p samples=%u)",
                 dev, ctx, d.SampleDesc.Count);
        }

        if (ctx) ctx->Release();
        if (dev) dev->Release();
        bb->Release();
        return hold;
    }
};

IDXGISwapChain *WrapSwapChain(IDXGISwapChain *real)
{
    return new SwapChainWrap(real);
}

#include "census.h"
#include <stdio.h>
#include <string.h>

#define MAX_PASSES 512

struct Pass {
    void  *rtv0;
    void  *dsv;
    float  x, y, w, h;
    UINT   numVp;
    UINT   draws;
    UINT   indexed;
    UINT   instanced;
    UINT   verts;        // summed vertex/index counts, a rough "how much geometry"
};

static Pass  g_passes[MAX_PASSES];
static int   g_nPasses      = 0;
static int   g_passOpen     = 0;      // is g_passes[g_nPasses-1] accepting draws
static UINT  g_frame        = 0;
static int   g_capturing    = 0;
static int   g_framesLeft   = 0;
static char  g_reason[64]   = {0};
static char  g_outPath[MAX_PATH] = {0};
static int   g_captureCount = 0;

// Current target/viewport state, so we only open a new pass when it changes.
static void *g_curRtv = (void *)(intptr_t)-1;
static void *g_curDsv = (void *)(intptr_t)-1;
static float g_curVp[4] = {-1.f, -1.f, -1.f, -1.f};
static UINT  g_curNumVp = 0;

void CensusInit(void)
{
    _snprintf(g_outPath, MAX_PATH, "%swfss_census.txt", ModDir());
    g_outPath[MAX_PATH - 1] = 0;
    FILE *f = fopen(g_outPath, "wb");
    if (f) {
        fprintf(f, "Wreckfest Splitscreen - render pass census\r\n");
        fprintf(f, "Each 'pass' is a distinct render-target + viewport that received draw calls.\r\n\r\n");
        fclose(f);
    }
    Logf("census: writing to %s", g_outPath);
}

static void OpenPass(void)
{
    if (g_nPasses >= MAX_PASSES) { g_passOpen = 0; return; }
    Pass *p = &g_passes[g_nPasses++];
    memset(p, 0, sizeof(*p));
    p->rtv0  = g_curRtv;
    p->dsv   = g_curDsv;
    p->x     = g_curVp[0];
    p->y     = g_curVp[1];
    p->w     = g_curVp[2];
    p->h     = g_curVp[3];
    p->numVp = g_curNumVp;
    g_passOpen = 1;
}

void CensusOnRenderTargets(UINT numViews, ID3D11RenderTargetView *const *rtvs,
                           ID3D11DepthStencilView *dsv)
{
    void *rtv0 = (numViews > 0 && rtvs) ? (void *)rtvs[0] : NULL;
    if (rtv0 != g_curRtv || (void *)dsv != g_curDsv) {
        g_curRtv   = rtv0;
        g_curDsv   = (void *)dsv;
        g_passOpen = 0;          // next draw opens a fresh pass
    }
}

void CensusOnViewports(UINT numViewports, const D3D11_VIEWPORT *vps)
{
    if (numViewports == 0 || !vps) { g_curNumVp = numViewports; return; }
    if (vps[0].TopLeftX != g_curVp[0] || vps[0].TopLeftY != g_curVp[1] ||
        vps[0].Width    != g_curVp[2] || vps[0].Height   != g_curVp[3] ||
        numViewports    != g_curNumVp) {
        g_curVp[0] = vps[0].TopLeftX;
        g_curVp[1] = vps[0].TopLeftY;
        g_curVp[2] = vps[0].Width;
        g_curVp[3] = vps[0].Height;
        g_curNumVp = numViewports;
        g_passOpen = 0;
    }
}

void CensusOnDraw(int indexed, int instanced, UINT vertexOrIndexCount)
{
    if (!g_passOpen) OpenPass();
    if (!g_passOpen || g_nPasses == 0) return;
    Pass *p = &g_passes[g_nPasses - 1];
    p->draws++;
    if (indexed)   p->indexed++;
    if (instanced) p->instanced++;
    p->verts += vertexOrIndexCount;
}

static void WriteFrame(void)
{
    FILE *f = fopen(g_outPath, "ab");
    if (!f) return;

    UINT totalDraws = 0;
    int  bigPasses  = 0;
    for (int i = 0; i < g_nPasses; i++) totalDraws += g_passes[i].draws;

    fprintf(f, "=== frame %u  (%s)  passes=%d  draws=%u ===\r\n",
            g_frame, g_reason, g_nPasses, totalDraws);

    for (int i = 0; i < g_nPasses; i++) {
        Pass *p = &g_passes[i];
        if ((int)p->draws < g_cfg.viewportMinDraws) continue;
        bigPasses++;
        fprintf(f,
                "  pass %3d  rtv=%p dsv=%p  vp=%.0f,%.0f %.0fx%.0f (n=%u)  "
                "draws=%u (idx %u, inst %u)  geom=%u\r\n",
                i, p->rtv0, p->dsv, p->x, p->y, p->w, p->h, p->numVp,
                p->draws, p->indexed, p->instanced, p->verts);
    }

    // The interesting summary: how many passes look like a real scene camera?
    // Heuristic - a pass with a large viewport and a lot of geometry.
    float maxW = 0.f, maxH = 0.f;
    for (int i = 0; i < g_nPasses; i++) {
        if (g_passes[i].w > maxW) maxW = g_passes[i].w;
        if (g_passes[i].h > maxH) maxH = g_passes[i].h;
    }
    int sceneLike = 0, mirrorLike = 0;
    for (int i = 0; i < g_nPasses; i++) {
        Pass *p = &g_passes[i];
        if (p->draws < 20) continue;
        if (maxW > 0.f && p->w >= maxW * 0.6f && p->h >= maxH * 0.6f) sceneLike++;
        else if (p->w >= 64.f && p->h >= 64.f)                        mirrorLike++;
    }
    fprintf(f, "  -- listed %d pass(es); backbuffer-ish %.0fx%.0f; "
               "scene-sized passes=%d, smaller view passes=%d\r\n\r\n",
            bigPasses, maxW, maxH, sceneLike, mirrorLike);
    fclose(f);
}

UINT CensusOnPresent(void)
{
    g_frame++;

    if (g_capturing) {
        WriteFrame();
        if (--g_framesLeft <= 0) {
            g_capturing = 0;
            Logf("census: capture #%d finished at frame %u -> %s",
                 g_captureCount, g_frame, g_outPath);
        }
    }

    // reset for the next frame
    g_nPasses  = 0;
    g_passOpen = 0;

    if (!g_capturing && g_cfg.autoCaptureFrame > 0 &&
        g_frame == (UINT)g_cfg.autoCaptureFrame) {
        CensusRequestCapture("auto");
    }
    return g_frame;
}

void CensusRequestCapture(const char *reason)
{
    if (g_capturing) return;
    g_captureCount++;
    _snprintf(g_reason, sizeof(g_reason), "%s #%d", reason ? reason : "manual",
              g_captureCount);
    g_reason[sizeof(g_reason) - 1] = 0;
    g_framesLeft = g_cfg.censusFrames;
    g_capturing  = 1;
    Logf("census: capture #%d requested (%s), %d frames from frame %u",
         g_captureCount, g_reason, g_cfg.censusFrames, g_frame);
}

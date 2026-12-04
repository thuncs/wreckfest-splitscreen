// Per-frame render-pass census.
//
// The question this answers: when ROMU draws one frame, how many times does it
// set up a camera and draw the world? A rear-view mirror, a reflection probe or
// a shadow cascade each show up as a separate render target + viewport with its
// own batch of draw calls. If a second *scene-sized* camera pass already
// exists, splitscreen becomes "retarget an existing pass" instead of "invent a
// whole second view", which is a different and much smaller project.
#pragma once

#include "common.h"
#include <d3d11.h>

void CensusInit(void);

// hot-path recorders
void CensusOnRenderTargets(UINT numViews, ID3D11RenderTargetView *const *rtvs,
                           ID3D11DepthStencilView *dsv);
void CensusOnViewports(UINT numViewports, const D3D11_VIEWPORT *vps);
void CensusOnDraw(int indexed, int instanced, UINT vertexOrIndexCount);

// called from the Present hook; returns the new frame number
UINT CensusOnPresent(void);

void CensusRequestCapture(const char *reason);

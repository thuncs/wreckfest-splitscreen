#pragma once
#include "common.h"
#include <d3d11.h>

typedef HRESULT (WINAPI *PFN_D3D11CreateDeviceAndSwapChain)(
    IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
    const D3D_FEATURE_LEVEL *, UINT, UINT,
    const DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **,
    ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);

// Creates a throwaway device + swapchain, reads the COM vtables (which are
// shared by every object of the same class, including the ones the game makes
// later) and patches the handful of entries the census needs.
// Safe to call more than once; only the first call does work.
void HooksInstall(PFN_D3D11CreateDeviceAndSwapChain realCreate);

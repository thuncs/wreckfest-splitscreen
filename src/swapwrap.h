#pragma once
#include "common.h"
#include <dxgi.h>

// Returns an object the game can use exactly like `real`. Takes over the
// caller's reference to `real`.
IDXGISwapChain *WrapSwapChain(IDXGISwapChain *real);

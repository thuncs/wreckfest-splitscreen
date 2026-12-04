// Engine-side hooks for Wreckfest_x64.exe, Steam build 16986367
// (TimeDateStamp 0x6509731D). Every address in engine.cpp is specific to that
// build; EngineInit refuses to hook anything else.
//
// The camera addresses build on the MIT-licensed wreckfest-headtracking
// project (https://github.com/itsloopyo/wreckfest-headtracking), which
// documented ViewManager::Update and the BCORE::Camera layout for this build.
#pragma once
#include "common.h"

// Called once, on the game's thread, the first time the game creates its
// Direct3D device. Safe to call repeatedly.
void EngineInit(void);

// 1 while two camera views are being produced on alternating frames.
int EngineSplitActive(void);

// Call once per real Present, on the presenting thread. Returns which player
// (0 or 1) the picture now in the backbuffer belongs to.
int EnginePresentLabel(void);

// 0 = scale each player's whole frame into their half, 1 = copy the middle band.
int EngineViewMode(void);

// Backbuffer size, published by the swapchain wrapper.
extern volatile LONG g_bbWidth, g_bbHeight;

// Time spent composing the split picture, accumulated by the swapchain wrapper.
struct Timer_C { LONGLONG ticks; LONG calls; };
extern Timer_C g_tCompose;

// Bumped by the swapchain wrapper on every Present, for the rate log.
extern volatile LONG g_presentCount;

// 1 = while the screen is split, show both players' new frames together:
// the first frame of each pair is kept back and the pair goes to the screen in
// one Present.
int EnginePairFrames(void);

// The marker over the other player's car for the half with this label.
// x, y: where it points, in that player's whole frame, -1..1 with y up.
// size: its height as a fraction of the frame's height. Returns 0 for none.
int EngineMarker(int half, float *x, float *y, float *size, unsigned *rgb);

// Time spent inside the real Present, and frames kept back for their pair.
extern Timer_C g_tPresent;
extern volatile LONG g_heldPresents;

// Wreckfest Splitscreen - shared declarations
// A d3d11.dll proxy that hooks the game to draw a second player's view.
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

// ---- logging -------------------------------------------------------------
void LogInit(HMODULE self);
void LogShutdown(void);
void Logf(const char *fmt, ...);

// Directory our DLL sits in, with a trailing backslash. Valid after LogInit.
const char *ModDir(void);

// ---- config (wfss.ini, next to the DLL) ---------------------------------
struct Config {
    int  enabled;                 // 0 = load, forward D3D, hook nothing
    int  censusFrames;            // consecutive frames recorded per capture
    int  censusHotkey;            // virtual-key code that triggers a capture
    int  autoCaptureFrame;        // frame number to auto-capture at (0 = off)
    int  logEveryPresent;         // 1 = one log line per frame (noisy)
    int  viewportMinDraws;        // ignore passes with fewer draws in summary
    int  d3dHooks;                // 1 = also patch Direct3D vtables (census). Off by default:
                                  //     the Present patch recurses with the Steam overlay.
    int  engineHooks;             // 1 = install camera hooks in the game exe
    int  split;                   // 0 off, 1 = split when two controllers are connected, 2 = always
    int  p2Car;                   // which car player 2's view follows (0 = first car)
    int  viewMode;                // 0 full width, 1 cropped band, 2 true proportions with black borders
    int  swapHalves;              // 1 = player 1 on the bottom half
    int  p2Hud;                   // 0 off, 1 on, 2 on with frame parity swapped
    int  hudHooks;                // 0 = do not install the HUD hooks at all
    int  p2WinCounts;             // 1 = a race player 2 finishes ahead of player 1 is credited with player 2's place
    int  p2RevDial;               // 1 = the rev counter dial is fitted to each player's own car
    int  p2Damage;                // 1 = damage diagram, part states and part popups per player
    int  p2Event;                 // 1 = the event runs until both players are wrecked or home, not just player 1
    int  p2FinishWait;            // seconds player 2 gets to reach the line after player 1 has crossed it
    int  p2Notify;                // 1 = score popups and other notifications per player
    int  mapMark;                 // 1 = the other player's car stands out on each player's minimap
    int  mapColor;                // its colour, 0xRRGGBB
    int  mapScale;                // its size, percent of a normal car's dot
    int  p2Paint;                 // 1 = player 2's copy of player 1's car wears the same paint job in the opposite colours
    int  p2EqualCar;              // 0 off, 1 = no AI handicaps on player 2's car, 2 = also built as a copy of player 1's
    int  p2Sound;                 // 1 = player 2's car gets the player's engine and surface sounds
    int  p2Listener;              // 1 = a second listener on player 2's camera
    int  p2Buttons;               // 1 = reset and camera buttons act for the player who pressed them
    int  p2Rumble;                // 1 = player 2's controller rumbles for player 2's car
    int  p2Gauges;                // 1 = show the speedometer/rev counter/gear on player 2's HUD
    int  fixSource;               // 1 = repair the camera interpolation source after each tick
    int  camPerPlayer;            // 1 = each player's camera reads that player's own device
    int  p2Drives;                // 1 = player 2's input device drives that car
    int  p2Device;                // 0 auto, 1 keyboard, 2 first pad, 3 second pad
    int  pairFrames;              // 1 = both halves change together, one Present per pair of frames
    int  marker;                  // 1 = a marker floats over the other player's car in each half
    int  markerColor;             // its colour 0xRRGGBB, -1 = the minimap colour
    int  markerSize;              // percent
    int  markerFov;               // how the camera's field-of-view number is read: 0 work it out, 1 whole angle, 2 half angle
    int  wrongWay;                // 1 = let the wrong-way sign run its fade with the screen split
    char p2Name[32];              // name shown for player 2's car; empty = the game's own
    int  p2Color;                 // 0xRRGGBB for player 2's copy, -1 = the opposite of player 1's
    int  padGrace;                // seconds the split is held when a controller drops out
    int  p2Pause;                 // 1 = Start on player 2's controller pauses if the game does not do it itself
};
extern Config g_cfg;
void ConfigLoad(void);
void ConfigSaveInt(const char *key, int value);

# Wreckfest Splitscreen

Local two-player splitscreen for **Wreckfest** (2018) on PC. Player 1 gets the
top half of the screen and player 2 the bottom half, each with their own car,
camera, HUD, minimap and controller. One copy of the game, one PC, one screen.

The game never shipped splitscreen, so this is not a hidden option switched
back on. The mod makes the engine draw the two players' views on alternate
frames and puts the two latest pictures on screen together.

> **Early version (0.1.0).** It has been played on one PC with one build of the
> game. It works well there, but nobody else has run it yet. Expect rough
> edges, and please [tell us how it went](#feedback).

> **Heads-up: player 2's HUD can glitch.** In some sessions player 2's HUD
> (bottom half) has jittered, animated at the wrong speed or shown the wrong
> race position. A fix for the worst of it is in this version but has not been
> confirmed. If you see it, [the workarounds are here](#player-2s-hud-glitches)
> and a report would help a lot.

## What you need

- **Wreckfest (2018) on Steam, build 16986367, 64-bit** (`Wreckfest_x64.exe`).
  This was the current Steam build in November 2026. The mod patches the game
  at fixed addresses, so it only acts on this exact build. On anything else
  (an older or newer build, or a copy from another store) it loads, changes
  nothing, and says so in `wfss.log`. Not for Wreckfest 2.
- **Two controllers** that Windows sees as Xbox (XInput) pads. One controller
  plus the keyboard also works, see `Split=2` below.
- A PC with headroom. The game draws a full picture for each player, so each
  player gets roughly half the frame rate you get on your own.

## Install

1. Close the game.
2. Download the zip from the [Releases page](https://github.com/thuncs/wreckfest-splitscreen/releases).
3. Copy `d3d11.dll` and `wfss.ini` into the game folder, next to
   `Wreckfest_x64.exe` (in Steam: right-click Wreckfest, Manage, Browse local
   files).
4. Start the game from Steam as usual.

To check it loaded, open `wfss.log` in the game folder after starting the
game. If it says "this is not the Wreckfest build the mod knows", your game is
a different build and the mod will not do anything.

**To switch it off:** set `Enabled=0` in `wfss.ini`.
**To remove it:** delete `d3d11.dll` (and `wfss.ini`, `wfss.log`). The mod
changes none of the game's files. Your career save is only affected in the
way described under `Player2WinCounts` below.

Anything else that puts its own `d3d11.dll` in the game folder cannot be used
at the same time.

## Playing

1. Connect both controllers before you start an event.
2. Use the menus with player 1's controller. Menus are player 1 only.
3. Start any event **with at least one AI opponent**. Player 2 takes over one
   of the AI cars, so an event with no opponents has no car for them.
4. The screen splits when the event starts. With the default settings player 2
   drives a copy of player 1's car in the opposite colour.

| Key | Does |
|-----|------|
| F5 | Switch between full width (stretched) and true proportions with black borders. The choice is saved. |
| F6 | Swap which controller is player 1 and which is player 2. |
| F8 | Split on / off. |
| F9 | Move player 2 to the next car. |

The keys only act while the game window is in front. Start on player 2's
controller pauses the game.

Play offline. The mod is made for single-player events and has never been
tried in online multiplayer; do not use it there.

## What works

- Own camera, HUD, speedometer, rev counter, damage display, minimap and
  notifications for each player.
- The screen splits only while two controllers are connected, and stays split
  through a short controller dropout.
- Reset, camera buttons and rumble act for the player who owns the controller.
- Player 2's car performs like player 1's (same car, parts and assists).
- Derbies and last-man-standing events run until both players are out; races
  give the second player time to finish.
- If player 2 finishes ahead of player 1, the account is credited with
  player 2's place (`Player2WinCounts=0` turns that off).
- The other player's car stands out on each minimap.

## Known problems

### Player 2's HUD glitches

This is the one to watch for. What has been seen:

- Player 2's HUD jittering or its animations running slow. This was traced to
  the game's vertical sync being on while the mod showed both halves together.
  This version no longer does that with vertical sync on, but the fix has not
  been confirmed in play.
- The race position readout showing the same number for both players in the
  middle of a race. The final results are correct. Cause not yet found.
- Player 2's entry in the position list may show the AI driver's name instead
  of "Player 2".

Things to try, one at a time, in `wfss.ini`:

1. `PairFrames=0` - the two halves are updated one after the other instead of
   together.
2. Switch the game's vertical sync to the other setting (on to off, or off to
   on).
3. `Player2Hud=0` - both halves show player 1's HUD. Player 2 loses their own
   readouts but nothing glitches.

Whatever you find, including "it never glitched for me", please report it with
your `wfss.log`. That is exactly the information needed to fix this properly.

### Other limits

- In full-width view the HUD is stretched sideways. F5 gives true proportions
  with borders instead.
- Player 2 cannot pick their own car or paint in the menus. They get a copy of
  player 1's car (`Player2Color` sets its colour), or with `Player2EqualCar=1`
  whatever car the event gave that opponent.
- Player 2's engine sound is the opponent-car version, not the full player
  engine sound.
- The results screen is one screen shown in both halves.
- Tournament events still end when player 1 is done.
- On "Extreme" damage the game hides the health display. That is the game's
  own behaviour, not the mod.
- Reflections on the cars are built from both players' positions.
- If the game crashes while loading an event, try `Player2EqualCar=1`.

## Feedback

Feedback is the point of releasing this early. Please
[open an issue](https://github.com/thuncs/wreckfest-splitscreen/issues) for anything at all:

- it worked, on what hardware and at what frame rate
- it did not load, or did nothing
- a glitch, a crash, something on the wrong half of the screen
- an idea for what would make it better

For problems, attach `wfss.log` from the game folder, taken right after the
session where it happened (the file starts again each time the game starts),
and say whether vertical sync was on, what kind of event it was and which
player was affected. For crashes, also mention what was happening on screen.

## Settings

Every setting lives in `wfss.ini` and is explained there. The ones most people
will want:

| Setting | Default | Meaning |
|---------|---------|---------|
| `Split` | 1 | 0 never split, 1 only with two controllers, 2 always (with one controller, player 2 uses the keyboard) |
| `ViewMode` | 0 | 0 full width, 2 true proportions with borders (F5) |
| `SwapHalves` | 0 | 1 puts player 1 on the bottom |
| `Player2EqualCar` | 2 | 2 player 2 drives a copy of player 1's car, 1 the event's own car with equal treatment, 0 off |
| `Player2Color` | -1 | colour of player 2's copy (0xRRGGBB), -1 the opposite of player 1's |
| `Player2Name` | Player 2 | name for player 2 in lists and results |
| `Player2Hud` | 1 | 0 both halves show player 1's HUD |
| `PairFrames` | 1 | 1 both halves change together when vertical sync is off |
| `Player2FinishWait` | 60 | seconds the second player gets to finish a race |

## How it works

- `d3d11.dll` is a proxy. It forwards everything to the real Direct3D and
  wraps the swap chain so it sees every finished frame.
- Hooks in the game (via MinHook) give player 2 a second car camera. Frames
  alternate between the players; each finished frame is filed under its player
  and both are drawn to the screen at present time.
- Player 2 gets a second player control bound to an AI car's slot, in place of
  the AI, reading only player 2's device.
- The HUD scripts ask the engine which car is the local player's. On player
  2's frames the answer is player 2's car, and everything the HUD remembers
  between frames is kept in one copy per player.
- The car in player 2's slot is created from player 1's car parameters and
  built as a player's car.

`docs/ENGINE_NOTES.md` has the addresses and the reasoning, as working notes.
It is the place to start if you want to port the mod to another build of the
game.

## Building

You need mingw-w64 (on Linux, or MSYS2 on Windows):

```
bash build.sh
```

This produces `build/d3d11.dll`. MinHook is included in `extern/minhook`.
Building with Visual Studio has not been tried.

## Credits and licence

- MIT licence, see `LICENSE`.
- [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu (BSD
  2-clause), see `THIRD-PARTY-LICENSES.txt`.
- Camera offsets for this build were first published by the
  [wreckfest-headtracking](https://github.com/itsloopyo/wreckfest-headtracking)
  project (MIT).
- Inspired by the splitscreen mods published by TheSplitScreenGuy.

This is an unofficial fan project. It is not made, endorsed or supported by
Bugbear Entertainment or THQ Nordic, and contains none of the game's files.
Use it at your own risk.

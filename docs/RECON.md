# Reading the census, and what each result means

## The four problems, ranked by risk

Splitscreen in a racing game splits into four independent problems. Worth being
explicit about them, because they are *not* equally hard here and the order
matters:

| # | Problem | Risk | Why |
|---|---------|------|-----|
| 1 | Render a second camera view | **High** | Unknown until measured. This is what stage 1 is for. |
| 2 | Give player 2 a car to drive | **Low** | Wreckfest already simulates up to 24 cars with full physics. P2 does not need a car created from nothing — they need to take the wheel of one that already exists. This is the big advantage over a Just Cause 2-style mod, where P2's character had to be conjured into the world. |
| 3 | Duplicate the HUD | Medium | Speedo, position, damage, lap counter — each needs a second instance with a second anchor. Tedious, not risky. |
| 4 | Menus, car select, race setup | Low | Fiddly plumbing. Known quantity. |

Problem 1 gates everything, so it goes first. If it turns out to be
unaffordable, nothing downstream is worth starting.

## Running a capture

Press F10 **during a race**. Menus are nearly all post-processing and tell us
almost nothing. Three frames get recorded per press; press it again for another
capture.

The most valuable single capture is **cockpit view in a car with a working
rear-view mirror**. If ROMU renders that mirror live, the census will show it,
and that changes the whole design.

Worth capturing separately:

1. Mid-race, chase cam, heavy traffic.
2. Cockpit view, mirror visible.
3. Menu or pause screen — as a baseline of "no world rendering".

## Reading a frame

Each line is one pass: a render target plus viewport that received draws.

```
pass  12  rtv=0x1f2a... dsv=0x1f30...  vp=0,0 2560x1440 (n=1)  draws=486 (idx 480, inst 6)  geom=1842000
```

Classify passes by shape:

- **Main scene pass** — viewport matches the backbuffer, colour RTV non-null,
  hundreds of draws, large geometry total. There will be exactly one of these
  if the game renders one camera.
- **Shadow cascade** — square power-of-two viewport (1024², 2048², 4096²),
  `rtv=0x0` with a depth target only, many draws. These are depth-only, so they
  cannot be repurposed as a second view. They are still informative: they prove
  the engine re-renders world geometry with a *different view matrix* several
  times per frame, which means the view transform is a parameter, not a baked-in
  global. That is good news for problem 1 regardless of anything else.
- **Mirror or reflection** — modest non-square viewport (512×128, 256×256),
  colour RTV non-null, tens to hundreds of draws. **This is the prize.** A pass
  like this is a second scene camera that already exists.
- **Post-processing** — full viewport, 1–5 draws each, usually a long run of
  them near the end of the frame. Ignorable.

The summary line at the end of each frame counts the scene-sized and
smaller-view passes for you, but check the per-pass lines yourself — the
heuristic is crude and will miscount an unusual case.

## The decision tree

**Outcome A — a second colour pass with real world geometry exists** (mirror or
reflection probe).

Best case. The engine takes a camera as input and will render the world to
whatever target we hand it. Plan becomes: find the constant buffer that feeds
that pass its view-projection matrix, drive it from a second camera we control,
render it at half-screen resolution, and composite. The cost is roughly one
extra scene render per frame, which may well hold 60fps at reduced settings.

**Outcome B — exactly one colour scene pass, plus shadow cascades.**

The expected case. No existing second view, but the shadow passes prove the view
matrix is parameterised. Plan becomes the Just Cause 2 shape: hook the frame
loop, run the scene pass twice per frame with two different camera matrices and
two viewport rectangles. Likely needs the alternate-frame trick — each half
drawn every other frame, so each player sees ~30fps from a 60fps game — because
24 cars with soft-body damage is already the heaviest thing on the CPU.

**Outcome C — one colour scene pass and no shadow passes at all.**

Means the recon is incomplete rather than that the engine is simple; Wreckfest
plainly has dynamic shadows. Re-capture mid-race with shadows turned up, and if
it stays that way the hooks are missing part of the pipeline — see below.

## If something goes wrong

**Game crashes on launch.** Set `Enabled=0` in `wfss.ini`. If it still crashes,
the proxy itself is at fault, not the hooks — the likely cause is a DXVK or
ReShade `d3d11.dll` that got overwritten. If `Enabled=0` runs fine, the hooks
are at fault; send me `wfss.log` and I will narrow it down.

**No `wfss.log` at all.** The DLL never loaded. Either it is next to the wrong
exe (it must sit beside `Wreckfest_x64.exe`), or you launched the 32-bit
`Wreckfest.exe`, or Steam is launching from a different install folder than the
one you browsed to.

**Log says `patched 0/7` or `probe device creation failed`.** Our throwaway
device could not be created. Usually a driver refusing a second device while the
game holds one, which means we need to hook the game's own device instead of
probing for the vtables. Fixable — just a different approach.

**Census file exists but every frame shows `passes=0 draws=0`.** The most
informative failure. It means ROMU does its rendering on a *deferred* or
otherwise separate device context, whose vtable is a different object from the
immediate context we patched. The fix is to hook
`ID3D11Device::CreateDeferredContext` and patch each context as it is handed
out. Tell me if you see this and I will add it.

**Massive frame drop during capture.** Expected — each captured frame writes
several hundred lines to disk synchronously. It only lasts for the frames being
captured. Lower `CensusFrames` to 1 if it is bad enough to crash.

**The game runs fine but F10 does nothing.** F10 may be bound in-game. Set
`CensusHotkey=0x7B` for F12, or set `AutoCaptureFrame=6000` to fire
automatically about 100 seconds in with no keypress at all — useful on a Deck.

## What I need back

`wfss.log` and `wfss_census.txt`, plus a sentence on what was happening on
screen during each capture — chase cam or cockpit, how many cars around, and
whether a mirror was visible. The screen context is what makes the numbers
mean something.

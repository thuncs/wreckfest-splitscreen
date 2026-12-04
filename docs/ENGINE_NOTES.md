# Wreckfest_x64.exe — static analysis notes

Build analysed: the Steam `Wreckfest_x64.exe`, 23,306,752 bytes, image base
0x140000000. All addresses below are RVAs (add the image base, or the module's
load address at runtime). The exe is not packed and keeps MSVC RTTI.

These are working notes, kept in the order the work was done. The first
sections are read from disassembly alone; later, dated sections record what
was tried in the game and correct earlier guesses where they were wrong.

## No splitscreen or mirror code

No string or class mentions splitscreen, a mirror or a second viewport. There is
no dormant feature to re-enable; the second view has to be built.

## Game logic talks to the engine through one function table

Game flow (`game\machine\src\*.cpp`, loaded as `data/machine/*.mchc`) is compiled
into the exe but calls the engine only through a table of function pointers.

- Pointer to the table: global at `0x19d95a8` (4,628 references).
- Table is filled by the function at `0x433a80`: 916 slots, offsets 0x0-0x1dd0.
- Slot map extracted to `re/api.pkl` (offset -> function RVA).

Slots identified so far:

| Slot | Function | What it does |
|------|----------|--------------|
| 0x7f8 | 0x2c42a0 | Returns the local player's car index |
| 0x868 | 0x2c1950 | `(carIndex, bool)` sets or clears the AI-autopilot flag |
| 0x6f0 | 0x2c1a20 | Returns the car count |
| 0x9e8 | 0x276ef0 | Debug "Swap/Teleport Player to position N" |
| 0xe30 | 0x2cdb30 | Sets the time multiplier |
| 0x240 | 0x432520 | Debug print |

## Cars and participants

- Car count: dword at `0x183c2c4`.
- Car pointer array: `0x183c2c8` (per-car flags at +0x864).
- Participant table: pointer at `0x18562c8`, entries 0x110 bytes, flags at
  +0x20. Bit 0x40 = driven by AI.
- Local player index: `**0x18565b0`.

The developer key handler at `0x4b6c50` (gameflow.cpp) toggles bit 0x40 on the
local player's car ("Local Player Car Autopilot"). So AI-versus-human control of
a car is a per-participant flag, not a different kind of car.

## Controllers

- `XInputGetState` has one caller, at `0x2b1a81` inside `0x2b18f0`, and it runs
  in a loop over pad index 0-3. The game already reads all four pads every tick;
  results are stored from `this+0x1b60`.
- Classes: `BCORE::InputManager` (vtable 0xfc4c20), `BCORE::XInputController`
  (vtable 0xfc5b50, 86 virtuals), `BCORE::InputController`, `BCORE::GameController`.

Open question: where pad state becomes steering and throttle for the local
player's car, and whether that path takes a pad index.

## Cameras

- `BGAME::IngameCamera` (vtable 0xfd97e8), `IngameCarCamera` (0xfd9908,
  constructed at 0x33e4e0), `IngameFreeCamera`, `IngameTrackSideCamera`,
  `IngameAnimatedCamera`; engine-side `BCORE::Camera` (0x11758d0).
- The replay system can already point a chase, cockpit, hood or bumper camera
  at any car (`TC_REPLAY_CAMERA_MODE_*`, "SELECT CAMERA").

Open question: where the active camera's matrices are handed to the renderer
(`BENGINE::RendererSystem`), and whether that hand-off can be done twice a frame.

## Graphics device

- `D3D11CreateDeviceAndSwapChain` called once, at `0x3a084a`.
- `D3D11CreateDevice` called once, at `0x3b5e7f` (adapter enumeration).

## Confirmed at runtime (14 Nov 2026 test session)

- `ViewManager::Tick` (`0x2E7DD0`) runs once per simulation tick, about 62 per
  second, on the main thread. `ViewManager::Update` (`0x2E7FB0`) runs once per
  rendered frame.
- Writing a different car pointer into `IngameCarCamera+0x60` makes the game's
  own chase camera follow that car. The pointer is an entry of the car array.
- Running `Tick` a second time with a cloned `IngameCarCamera` and a second set
  of camera contents gives an independent second view.
- A second `PlayerControl` bound to an AI car's slot, run in place of that
  car's `BaseController::Apply`, lets a second controller drive it.
- Patching `IDXGISwapChain::Present` in the vtable recurses with the Steam
  overlay and overflows the stack. Wrapping the swapchain object does not.

## View manager

`ViewManager*` at `0x14FE040`.

| Offset | Meaning |
|--------|---------|
| +0x30 | Active camera controller |
| +0x38 | The `IngameCarCamera` instance (0x270 bytes) |
| +0x68 | Render camera (`BCORE::Camera`, 0x2B0 bytes) |
| +0x70 / +0x78 | Simulation camera, current and previous |
| +0x80 / +0x88 | Interpolation target and source |

`Tick` copies the controller's transform into the sim camera and sets near
(+0x70), far (+0x74) and field of view (+0x78). `Update` interpolates source to
target into the render camera. Last interpolation time: double at `0x1898AD8`.

## Per-car control

Driver loop inside `0x2CEC80`, 24 slots:

- `0x183C2C8[i]` car, `0x183C808[i]` `BGAME::BaseController` (0x38 bytes, car
  index at +8), `0x183C8C8[i]` `PlayerControl` (0xD0 bytes, local player only).
- Local player's slot: `PlayerControl::Update` (`0x338F70`) gathers input from
  every connected device, then calls its own BaseController's `Apply`.
- Every other slot: `BaseController::Apply` (`0x34D460`, vfunc 2) with whatever
  the AI wrote into it.
- `PlayerControl` constructor `0x338220`; it allocates its own BaseController
  at +8.

## Input manager

`BCORE::InputManager*` at `0x14FDB20`: device count at +0xC, active device
index at +0x20, device pointers at +0x30 (12 slots). Per device: type at +0x14
(2 keyboard, 5 XInput pad), connected flag at +0x13C. `GetController(mgr, i)` is
`0x2AED00`.

## Script modules

UI and game flow are script modules compiled into the exe, registered by name
(`data/machine/*.mchc`). Each has one entry function that receives the engine
API table in rcx and stores it in a module-private global.

| Module | Entry | API global |
|--------|-------|------------|
| hud | 0x881960 | 0x19FADF8 |
| damage | 0x9436E0 | 0x1A33298 |
| racestats | 0xA20EA0 | 0x1A34F88 |
| gameflow | 0x62A160 | 0x19D95A8 |
| results | 0xA17DA0 | - |
| replay | 0x91FE30 | - |

The hud module calls API slot 0x7F8 (`GetLocalPlayerCarIndex`, `0x2C42A0`) in
20 places and the damage module in 3. Not yet confirmed at runtime: that
answering it with another car's index switches what those HUDs display, and
whether the HUD scripts run before or after `ViewManager::Update` in a frame.

## Still unknown

- Which `BCORE::Camera` field holds the aspect ratio (searched for at runtime
  by matching the backbuffer's width/height; candidates +0x7C to +0xA0).
- How the AI decides to reset a stuck car, which can still move player 2's car.

## Frame order, and what may be touched when

Main loop body `0x29A7D0` -> `0x29F8F0`:

1. `0x29FB70` runs the simulation ticks (`0x2A21B0` per tick; its tail calls
   `ViewManager::Tick`).
2. `0x2A1FB0` is the per-frame update: script phases (`0x2CFBA0` with 8, 0xE,
   0xC, 0x10), then `ViewManager::Update`, then phase 0xF.
3. The scene is drawn by `0x2EF000` -> `0x2EE3F0`, which reads the render
   camera through `vm+0x68` when it runs, and `vm+0x30`/`vm+0x38`/`vm+0x24`
   for the camera type.

`Tick` reads and writes only `vm+0x70/+0x78/+0x80/+0x88`. `Update` is the only
code that writes the render camera (`vm+0x68`) and the only code that uses the
interpolation clock at `0x1898AD8`.

**Rule learned the hard way:** never change the render camera from a tick.
The frame that was started by the last `Update` can still be drawing while the
next tick runs. Swapping the render camera's contents inside a tick, even for
microseconds, produced frames drawn with the other player's camera but culled
for this player's (ground and objects missing, flat dark colour in their
place). Seen in a recording about once every eight seconds. The mod now swaps
cameras 1-4 around each player's tick and camera 0 plus the clock only in
`Update`.

`ViewManager::Update` in detail: when the render time is before the start of
the last tick it chases incrementally (case A); otherwise it interpolates
source (`+0x88`) to target (`+0x80`) into the render camera and then copies
target into source (case B).

## Things in the renderer that are tied to one view

- `0x3F5290` renders the reflection cube map, one face or a few per frame,
  centred on the render camera (or on the camera's target car when the camera
  type from `0x33FDF0` is 2, or the view manager mode at `vm+0x24` is 2 or 6).
  With alternating cameras the faces come from alternating positions.
- `0x2EE681` asks for the local player's car (`0x2C42A0`) for a one-off car
  effect.
- The only Direct3D occlusion queries are a 4-entry ring for a small quad
  (`0x4195F0`, lens flare style) and one more in `0x40A4B0`. There is no
  query-based object culling.

## More about the HUD script

- The hud module is a message-driven state machine. Message `0xFA1712B9` with
  the car index at `[msg+0x98]` is "show the HUD for this car": it stores the
  car in `0x19FBA78`, and when the car changed it rebuilds the HUD
  (`0x881650`) and sets up the rev counter for the car's rev range
  (`0x871CA0` -> `0x8784E0`, textures `wf_hud_background_tachometer_%d_rpm`).
- `0x85F980` updates speed, revs and gear every frame for the car in
  `0x19FBA78`. It first calls API slot `0xA80` (`0x2C4760`), which returns the
  int at `car+0xE8`, and sets the opacity of the gauge group (widget
  `0x245F4163`) to 0 when that is non-zero. Player 2's car is an AI
  participant, so its gauges were invisible. The mod writes 0 there for the
  length of player 2's HUD pass.
- API slots seen in the hud module: `0x768` car index valid (< 24); `0x800` /
  `0x808` gear (car+0xB90 gearbox); `0xA38` speed (length of car+0x7E0..);
  `0xA30` revs (car+0xB44); `0xA18`/`0xA20`/`0xA28` rev range (car+0xB00);
  `0x930` / `0x820` / `0x948` participant flag bits 1, 0 and 2.

## Player 2 and the AI

`BaseController::SetGear` (`0x34D3B0`) acts on the car's gearbox at once
(`0x2F4780(car+0xB90, gear, how)`). The AI calls it for its car about once a
tick (`0xE22716`, `0xE22B1E`), which is what forced player 2's car into
reverse after a crash. The mod drops those calls for the car player 2 drives.
`PlayerControl`'s own automatic gearbox is at `0x339A10` (reverse-mode flag at
`pc+0xA8`, automatic or manual chosen by `pc+0x44`/`+0x48`). The car camera
update `0x341A40` reads the look buttons (0x12, 0x13, 0x15, 0x16) from every
connected device.

## Controller rumble

- `PlayerControl::UpdateRumble(pc, frame)` is `0x339EA0`. It takes the device
  from `pc+0xB8` (the device `PlayerControl::Update` last took input from) and
  the car from the PlayerControl's BaseController, and calls the rumble
  routine `0x3885B0(car, device, ratio, frame[0])`.
- It is called once per rendered frame from phase 6 of `0x2CF9F0(phase, frame)`
  (called by `0x2A1EC0`), in a loop over the 24 car slots that only passes the
  local player's slot, with `car+0xE8 == 0` and the autopilot flag clear.
- The rumble routine uses only the car and the device. On the device it wants
  `+0x130` (has rumble) non-zero, `+0x138` and `+0x13C` equal to 1 and
  `vfunc 0x168` (returns `+0x184`, the strength setting) above zero. It sets
  levels through `vfunc 0x1B8`, timed kicks through `vfunc 0x1B0`, and sends
  them with `vfunc 0x230` (`0x2BA720`), which needs `+0x1898` non-zero and ends
  in `0x2BB470` -> `XInputSetState`. `vfunc 0x10` (`0x2BAF60`) switches the
  pad's vibration off.
- The mod hooks `0x2CF9F0` and, after phase 6, calls `UpdateRumble` for player
  2's PlayerControl with player 2's pad in `pc+0xB8`.

## Change-view button

- Handled by the game-flow script, not by the camera: when input action 0x10
  is "just pressed" in the script's input table (all devices merged) it calls
  API slot `0xC60` (`0x442260`) -> `0x2E7CC0` -> `IngameCarCamera::NextCamera`
  (`0x3403E0`) on `vm+0x38`. `0x340890` is `SetCamera(index)`; API slot `0xC68`
  (`0x43B8A0`) sets an index directly and is used at race start with the saved
  setting (`save/settings.sets` +0x71).
- A device's `vfunc 0x38` returns whether an action is down on that device
  (XInput: byte at `+0x1824 + action`). Default pad bindings are set up in
  `0x2BB000`; action 0x10 is Y.
- Camera definitions have a type at `+0x158`; type 2 is the look-back camera
  (`0x340630` switches to it and back).
- The mod hooks `0x442260`: if action 0x10 is down on player 2's device and on
  no other, it calls `NextCamera` on player 2's camera instead.

## Buttons the game-flow script handles (not PlayerControl)

The race state of the gameflow script (`0x62A160`, input table at
`[rbp+0x2868]`, entry = action number, byte +4 == 2 means just pressed, 3
released) handles these itself, always for `GetLocalPlayerCarIndex()` or the
one view manager:

| Action | Default pad | What the script does |
|--------|-------------|----------------------|
| 0x10 | Y | next car camera view: API `0xC60` (`0x442260`) |
| 0x11 | D-pad up | toggle view manager mode 5 / 0: API `0xD30` (`0x448640`), then `0xC30` (set target car on every camera controller); script flag `0x19D96CD` = car camera active |
| 0x17 | X | reset: `CanReset(local)` (API `0x878`, `0x2C5310`), then message RESET -> `ResetCar(local)` (API `0x7E0`, `0x43BD70` -> `0x2C5890`); released -> CANCEL_RESET |
| 0x18 | Start | pause |
| 0x43 / 0x44 / 0x35 / 0x36 | - | developer keys, gated by API `0x1058` |

Reset details: `CanReset` keeps its cooldown per participant (race time at
participant+0x90, last reset at +0xBC). With an event reset delay
(`event_settings+0x130` > 0) the countdown is one global timestamp at
`0x183BF48` (API `0x8B0` start, `0x8B8` stop, `0x8C0` remaining, `0x8C8`
active), so that countdown is shared by design. `ResetCar` is used for every
car: `BaseController::Reset` (`0x34D320`, the AI's unstuck reset), a scheduled
reset from the driver loop (participant+0xB8 countdown, set by `0x2C1F10`),
and the script API.

Everything else on the pad (steering, throttle, brake, handbrake, gears, look
around) is read by `PlayerControl::Update` or the car camera, per device.

## Engine code that asks for the local player's car

`GetLocalPlayerCarIndex` (`0x2C42A0`) has 70 direct callers outside the
scripts. The ones looked at:

- `0x2CFA82` rumble loop (handled by the mod).
- `0x336230` (phase 4 of `0x2CF9F0`): audio parameters `RTPC_PLAYER_SPEED` and
  `CAMERA_VELOCITY` from the local car and the camera.
- `0xE20405` (AI): uses the local car's position.
- `0x359650` (collision solver, "importance_sorted_ids"): uses the local car.
- `0x2C6820`: `Player_Car_Reset` sound and warp effect for the local car.
- `0x2EE3F0` (renderer): one-off effect for the local car; cube map centre.
- `0x358106`, `0x325BB0`, `0x325DA0`, `0x2C8B08`: game rules, career save.
- `0x2D0A80`: coin collect (player and AI variants).

## Car driver type, reset warp

- `car+0xE8` is the driver type given at car creation (`0x305040`): 0 = local
  player, 1 = AI. It gates the HUD gauges, the rumble loop, the reset sound
  and several AI and driver-loop decisions (12 callers of `0x2C4760`). Car
  creation also sets `car+0xAADE00 |= 1` and `car+0xAACF14 = 1` for the local
  player's index and loads higher-detail assets for it (`0x3081C0`).
- The warp at the end of a reset is `0x2C6820`. It resets and cuts the view
  manager's car camera when the car is that camera's target or the local
  player's, and plays `Player_Car_Reset` when `car+0xE8 == 0`. The mod points
  the view manager at player 2's camera and zeroes the type for the length of
  `ResetCar` when the car is player 2's.

## Results and career (rules script)

- The rules script (`game\machine\src\rules.cpp`) has entry `0x93D5C0`, API
  global `0x19FE4B0`, message struct in r8 with the id at +0.
- Participant flags (`0x18562C8` -> ptr -> table, 0x110 each, +0x20): bit 0
  finished (set through API `0x828`), bit 1 out of the race, bit 6 autopilot.
- At FINISH_RACE the script does `pCarData = Lookup(standings,
  GetLocalPlayerCarIndex())` (`0x924370`, call returns to `0x940254`), then
  `CareerUpdateTargetsOnFinishRace(.., pCarData)` (`0x92A4B0`) and
  `CareerPostRaceScreenUpdate` (`0x927AD0`) with the same entry.
- `0x93F4CD` gives per-car points on finishing ("deferred final pos"), and
  `0x92ABF0` is the per-frame career target update; both also ask for the
  local car and are left alone.
- A debug path exists: message `FINISH_RACE_AT_POS` stores a 1-based place in
  `0x19FE4CC` and `SimulateFinishRace` (`0x938170`) fabricates standings.
- The mod: when player 2's car gets the finished flag before player 1's (and
  player 2 was driving), the three `GetLocalPlayerCarIndex` calls returning to
  `0x940254`, `0x92A4FE` and `0x92AA66` are answered with player 2's car once
  player 1 has finished. Not verified in game: whether series points and
  experience follow the same entry.

## Rev counter dial

`0x871CA0` (no arguments) fits the dial to the car in `0x19FBA78`: it picks
one of six dials by `API 0xA18(car)` (thresholds 5000..9000 rpm), stores the
dial's top in `0x125D3E8` and places the red-line markers. The mod calls it at
the start of a player's HUD pass when the two cars need different dials.

## Sound

- Car setup (`0x2BF060`) gives the local player's slot `BGAME::EngineSounds`
  (0xC0 bytes, ctor `0x334110(mem, car)`) in `0x183C5C8[slot]` and
  `BGAME::SurfaceSounds` (0x90 bytes, ctor `0x332AC0(mem, car)`) in
  `0x183C508[slot]`; every other slot gets `BGAME::EngineSoundsAI` (0x60
  bytes, ctor `0x335A30`) in `0x183C748[slot]`. Allocator `0x273CE0`.
- Phase 4 of `0x2CF9F0` updates per slot: `EngineSounds::Update`
  (`0x3356B0`) if present, else `EngineSoundsAI::Update` (`0x335DF0`); then
  `SurfaceSounds` vfunc +0x20 with the slot's wheel contact data
  (`0x183C688[slot]`, made for every car in `0x2C1A30`; it is dereferenced
  without a null check). Car teardown (`0x2BF620`) frees whatever each of the
  three slots holds.
- These classes work from the car and their own Wwise game object; they do
  not look at PlayerControl, the input manager or the local car index.
- The global audio update (`0x336230`, start of phase 4) sets
  `RTPC_PLAYER_SPEED` from the local car and `RTPC_CAMERA_INDEX`, and moves the
  one listener (game object id 0, "Listener0") to the active camera
  controller's transform through `0xB74D30`. The audio manager
  (`**0x14FE050`) keeps a listener record at `[mgr+0x50]`: position, front,
  velocity. `EngineSounds::Update` reads it for `RTPC_Relative_Speed`.
- The exe exports the Wwise API by mangled name (363 exports), including
  `RegisterGameObj` `0xB9E6F0`, `AddDefaultListener` `0xB983B0`,
  `RemoveDefaultListener` `0xB9EA00`, `SetPosition` `0xBA0FC0`,
  `UnregisterGameObj` `0xBA2960`. `AkTransform` is front, top, position (9
  floats); from a camera object: front +0x30, top +0x20, position +0x40.
- The mod: builds EngineSounds and SurfaceSounds for the car player 2 drives
  and destroys its EngineSoundsAI; registers a second default listener on
  player 2's render camera; and for the update of player 2's EngineSounds
  makes the listener record read as player 2's camera moving with the car.

### Sound, after the first test

- With player 2's car switched to `EngineSounds`, its tyre and collision
  sounds were heard at any distance but its engine was silent. The log showed
  the object was built. Ruled out: sound banks (the audio manager's
  `LoadBank` `0xB744E0` is synchronous and reference-counted per bank name;
  `AudioSource`'s destructor `0xF176F0` unloads only what it loaded), and the
  "started" flag (`+0xBC`, set at the end of init `0x3344B0` unless the
  player sound definition lists no banks). Init posts the engine start event
  (`+0x7C`) only if `GetIsGameObjectActive` (`0xBA3D90`) is false for its game
  object (`+0x10`). Not confirmed, but the likely cause is a one-voice limit
  on the player engine sound inside the sound bank.
- Default now (`Player2Sound=1`): only `SurfaceSounds` is added; the car keeps
  `EngineSoundsAI`. `EngineSoundsAI::Update` (`0x335DF0`) takes its Doppler
  shift from the listener record and `RTPC_AI_Cone` from the view manager's
  active camera (`0x2E7B90` -> `vm+0x30`); for player 2's car both are swapped
  to player 2's camera for the call. `Player2Sound=2` keeps the `EngineSounds`
  experiment and logs the object's started flag, game object and event id.
- Per player sound definitions hang off the engine data: `+0x90` player
  (bank list at `+0xD8`, count `+0xE0`), `+0xB0` opponent (bank list `+0x60`,
  count `+0x68`).

## Resource table, HUD elements and the pause-menu crash

- Resource manager: pointer at `0x127E7F8` (the object itself is static, at
  `0x1A4CC80`). Entries start at mgr+`0x406028`, `0x138` bytes each, 0x20000 of
  them; a handle is the index. Entry: +0 id (equals the handle; -1 when free),
  +0x10 reference count, +0x18 data pointer, +0x20 dependency list, +0x34 name.
- Find by name: `0xE26C10(mgr, name)` returns the handle or -1 (hash lookup, no
  side effects). Script API slot 0x16410 is this; slot 0x16400 returns
  `entry.data` with no check on the handle.
- Bitmaps: slot 0x7628 loads by name (`0xE372A0`), slot 0x7640 releases
  (`0xE37620`). Release unlinks the owner's dependency node, and when the count
  is 0 destroys the object through the type's callback (`0x3CB850` for 'bmap').
  Releasing a handle that was already freed finds no node, sees a count of 0
  and destroys again with a null object: access violation at `0x3CB85F`,
  reading 0x28.
- HUD elements are resources too, named `menu/element/<id as %d>`. The element
  block holds its seven bitmap handles (one per resolution) as
  `{ int *handles; int count; }` at +0x250.
- The HUD is taken down by `0x860920` -> `0x854470` per element: it releases
  the element's bitmaps, empties the arrays and deletes the element (slot
  0x163F8). Inferred, not watched live: this is what the pause menu does to
  the HUD - the 18:15 crash came right after pausing.
- The rev counter set-up (`0x871CA0` -> `0x8784E0` -> `0x871EA0` for elements
  0x756CB624, 0x60A00EAF, 0xE3B478E8, 0x00C70823) checks none of this. Called
  while the HUD is down it looks the element up, gets -1, reads a block that is
  not one and releases whatever seven numbers it finds. Two crash dumps
  (16 Nov) show exactly that: the freed entry was
  `data/menu/textures/wf_hud_*_tachometer_6_rpm_*_raw.bmap`.
- The mod now calls the set-up only while all four elements exist, hold seven
  handles, and every handle is a live entry with a reference (`TachElementsLive`).
- `SimulateFinishRace` (`0x938170`) is only reachable with the debug value at
  `0x19FE4CC` set; it calls slot 0x830 with car id 0xFF for empty places and
  crashes at `0x34D2D2`. The mod never sets that value.

## HUD script: messages, damage display, popups

Entry `0x881960(api, ctx, msg, state)`: `state` 0 is the message chain that
applies in any state; other values are state hashes (`0x5CB25DD`,
`0xC9DA0DF3`). Message id at `msg+0`, parameter at `msg+0x98`.

- `0xFE4250C5` in a non-zero state is the once-a-frame update: `0x8817C0(dt)`
  part popups, `0x876230` gauges, `0x856F70(dt)` damage and health,
  `0x87D2C0(dt)` popup queue timers. `dt` is the time since the last update
  (`0x19FC28C`), whoever's frame it was.
- `0xC088258B` is the draw message; `0x857530` draws the popup queues directly.
- `0x21BB6075` "damage changed for car N": ignored unless N is the HUD's car
  (`0x19FBA78`). Sums the 11 damage sectors of that car (damage_tracker data,
  `0x8524B0`) into four body sectors at `0x125E650` (12 bytes each: sum, count,
  last colour applied) and reads the part states through API slot 0x958
  (`0x2CA2B0` -> `0x34F1B0`, the car's object at car+`0xAADE18`, which every car
  has) into four structs at `0x125E680` (0x18 each: +0 index, +4 state 0-3,
  +8 popup due, +0xC previous state, +0x10 timer, +0x14 popup shown) via
  `0x881720`. Four wheel structs follow at `0x125E6E0` (0x10 each).
  `0x881650` resets all of these.
- `0x856F70` colours the diagram from those statics (only when the colour
  differs from the last one applied), colours the part icons every frame
  (1 yellow, 2 orange, 3 red), keeps the health number (`0x125D3C0` last value,
  `0x125D3C4` last text, `0x125D3C8` popup timer, `0x19FBA6C` change shown), and
  flashes "CRITICAL DAMAGE" (element 0xF0B0F7AE) from participant flag bit 2
  (slot 0x948) - that last one is worked out fresh each frame.
- Popups: five queues at `0x19ECE70`, 0x2C90 bytes each (0x28 header, 20 entries
  of 0x238 starting with a state int, index at +0x2C88, delay at +0x2C8C).
  `0x8532C0(queue, text, colour, ...)` adds one. Queue 3 is used only by
  `0x8817C0`, for part and wheel damage.

Why player 2 saw player 1's damage: the diagram and part states are only
written by the `0x21BB6075` handler, there was one copy, and the message is
dropped when it arrives on the other player's frame.

The mod: one copy per player of `0x125E650`-`0x125E720`, `0x125D3C0`-`0x125D3CC`,
`0x19FBA6C` and queue 3, swapped before each HUD call; the "last applied"
values are made to mismatch after a swap; ten times a second each player's
pass is handed a `0x21BB6075` for their own car; and the timers in those
ranges are advanced by the other player's frame time as well, since `dt` only
covers one frame. Not done: the other four popup queues and other event
messages, which still go to whichever player's frame they arrive on.

## How an AI driver's car differs from the player's

Car creation: script API slot 0x6B8 = `0x2C1A30(CarParams*)`, returns the
slot (params+0 <= 0 means first free of 24). It allocates 0xACA2F0 bytes and
runs the constructor `0x305040(car, params)`. CarParams: +4 vehicle string
(vehicle id and settings name, parsed by `0x304600`), +0x64 "is player" byte
(car+0xE8 and car+0xAACDFC become 0, else 1), +0x68 installed parts list
(-> car+0xAACF00), +0x70 custom paint colours (see "Paint"; an earlier note here called it tuning, wrongly)
(-> car+0xAACF08), +0x80/+0x84 paint and livery item ids, +0x8C assists block
handle (-> car+0xAACEF8, the car releases it), +0x90/+0x94/+0x98 damage modes.

`0x319840(car)` builds the car's configuration (0x1E0 bytes at car+0xAACE00)
through `0x31D600`. It takes the driver type from car+0xAACDFC, which nothing
else reads. For type 1 the ABS, traction control and stability parts are the
`ai.vabs` / `ai.vtcs` / `ai.vean` variants and config+0xF8 (assists) is null;
for type 0 they follow the assists block. `0x31D2A0` turns the engine parts
into a 128-entry torque table at config+0x1B8 (power factor at +0x154).

What the game does to an AI car while it runs:

- `0x2C6670(car, f)` writes car+0xAACF8C, a multiplier on engine torque read
  in the drivetrain (`0x375175`, with a `min` against another limit). Only
  caller: the AI (`0xE1B1AC`), every tick, value `min(scale / x, 1)` where
  `scale` is the AI's performance scaling (matched to the player's performance
  points via participant+0x54) and rubber-banding. Default 1.
- `0x2C4280(car, f)` writes car+0xAACF88, an extra lateral force from tyre
  load applied in `0x30AD50` when non-zero ("grip handicap"). Only caller: the
  AI (`0xE1B72C`). Default 0.
- `0x34F020(damageObj, part)`: effect of part damage; parts 2-5 return 0 when
  car+0xE8 is 1. Used by the steering code (`0x30F3EF`).
- Collision class byte car+0x960, set at the end of the per-tick `0x310F80`:
  5 + fast + 2 if car+0xE8 is 1 + 4 if heavy. The four sub-bodies (+0x11E0,
  +0x2AC0C0, +0x556FA0, +0x801E80) get the class once, in `0x3081C0`.
- The "Player Car ... / AI Car ..." names in the data are these collision
  classes, not tyre models. Tyre dynamics profiles are chosen per surface.

The mod (Player2EqualCar): hooks the two setters (1.0 and 0 for the car
player 2 drives), re-implements `0x34F020` without the AI exit for that car,
moves its collision class to the player's after each tick, and at creation
gives the car in player 2's slot player 1's vehicle string, parts list, tuning
pointer, damage modes and a reference of its own to player 1's assists block
(loaded by name with `0xE372A0`, which only adds a reference when the block is
loaded), with car+0xAACDFC set to 0 for the configuration build.

Not traced: whether anything else keys on car+0xE8 in a way that changes
performance, and what the body flags 0x20/0x40 (local player / other) do.

## Rev counter crash, second round (16 Nov 22:09)

Same crash (`0x3CB85F`, release of a freed bitmap inside `0x871EA0`) with the
"all handles alive" check in place. The dump shows the third element
(0xE3B478E8) releasing `wf_hud_background_tachometer_6_rpm_232x188` after the
first element's releases had destroyed it: both elements named the same
bitmaps, with fewer references than slots naming them. References are counted
per load (`0xE26420` adds an edge and increments, `0xE26480` removes one and
decrements, `0xE37620` destroys at zero), so a set of slots is only safe to
hand to the set-up when each bitmap has at least as many references as slots
naming it. How the count comes to be short is not known. The mod now empties
slots that name something that is no longer a rev counter bitmap, tops up
short reference counts by loading the bitmap by name (type 'bmap'), logs both,
and refuses to re-enter the set-up.

Element creation (`0x879770`) loads its seven bitmaps itself, one reference
per slot; the build passes the 10000 rpm textures as defaults.


## When an event ends (rules script), and two players

- FNV-1a (32 bit, seed 0x811C9DC5, prime 0x1000193) of the name gives every
  message, state and target id: FINISH_RACE 0x917283FA, RULES 0x3F846580, HUD
  0x256778E6, FRAMESYNC 0xFE4250C5, RENDER2D 0xC088258B, INIT 0x54040873,
  DERBY 0x05CB25DD, RACING 0xC9DA0DF3. `/tmp/fnv.py` builds a table from the
  exe's strings; ids of engine messages (BO_MSG_...) are mostly not in it.
- "The human" is the car with driver type 0 (car+0xE8, API slot 0xA80,
  `0x2C4760`). The rules script asks at:
  - `0x93713F` (returns to `0x937145`), in the wreck handler `0x9370D0`
    (message 0xE250E1C5, wreck record via slot 0x4990: attacker, victim). The
    victim's record gets flags |= 0x11 and its controls are blocked (slot
    0x988). In a mode with gamemode+0x80 bit 0 (last man standing) it posts
    0x84B5A05F with the victim; otherwise, if the victim is the human and the
    game is not multiplayer, it posts FINISH_RACE.
  - `0x94283E` (-> `0x942844`), handler of 0x84B5A05F: counts cars with the
    out flag (slot 0x930, bit 1); FINISH_RACE when at most one car is left, or
    when the victim is the human.
  - `0x93E7BC` (-> `0x93E7C2`), a car completed its last lap: finished flag
    (slot 0x828), FINISH_RACE if it is the human; in multiplayer the event
    clock is cut to 60 s (180 s with one setting) instead.
  - `0x92E79C`, once per car in the per-frame function `0x92E330`; at
    `0x92F92A` (-> `0x92F930`) it counts humans and humans with the finished
    flag (slot 0x820, `0x2C22E0`). None left racing -> clock to zero -> the
    function reports "over" and the caller (`0x941E3C`) posts FINISH_RACE.
- The game-flow script (`0x62A160`) goes to POSTRACE_STATE on FINISH_RACE.
- Engine side of a wreck: `0x2C6A40(car)` sets participant flag 2 and blocks
  the car's controller with `0x34D1F0(ctl, 1)`: controller+0x1A = 1, which
  `BaseController::Apply` turns into no throttle and no steering. `0x34D280`
  clears it (respawn `0x2CCFA0`, reset `0x2C4A50`).
- The participant table (`0x18562C8`) is the rules data's car array. One
  record is 0x110 bytes; its type descriptor is at `0x12AA590`, field list at
  `0x14026F0` (0x58 per field, name pointer inside): carId 0, numFrags 4,
  numDeaths 6, numAssists 8, hit counters 0xA-0x12, gameplayFlags 0x20,
  position 0x24, lap 0x25, numResets 0x26, score 0x38, bestLapTime 0x40,
  carName 0x68 (a reference) and playerName 0x80 (a string object) - the only
  two that are not plain data - raceTime 0x90, rival 0x99, respawnTimer 0xB0.
- The mod (Player2Event): hooks `0x2C4760` and `0x2C22E0` and, for calls
  returning to the four addresses above only, answers for the pair of
  players. Not verified in game: what player 1 sees between being wrecked and
  the end of the event, and whether anything else ends the event on player
  1's wreck.

## Notifications (hud script)

- `0x8532C0(queue index, text, colour, value, ...)` and `0x8534D0` add a popup
  to one of five queues (see above). 21 of the 41 call sites are in
  `hud::UpdatePlayerEvents` (`0x87D840`), run from the per-frame update.
- UpdatePlayerEvents compares the record of "my car" with last frame's copy:
  the data block of the resource whose handle is the first int of the script
  context (slot 0xFA70), refreshed with a typed copy (slot 0xFA18,
  `0xE29460`) at `0x880176`. More hits, wrecks, a new lap and so on than in
  the copy -> popup. It also tracks the fastest lap (statics 0x125C934,
  0x19FAE38), the combo tier (0x125D3B4), wrong way (0x125E920...), cars
  announced as out (0x19FBEE8).
- Events that name a car arrive as messages in the state-0 chain and are
  dropped unless the car is the hud's (static 0x19FBA78) or, for four of
  them, GetLocalPlayerCarIndex(): 0x20B85C1D, 0x8146AA68 (attacker, victim,
  amount: fills the per-opponent record at 0x125D3F0 + car * 0xC4, timer at
  +0xB4, damage at +0xB8), 0x98D11622, 0xDA127B64, 0xF90870FE, 0xB6D3C8EF,
  0x6C8A7B46, 0x8FEAE9F8, 0x4EC443F5, 0x2F285BCB, wheel damage 0xEAAEB71F /
  0xEBAEB8B2 / 0xECAEBA45, and the adding-up scores 0xB7457680, 0x080E479B,
  0x5F116AFB, 0x81E14601 (accumulators at 0x19FAD58/68/78 point at queue
  entries).
- `0x872820` (run whenever the hud's car differs from 0x125D3D4) forces the
  position list to be written again; with two players that is every frame and
  is what keeps the list right for each of them. 0x125D3D4 must stay shared.
- The mod (Player2Notifications): the five queues, the accumulators, the
  tracking statics, the per-opponent hit record and the plain-data part of the
  last-frame copy are kept per player; car events are handed to both players'
  HUDs; INIT brings player 2's copy into line. Known gap: the wrong-way sign
  restarts its fade every frame (because 0x125D3D4 alternates) and so never
  shows with the screen split.


## Minimap (hud script)

- Laid out by `0x858D70`, called from the RENDER2D handlers (`0x886915`,
  `0x887712`). Settings come from `data/property/rendering/minimap_settings.mise`
  (type fields: Default Car Color +0x20, Player Car Color +0x24, Wrecked Car
  Color +0x28, Car Scale +0x2C, Player Car Scale +0x30, fades +0x3C/+0x40).
- One HUD element per car slot (ids in `0x125C8D0[24]`, bitmap
  `minimap_icon_player_generic`) and one for the hud's own car (id at
  `0x125C930`, `minimap_icon_player`, rotated). Per car and pass: colour =
  wrecked (flag 2) / player (car == 0x19FBA78) / team colour (table
  `0x104C6B0`, 0xAARRGGBB) / default, alpha byte from the distance fade; set
  with `0x8771F0(api, element, colour)` only when it differs from the
  element's first colour (block+0x108). Position block+0x6C / +0x7C, alpha
  +0x104, scale +0x60 and +0x74 and again in the sprite (resource handle at
  +0x124, data +0xC / +0x10); the scale is written only when the dot comes
  into view or the hud's car changed (static `0x125E720`), which with two
  players is every pass.
- The mod (OtherPlayerOnMap): after each player's RENDER2D, the other player's
  dot gets `OtherPlayerMapColor`, alpha 1 and `OtherPlayerMapScale`.


## Paint

- CarParams +0x70 is a pointer to the car's custom colours (-> car+0xAACF08,
  the car keeps the pointer), +0x80 the paint id (-> car+0xF0), +0x84 the
  livery id (-> car+0xF4). Custom colours (type at `0x12A6010`, 0x34 bytes):
  flags (1 = custom base colour, 2 = custom livery colours), colorBaseHSV,
  colorLivery0/1/2HSV; hue in degrees, saturation 0-1, value clamped to 0-0.9
  (`0x3773D0` turns one into 0xAARRGGBB).
- `0x377590` sets a car's material colours: config+0x78 -> vehicle data;
  +0x2C8 -> a reference whose +0x18 names the paint part (base colour at
  +0x14, more at +0x18..+0x28); +0x2E8 -> the livery (texture, color0-2 at
  +0x10/+0x14/+0x18, a "paint override" reference at +0x20 whose paint replaces
  the part's). The custom block overrides base and livery colours by flag.
- Script API 0xBC8 (`0x2C1ED0(car, colours*)`) stores the pointer and asks for
  a repaint (`0x309E80(car, 2)` sets car+0xAADF34 if it is 0); the paint shop
  uses it for the local car. Participants in the event settings carry
  "custom colors", "paint id" and "livery id"; AI cars are created with ids
  only.
- Outside a race the game's input list keeps one pad connected (the second
  reads connected=0), so "two controllers?" at car creation is asked of XInput.
- The mod (Player2Paint): the copy of player 1's car is created with player
  1's paint and livery ids and a colours block of the mod's own, each colour
  the opposite of player 1's effective one.


## Corrections after the first runs (23 Nov)

- The player's car is not created through `0x2C1A30`. The script calls API
  0x6C0 (`0x2C1CE0` -> `0x2C1D00(params, bool, int, int, int)`), which copies
  the 0xA0 bytes of CarParams to `0x183BF70` and builds the car on a
  "CarCreateBg" thread. The AI cars are created later through `0x2C1A30`,
  with explicit slots. So "player 1's params" have to be captured in
  `0x2C1D00`, and player 1's finished car cannot be assumed to exist when
  player 2's is created.
- For the player CarParams +0x80/+0x84 (paint and livery id) are -1: paint and
  livery come with the parts list (+0x68). AI cars have ids and no list.
- The minimap dots are drawn inside the script's own RENDER2D handler: right
  after `0x858D70` it calls `0x860920`, which passes RENDER2D on to HUD_VIEW
  (`0x35D1D0`, evidently synchronous). A change made after the script's entry
  returns is overwritten by the next layout before it is ever drawn. The mod
  now hooks `0x858D70` and changes the dot when it returns.
- A car's pending work (car+0xAADF34; 2 = apply paint colours again) is carried
  out by its per-frame update `0x30A390` (`0x377590` then `0x309B70`).


## Overhaul of 25 Nov (built, not yet run in the game)

- Frame time. The main loop hands `0x29FEC0` the time; sim time is rounded up
  to the next multiple of the step (`[loop+0x10]`, 16 ms) and the frame gets
  `out+8` = sim start (ms) and `out+0xC` = ms to simulate, always whole steps.
  `0x29EB40` turns that into the frame context: +0x38 sim start (double s),
  +0x30 sim length (float s), +0xE0 + +0xE8 render time, +0x248 = `[loop+0x46]`
  (time frozen: the scale becomes 0/1).
- `ViewManager::Update` interpolates over the frame's WHOLE sim span:
  alpha = (render - simStart) / simLength, source -> target. A frame with no
  tick (render < simStart) chases from the render camera with
  (render - clock) / (simEnd - clock). The mod's source repair now only acts on
  the first tick of a frame; acting on every tick put the camera up to 8 ms of
  travel ahead on every frame with two ticks.
- Pairs (PairFrames): the wrapper keeps the top half's frame back (copy to its
  texture, Flush, no Present) and presents after the bottom half's. Per-player
  period is ceil(2w/T)T instead of 2 ceil(w/T)T (w = work per frame, T = refresh).
  Frames then alternate short and long; frames without a tick are handled by the
  chase case above with each player's own clock.
- Marker: camera right +0x10, up +0x20, front +0x30, pos +0x40, fov +0x78; view
  matrix (inverse of +0x10) at +0xA0 with seven older ones behind it up to
  +0x29F (`0xF02040`). Car position +0x7D0 (`0xE2044B`), velocity +0x7E0.
  UNVERIFIED: that +0x78 is the whole vertical angle (see MarkerUpdate) and that
  the k-th XInputController object is XInput pad k.
- Wrong way: `0x87D9CD cmp hudCar,[0x125D3D4]; 0x87D9D3 je +0x1B` guards the
  restart of the sign's state (0x125E920 = -1, 0x125E924 = -1000000,
  0x19FC23C = 0). Patched to jmp. Per-car wrong-way flag: `0x183C448[car]+0x60`,
  time +0x64 (API 0x9F0 / 0x9F8).
- Text fields of type 0x16 are 16 bytes: int length, char* at +8.
  `0xE369C0(field, cstr)` assigns (frees the old text, copies the new).
  Used for the rules record's playerName (+0x80). UNVERIFIED: that the position
  list and results read the name from there.
- Reset prompts (0x0A3F240C, 0x5527BC71, 0xB6A5339D, 0xB5C82689) go to player
  2's HUD for 12 s after a reset press on player 2's pad.
- Pause: gameflow action 0x18. The mod only presses Escape if the tick counter
  shows the game did not change state within 0.6 s of Start on player 2's pad.

## 26 Nov (built, not yet run)

- Crash ef9b4006: LogEqualCompare ran 3 s after a split that had lasted 0.2 s
  (event load); IndexOfCar(NULL) = -1 and CarAt(-1) read the qword in front of
  the car table as a car. CarAt now refuses indices outside 0..23.
- A wreck that ends the event (derby down to the two players): flags are set
  in the same tick as FINISH_RACE, before TrackFinish's once-a-frame look.
  P2Ahead now reads the flags live.
- Minimap (0x858E80, 24-car loop from 0x85C120): statics 0x19FBFB0..C3 and the
  byte 0x19FBA7E hold the held heading, its timer and a pulse; now per player.
  0x125E720 (last car) and 0x19FC224 stay shared: "car changed" is then true on
  every pass, which makes the script write every dot's size and hide inactive
  dots each time - what the highlight relies on.
- Health display: flag 0x125B101 = (event_settings+0x12C "vehicle damage" != 3)
  set at INIT (0x88250C) with element 0x0F54A0B0's opacity. Damage enum:
  NORMAL, INTENSE, REAL, WRECKER (shown as Extreme). HealthAlways puts both back.
  (The game hides the health display on Extreme damage; that is the game's own rule.)
- Minimap highlight size: from the smallest ordinary dot seen this event, not
  from the dot's current size (which compounded).

## 26 Nov, evening

- The sim is NOT a fixed 16 ms step: a frame's elapsed whole milliseconds are
  simulated in chunks of at most 16 ms, so ticks = frames above ~62 frames/s
  and long frames have two or three ticks.
- Pairing + vertical sync: the wait in Present falls after player 2's frame
  every time, so the game's frame times alternate (log: 6 ms / 27 ms). The hud
  script counts its animations in frame time; the mod only ages the timers it
  knows about by the "missed" time, so everything else ran at ~18% speed for
  player 2 and ~82% for player 1. Pairing is now used only with sync interval
  0, and gives up for the rest of a split if Present still blocks >30%.
  A proper cure would be to sleep half the expected wait after the held frame.
- "gameplay_rule_data" as the hud's API returns it is the same memory as the
  table at 0x18562C8 (hud block 0x...4100, car[1] at +0x110). So the hud does
  read the renamed record; if the AI name still shows, the list takes it from
  somewhere else again (ai name index +0x9A?).
- BO_MSG_CAR_TARGET_SELECTED (0xFA1712B9) does arrive during play: naming
  player 1's car, on player 2's frame, twice at each pause. Not the cause of
  the position readout fault, which is still open; HudCheckShown logs when the
  script's last-frame record is not the player's own car and position.
- HealthAlways removed: forcing the display on showed 100 permanently and upset the rest of the HUD.

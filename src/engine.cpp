#include "engine.h"
#include "MinHook.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

// ---- build fingerprint ----------------------------------------------------
#define WF_TIMEDATESTAMP 0x6509731Du
#define WF_SIZEOFIMAGE   0x0B43A000u

// ---- RVAs (Steam build 16986367) ------------------------------------------
#define RVA_VIEWMGR_TICK        0x002E7DD0   // void (ViewManager*, FrameCtx*), once per sim tick
#define RVA_VIEWMGR_UPDATE      0x002E7FB0   // void (ViewManager*, FrameCtx*), once per frame
#define RVA_VIEWMGR_PTR         0x014FE040   // ViewManager*
#define RVA_INTERP_TIME         0x01898AD8   // double, last camera interpolation time
#define RVA_CAMERA_COPY         0x002E7910   // void CopyCameraState(Camera *dst, Camera *src)
#define RVA_RACE_ACTIVE         0x01854F67   // byte
#define RVA_CAR_COUNT           0x0183C2C4   // int
#define RVA_CAR_ARRAY           0x0183C2C8   // Car*[]
#define RVA_VT_CARCAMERA        0x00FD9908
#define RVA_PLAYER_UPDATE       0x00338F70   // void PlayerControl::Update(this, FrameCtx*)
#define RVA_PLAYER_CTOR         0x00338220   // PlayerControl::PlayerControl(this), object is 0xD0 bytes
#define RVA_BASECTL_APPLY       0x0034D460   // void BaseController::Apply(this, FrameCtx*), vfunc[2]
#define RVA_BASECTL_SETGEAR     0x0034D3B0   // void BaseController::SetGear(this, int gear, int how): shifts the car at once
#define RVA_CONTROLLERS         0x0183C808   // BaseController*[24], one per car slot
#define RVA_PLAYERCONTROLS      0x0183C8C8   // PlayerControl*[24], only the local player's is set
#define RVA_INPUTMGR_PTR        0x014FDB20   // BCORE::InputManager*
#define RVA_VT_XINPUT           0x00FC5B50   // BCORE::XInputController vtable
#define RVA_GET_LOCAL_CAR        0x002C42A0   // int GetLocalPlayerCarIndex(void); engine API slot 0x7F8
#define RVA_MACHINE_HUD         0x00881960   // entry of the compiled data/machine/hud.mchc script
#define RVA_MACHINE_DAMAGE      0x009436E0   // entry of data/machine/damage.mchc (damage meter)
#define RVA_HUD_CACHED_CAR       0x019FBA78   // int: the car index the hud script cached as "mine"
#define INPUTMGR_ACTIVE         0x20         // int, index of the device the camera reads
#define INPUTMGR_CONTROLLERS    0x30         // InputController*[12]
#define INPUTCTL_CONNECTED      0x13C        // int, 1 = usable
#define INPUTCTL_TYPE           0x14         // int, 2 = keyboard, 5 = XInput pad
#define PLAYERCTL_BASE          0x08         // BaseController* owned by the PlayerControl
#define BASECTL_CAR_INDEX       0x08         // int

// ViewManager layout
#define VM_ACTIVE_CONTROLLER    0x30
#define VM_CAR_CAMERA           0x38         // the IngameCarCamera instance
#define VM_CAMERAS              0x68         // five BCORE::Camera*: render, sim, simPrev, target, source
#define NUM_CAMERAS             5
#define CAR_HUD_GAUGE_FLAG      0xE8     // int on the car; non-zero hides the HUD gauges
#define RVA_FRAME_PHASE         0x2CF9F0 // (int phase, frame): per-frame car work; phase 6 = controller rumble
#define RVA_PLAYER_RUMBLE       0x339EA0 // PlayerControl::UpdateRumble(pc, frame)
#define RVA_API_NEXT_CARCAM     0x442260 // script API slot 0xC60: next car camera view (int skipRearView)
#define RVA_CARCAM_NEXT         0x3403E0 // IngameCarCamera::NextCamera(camera, int skipRearView)
#define PLAYERCTL_DEVICE        0xB8     // PlayerControl: the device it last took input from (rumble goes there)
#define VM_MODE                 0x24     // ViewManager: 0 = the car camera is active
#define ACTION_CHANGE_CAMERA    0x10     // input action number of the change-view button
#define CAR_RUMBLE_DATA         0xAACE00 // pointers the rumble routine reads from the car
#define CAR_WHEELS              0xE78
#define RVA_CAN_RESET           0x2C5310 // int CanReset(car): 1 = allowed, otherwise the reason (script API slot 0x878)
#define RVA_RESET_CORE          0x2C5890 // ResetCar(car, forced): every car reset goes through here
#define RVA_API_RESET_CAR       0x43BD70 // script API slot 0x7E0: ResetCar(car)
#define RVA_BASECTL_RESET       0x34D320 // BaseController::Reset: how the AI resets its own car
#define RVA_API_ALT_CAMERA      0x448640 // script API slot 0xD30 (bool): view manager mode 5 or 0
#define RVA_SCRIPT_CARCAM_FLAG  0x19D96CD // game-flow script: 1 while the car camera is the active camera
#define ACTION_ALT_CAMERA       0x11     // input action: switch to the other camera mode and back
#define ACTION_RESET            0x17     // input action: reset car
#define RVA_MACHINE_RULES       0x93D5C0 // rules script entry (race rules, results, career progress)
#define RVA_PARTICIPANTS        0x18562C8 // -> pointer -> participant table, 0x110 bytes each, flags at +0x20
#define PART_FINISHED           0x01     // participant flag: crossed the line / event finished for this car
#define PART_OUT                0x12     // participant flags: wrecked / did not finish
// Return addresses, inside the rules script, of the GetLocalPlayerCarIndex()
// calls that pick "the player's entry" for the career evaluation at
// FINISH_RACE: the lookup handed to CareerUpdateTargetsOnFinishRace and
// CareerPostRaceScreenUpdate, the check inside the former, and "you won".
#define RVA_RULES_FINISH_PICK   0x940254
#define RVA_RULES_FINISH_CHECK  0x92A4FE
#define RVA_RULES_FINISH_WON    0x92AA66
// The rules script decides that an event is over from "the human player": the
// car whose driver type (car+0xE8) is 0. These are the return addresses of the
// calls where it asks, and of the one where it counts the humans still going.
#define RVA_GET_DRIVER_TYPE     0x2C4760 // int f(car): car+0xE8, 0 = the local player's; script API slot 0xA80
#define RVA_IS_FINISHED         0x2C22E0 // bool f(car): participant flag bit 0; script API slot 0x820
#define RVA_TOURNAMENT_MODE     0x185648C // int: not 0 in a tournament event (script API slot 0xE70)
#define RVA_RULES_WRECK_HUMAN   0x937145 // a car was wrecked: "was it the human?" -> FINISH_RACE
#define RVA_RULES_LMS_HUMAN     0x942844 // last man standing, after a wreck: the same question
#define RVA_RULES_LAP_HUMAN     0x93E7C2 // a car completed its last lap: the same question
#define RVA_RULES_HUMANS_DONE   0x92F930 // once a frame: is this human finished? none left -> event over
#define RULES_MSG_FINISH_RACE   0x917283FAu
#define BASECTL_BLOCKED         0x1A     // byte: the game has taken the controls away (wrecked, countdown)
#define RVA_HUD_TACH_SETUP      0x871CA0 // hud script: fit the rev counter dial to the car in 0x19FBA78
#define RVA_HUD_TACH_SCALE      0x125D3E8 // hud script: float, top of the dial in rpm; 0 until first set up
#define RVA_CAR_MAX_REVS        0x2C63D0 // float f(carIndex): script API slot 0xA18
// Car creation and the things that differ between a player's car and an AI's.
#define RVA_CREATE_CAR          0x2C1A30 // int f(CarParams*): script API slot 0x6B8, returns the car slot
#define RVA_CREATE_CAR_BG       0x2C1D00 // bool f(CarParams*, bool, int, int, int): copies the params and builds the car on a
                                         // "CarCreateBg" thread (script API 0x6C0 through 0x2C1CE0); the player's car is made this way
#define CAR_REPAINT             0xAADF34 // int: work pending for the car's next frame update; 2 = set the paint colours again
#define RVA_HUD_MINIMAP         0x858D70 // void f(bool): lays out the minimap; the draw message runs it just before the view draws
#define RVA_CAR_BUILD_CONFIG    0x319840 // void f(car): builds the car's configuration (parts, assists) from the car's fields
#define RVA_AI_SET_TORQUE       0x2C6670 // void f(int car, float): engine torque multiplier, written by the AI every tick
#define RVA_AI_SET_GRIP         0x2C4280 // void f(int car, float): extra lateral tyre force, written by the AI every tick
#define RVA_MECH_EFFECT         0x34F020 // float f(damageObj, int part): how much a damaged part affects the car
#define RVA_CAR_TICK            0x310F80 // void f(car, x): per-tick car update; ends by setting the collision class
#define RVA_RES_LOAD            0xE372A0 // int f(const char *name, int type): handle with a reference taken
#define RVA_ASSISTS_TYPE        0x65E6700 // int: resource type of a driving-assists block
#define PARAMS_SLOT             0x00     // CarParams: int, <= 0 means first free slot
#define PARAMS_VEHICLE          0x04     // char[0x60]: vehicle id and settings name
#define PARAMS_IS_PLAYER        0x64     // byte: 1 = built as the player's car (car+0xE8 = 0)
#define PARAMS_PARTS            0x68     // pointer: installed parts list
#define PARAMS_COLOURS          0x70     // pointer: custom paint colours (flags, base HSV, three livery HSVs), or NULL
#define PARAMS_PAINT            0x80     // int: paint id
#define PARAMS_LIVERY           0x84     // int: livery id
#define PARAMS_ASSISTS          0x8C     // int: assists block handle (the car takes it over)
#define PARAMS_DAMAGE           0x90     // 3 ints: damage modes
#define PARAMS_SIZE             0x9C     // as far as the constructor reads
#define CAR_SLOT                0xAADF30 // int
#define CAR_CFG_DRIVER          0xAACDFC // int: driver type as the configuration builder sees it
#define CAR_ASSISTS             0xAACEF8 // int handle
#define CAR_PARTS               0xAACF00 // pointer { items, count at +8 }
#define CAR_COLOURS             0xAACF08 // pointer: custom paint colours; the car keeps the pointer, not a copy
#define CAR_GRIP_AID            0xAACF88 // float, 0 = none
#define CAR_TORQUE_SCALE        0xAACF8C // float, 1 = full
#define CAR_CONFIG              0xAACE00 // pointer: +0x154 power factor of the parts, +0x1B8 torque table (128 floats)
#define CAR_MASS                0xAACE08 // float
#define CAR_VEHICLE_NAME        0x40     // std::string
#define CAR_CLASS               0x960    // byte: collision class 5-12 = 5 + fast + 2*AI + 4*heavy
static const unsigned kCarBodyClass[4] = { 0x11E0, 0x2AC0C0, 0x556FA0, 0x801E80 };   // the same byte in the car's four sub-bodies
// HUD script state that is kept between frames rather than worked out again
// each frame, and so needs a copy per player (see "per-player HUD state").
#define RVA_HUD_DAMAGE_STATE    0x125E650 // 4 body sectors (sum, count, last colour), 4 part states, 4 wheel states
#define HUD_DAMAGE_STATE_SIZE   0xD0
#define HUD_DAMAGE_PARTS        0x30     // 4 x 0x18: +4 state, +8 popup due, +0xC previous, +0x10 timer, +0x14 popup shown
#define HUD_DAMAGE_WHEELS       0x90     // 4 x 0x10: +4 state, +8 timer, +0xC popup shown
#define RVA_HUD_HEALTH_STATE    0x125D3C0 // int last health, int last text shown, int popup timer
#define HUD_HEALTH_STATE_SIZE   0x0C
#define RVA_HUD_HEALTH_CHANGE   0x19FBA6C // int: the health change being shown
#define RVA_HUD_PART_POPUPS     0x19F5420 // popup queue 3 of 5 (0x19ECE70 + 3 * 0x2C90): "ENGINE DAMAGED" and the like
#define RVA_HUD_POPUP_QUEUES    0x19ECE70 // the five popup queues, one after the other
#define HUD_POPUP_QUEUE_COUNT   5
#define RVA_HUD_POPUP_SUMS      0x19FAD58 // 3 x { queue entry*, time }: scores that add up in one popup
#define RVA_HUD_HIT_MARKS       0x125D4A4 // per opponent, 0xC4 apart: int timer, float damage dealt (the bar over a car you hit)
#define HUD_HIT_MARK_STRIDE     0xC4
#define HUD_MSG_INIT            0x54040873u
#define HUD_MSG_RENDER2D        0xC088258Bu // the hud script's draw message; the minimap (0x858D70) is laid out in it
// Minimap: one HUD element per car slot for "another car", plus one for "my car".
#define RVA_HUD_MAP_CAR_ICONS   0x125C8D0 // unsigned[24]: element id of each car's dot
#define RVA_HUD_MAP_OWN_ICON    0x125C930 // unsigned: element id of the arrow for the hud's own car
#define RVA_HUD_SET_COLOUR      0x8771F0 // void f(api, elementId, 0xAARRGGBB): the script's own "set element colour"
#define RVA_HUD_API_PTR         0x19FADF8 // the hud script's copy of the API table pointer
#define HUD_ELEM_SCALE_X        0x60     // float; the script writes the same value to +0x74
#define HUD_ELEM_SCALE_Y        0x74
#define HUD_ELEM_ALPHA          0x104    // float 0..1
#define HUD_ELEM_COLOURS        0x108    // pointer to 16-byte colour entries (first dword 0xAARRGGBB), count at +0x110
#define HUD_ELEM_SPRITE         0x124    // int: resource handle of the drawn sprite; its data has the scale again at +0xC and +0x10
#define CARDATA_SIZE            0x110    // the rules script's per-car record; the hud keeps last frame's copy of "my car's"
#define CARDATA_NAMES           0x68     // 0x68..0x8F are a resource reference and a string object: never copied raw
#define CARDATA_NAMES_END       0x90
#define HUD_POPUP_QUEUE_SIZE    0x2C90   // 0x28 header, 20 entries of 0x238 (state first), +0x2C88 index, +0x2C8C delay
#define HUD_MSG_FRAME           0xFE4250C5u // the hud script's once-a-frame update message
#define HUD_MSG_DAMAGE          0x21BB6075u // "car N's damage changed"; N at message+0x98, ignored unless it is the HUD's car
#define HUD_MSG_PARAM           0x98
// The game's resource table (bitmaps, and the HUD's own element blocks, are
// entries in it). A handle is an index; a freed entry has id -1.
#define RVA_RES_MGR_PTR         0x127E7F8 // -> resource manager
#define RVA_RES_FIND            0xE26C10 // int f(mgr, const char *name): handle, or -1 when there is none
#define RES_ENTRIES             0x406028 // mgr + this: entries, 0x138 bytes each
#define RES_ENTRY_SIZE          0x138
#define RES_ENTRY_COUNT         0x20000
#define RES_ENTRY_REFS          0x10     // int
#define RES_ENTRY_DATA          0x18     // pointer
#define HUD_ELEM_BITMAPS        0x250    // HUD element block: { int *handles; int count; } - 7 bitmap sizes
// sound
#define RVA_ENGSOUNDS           0x183C5C8 // per car slot: BGAME::EngineSounds* (the full, "player" engine sound)
#define RVA_SURFSOUNDS          0x183C508 // per car slot: BGAME::SurfaceSounds* (tyres, brakes, landings)
#define RVA_ENGSOUNDS_AI        0x183C748 // per car slot: BGAME::EngineSoundsAI* (the simple opponent sound)
#define RVA_SURF_DATA           0x183C688 // per car slot: wheel contact data the surface sounds read
#define RVA_GAME_NEW            0x273CE0  // void *operator new(size_t)
#define RVA_ENGSOUNDS_CTOR      0x334110  // EngineSounds(mem, car), 0xC0 bytes
#define RVA_SURFSOUNDS_CTOR     0x332AC0  // SurfaceSounds(mem, car), 0x90 bytes
#define RVA_ENGSOUNDS_UPDATE    0x3356B0  // EngineSounds::Update(this, frame)
#define RVA_ENGSOUNDS_AI_UPDATE 0x335DF0  // EngineSoundsAI::Update(this, frame)
#define RVA_AUDIO_PTR           0x14FE050 // -> ptr -> audio manager; listener table (9 floats each) at +0x50
#define CAR_READY               0xAAE1DB  // byte on the car: set once it is fully set up
#define CAR_VELOCITY            0x7E0
#define RVA_AK_REGISTER         0xB9E6F0  // AK::SoundEngine::RegisterGameObj(id, name)
#define RVA_AK_UNREGISTER       0xBA2960  // AK::SoundEngine::UnregisterGameObj(id)
#define RVA_AK_ADD_LISTENER     0xB983B0  // AK::SoundEngine::AddDefaultListener(id)
#define RVA_AK_DEL_LISTENER     0xB9EA00  // AK::SoundEngine::RemoveDefaultListener(id)
#define RVA_AK_SET_POSITION     0xBA0FC0  // AK::SoundEngine::SetPosition(id, const AkTransform &)
#define LISTENER2_ID            0x5746535300000002ULL
#define PAD_VIB_STRENGTH        0x184    // pad: vibration strength setting, 0 = none
#define PAD_VIB_ENABLED         0x1898   // XInput pad: vibration enabled
#define CAMERA_SIZE             0x2B0        // operator new(0x2B0) in the ViewManager constructor
#define CARCAM_SIZE             0x270        // operator new(0x270) likewise
#define CARCAM_TARGET_CAR       0x60
#define MAX_CARS                64

typedef void (__fastcall *PFN_VmFn)(void *, void *);
typedef void *(__fastcall *PFN_Ctor)(void *);
typedef int (__fastcall *PFN_GetLocalCar)(void);
// Script module entry. Only four arguments are known; eight are forwarded so
// any stack arguments pass through untouched.
typedef uintptr_t (__fastcall *PFN_Machine)(uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                                            uintptr_t, uintptr_t, uintptr_t, uintptr_t);
typedef void (__fastcall *PFN_SetGear)(void *, int, int);
typedef void (__fastcall *PFN_Phase)(int, void *);
typedef void (__fastcall *PFN_NextCam)(int);
typedef void (__fastcall *PFN_CamNext)(void *, int);
typedef unsigned char (__fastcall *PFN_ActionDown)(void *, int);
typedef void (__fastcall *PFN_DevReset)(void *);
typedef int  (__fastcall *PFN_CanReset)(int);
typedef void (__fastcall *PFN_ResetCore)(int, unsigned char);
typedef void (__fastcall *PFN_CtlReset)(void *);
typedef void (__fastcall *PFN_AltCamera)(unsigned char);
typedef void *(__fastcall *PFN_New)(size_t);
typedef void *(__fastcall *PFN_ObjCtor)(void *, void *);
typedef void *(__fastcall *PFN_ObjDtor)(void *, unsigned);
typedef int   (__fastcall *PFN_AkId)(unsigned long long);
typedef int   (__fastcall *PFN_AkReg)(unsigned long long, const char *);
typedef int   (__fastcall *PFN_AkPos)(unsigned long long, const float *);
static PFN_VmFn o_EngSoundsUpdate = NULL, o_EngSoundsAIUpdate = NULL;
static int      g_listener2 = 0;                // the second listener is registered
static int      g_relisten  = 0;                // put the second listener back among the default listeners
static void    *g_p2EngineObj = NULL;           // the EngineSounds object made for player 2's car
static void    *g_soundSkipLogged = NULL;
typedef float (__fastcall *PFN_CarFloat)(int);
typedef void  (__fastcall *PFN_Void)(void);
static PFN_Machine   o_RulesEntry  = NULL;
static volatile LONG g_rulesDepth  = 0;         // inside the rules script's entry call
static volatile DWORD g_rulesThread = 0;
static int           g_raceWas      = 0;        // Racing() last frame
static ULONGLONG     g_doneTick[2]  = {0, 0};   // when each player's car first showed the finished flag in this race
static int           g_doneOut[2]   = {0, 0};   // ...and whether it was wrecked or out rather than home
static int           g_seenRacing[2] = {0, 0};  // that player's car has been seen in the race without the flag
static int           g_p2DroveRace  = 0;        // player 2 has driven their car in this race
static ULONGLONG     g_waitMs = 0, g_waitLast = 0;   // how long player 2 has been given since player 1 came home
static int           g_holdLines = 0, g_waitLogged = 0;
static int           g_creditOn     = 0;        // player 1 has finished too: the rules script gets player 2's result
static int           g_creditCar    = -1;
static int           g_tachCar      = -1;       // car the rev counter dial was last fitted to
static PFN_CanReset  o_CanReset    = NULL;
static PFN_ResetCore o_ResetCore   = NULL;
static PFN_NextCam   o_ApiResetCar = NULL;      // same shape: void f(int)
static PFN_CtlReset  o_CtlReset    = NULL;
static PFN_AltCamera o_AltCamera   = NULL;
static int           g_inResetCore = 0;
static int           g_resetOwner  = 0;         // who asked for the reset in progress: 0 nobody, 1 player 1, 2 player 2
static ULONGLONG     g_resetStamp  = 0;
static int           g_resetHudOwner = 0;       // whose half the reset prompts belong on: 1 or 2
static ULONGLONG     g_resetHudStamp = 0;
static ULONGLONG     g_padsLostAt  = 0;         // when a controller dropped out with the screen split (0 = both there)
static void         *g_p2Sticky    = NULL;      // the pad player 2 was last driving with
static ULONGLONG     g_splitOnAt   = 0;         // when the current split started
static void         *g_menuPad     = NULL;      // the one pad the game had switched on before the race: the one the menus were driven with
static void         *g_p2Pick      = NULL;      // the pad chosen for player 2 for this race
static int           g_swapPads    = 0;         // F6: the two players' pads the other way round
static volatile LONG g_tickTotal   = 0;         // simulation ticks since the start; stands still while the game is paused
static int           g_markerLogLeft = 2;
static volatile LONG g_aiResetsBlocked = 0;
static PFN_Phase   o_FramePhase = NULL;
static PFN_NextCam o_NextCarCam = NULL;
static ULONGLONG   g_p2ApplyTick = 0;       // last time player 2's own control ran
static void       *g_rumbleDev   = NULL;    // pad that player 2's rumble was last sent to
static ULONGLONG   g_rumbleTick  = 0;
static PFN_SetGear o_SetGear = NULL;
static void *g_mutedAiCtl = NULL;        // the AI's controller for the car player 2 is driving
static volatile LONG g_aiShiftsBlocked = 0;
static PFN_GetLocalCar o_GetLocalCar = NULL;
static PFN_Machine     o_HudEntry = NULL, o_DamageEntry = NULL;
static PFN_VmFn o_Tick = NULL, o_Update = NULL, o_PlayerUpdate = NULL, o_Apply = NULL;

static uint8_t *g_base = NULL;

// ---- split state ----------------------------------------------------------
// Each player owns a full copy of the five camera objects plus the camera
// interpolation clock. Only one player's copy is "loaded" into the engine's
// real objects at a time; the switch swaps contents, never pointers, so
// anything in the engine that cached a camera pointer keeps working.
//
// The five cameras fall into two groups, and the engine keeps them apart for a
// reason: the simulation tick writes the four simulation cameras and never
// touches the render camera, because the previous frame can still be drawing
// from the render camera while the next tick runs. So the two groups are
// switched separately - the simulation cameras around each player's tick, the
// render camera (with the interpolation clock) only in the per-frame update.
// Swapping the render camera inside a tick put one player's view into the
// other player's frame for an instant: the picture came out with the wrong
// camera and pieces of the ground missing.
struct PlayerCtx {
    uint8_t cam[NUM_CAMERAS][CAMERA_SIZE];
    double  interpTime;
};
static PlayerCtx g_ctx[2];
static int       g_split        = 0;     // split currently running
static int       g_loadedSim    = 0;     // whose simulation cameras are in the engine objects
static int       g_loadedRender = 0;     // whose render camera and interpolation clock are
static int       g_framePlayer  = 0;     // whose view the current frame renders
static int       g_wantSplit    = 1;     // user/ini switch (F8)
static int       g_labelFlip    = 0;     // SwapHalves: player 1 on the bottom half
static void     *g_vm           = NULL;
static void     *g_carA         = NULL, *g_carB = NULL;
static uint8_t  *g_ctrl2        = NULL;  // player 2's own IngameCarCamera (a clone)
static volatile LONG g_nextCarRequest = 0;
static volatile LONG g_resetCam2 = 0;

// picture layout
//   view mode 0 = full view: each player's whole frame, HUD included, is
//                 scaled into their half. The 3D scene is rendered with a
//                 doubled aspect ratio so it comes out undistorted.
//   view mode 1 = cropped: the middle band of each frame, no scaling.
static int       g_viewMode     = 0;
static unsigned  g_aspectOff    = 0;     // offset of the aspect ratio inside BCORE::Camera, 0 = unknown
static float     g_aspectOrig   = 0.f;
volatile LONG    g_bbWidth = 0, g_bbHeight = 0;   // set by the swapchain wrapper

// ---- timing ---------------------------------------------------------------
// Where each second goes, logged next to the frame rate so a slowdown can be
// attributed to a specific piece of the mod.
typedef Timer_C Timer;
static Timer t_hud, t_damage, t_tick, t_update, t_apply2, t_player1;
Timer_C g_tCompose = {0, 0};
Timer_C g_tPresent = {0, 0};
volatile LONG g_heldPresents = 0;
static LONGLONG Now(void) { LARGE_INTEGER c; QueryPerformanceCounter(&c); return c.QuadPart; }
// Frame pacing, for the log: the longest gap between two frames in the last
// second, how many gaps were over 25 ms, the same per player (each player's
// own frames are two apart), and the longest single stay inside the mod's HUD
// and tick hooks. A stutter shows up here as a long gap; whether the mod sat
// in one of its own hooks for that long says whose time it was.
static LONGLONG g_frameLast = 0, g_ownLast[2] = {0, 0};
static LONGLONG g_gapWorst = 0, g_ownGapWorst[2] = {0, 0}, g_hudWorst = 0, g_tickWorst = 0, g_hudAll = 0;
static int      g_gapSlow = 0, g_ownFrames[2] = {0, 0};
static double Ms(LONGLONG ticks)
{
    static LARGE_INTEGER f = {};
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    return (double)ticks * 1000.0 / (double)f.QuadPart;
}
#define TIMED(t, expr) do { LONGLONG _t0 = Now(); expr; (t).ticks += Now() - _t0; (t).calls++; } while (0)

// ---- frame labels ---------------------------------------------------------
// Which player a finished picture belongs to. The camera is switched in
// ViewManager::Update on the game's main thread, but the picture reaches
// Present later and possibly on another thread, by which time the main thread
// may or may not have started the next frame. Asking "who is the current
// player" at Present is therefore a race: it answered wrongly at random once
// the game ran fast, swapping the two halves.
//
// Instead every Update pushes its player onto a queue and every Present pops
// one. Frames are presented in the order they were updated, so the queue hands
// each picture its own label no matter how the two threads interleave. The
// queue has to start empty at a moment when no frames are in flight, which is
// what Drain arranges.
#define LABEL_QUEUE 16
static CRITICAL_SECTION g_qLock;
static int   g_q[LABEL_QUEUE];
static int   g_qHead = 0, g_qCount = 0;
static int   g_lastLabel = 0;
static volatile LONG g_needDrain = 0;
static DWORD g_updateThread = 0, g_presentThread = 0;
static LONG  g_depthHist[5] = {0, 0, 0, 0, 0};      // queue depth seen at Present: 0,1,2,3,4+
static LONG  g_drains = 0, g_drainTimeouts = 0;
static int   g_winMin = 99, g_winCount = 0, g_baseMin = -1, g_baseWindows = 0, g_highWindows = 0;
static int   g_qReady = 0;
static ULONGLONG g_lastDrainTick = 0;

static void PushLabel(int label)
{
    EnterCriticalSection(&g_qLock);
    if (g_qCount == LABEL_QUEUE) { g_qHead = (g_qHead + 1) % LABEL_QUEUE; g_qCount--; }
    g_q[(g_qHead + g_qCount) % LABEL_QUEUE] = label;
    g_qCount++;
    LeaveCriticalSection(&g_qLock);
}

// Main thread, split on. Frames updated before now may still be on their way
// to the screen. Wait until presents stop arriving (the renderer has nothing
// left to show because this thread is not feeding it), then start the queue
// from empty. Costs one pause of about 40 ms.
static volatile LONG g_presentSerial = 0;
static void Drain(void)
{
    LARGE_INTEGER f, t0, tIdle, now;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    tIdle = t0;
    LONG seen = g_presentSerial;
    int timedOut = 0;
    for (;;) {
        Sleep(1);
        QueryPerformanceCounter(&now);
        LONG cur = g_presentSerial;
        if (cur != seen) { seen = cur; tIdle = now; }
        if ((now.QuadPart - tIdle.QuadPart) * 1000 / f.QuadPart >= 40) break;
        if ((now.QuadPart - t0.QuadPart) * 1000 / f.QuadPart >= 300) { timedOut = 1; break; }
    }
    EnterCriticalSection(&g_qLock);
    g_qHead = g_qCount = 0;
    g_winMin = 99; g_winCount = 0; g_baseMin = -1; g_baseWindows = 0; g_highWindows = 0;
    LeaveCriticalSection(&g_qLock);
    g_drains++;
    if (timedOut) g_drainTimeouts++;
    g_lastDrainTick = GetTickCount64();
    InterlockedExchange(&g_needDrain, 0);
}

// Called by the swapchain wrapper once per real Present. Returns the player
// the picture in the backbuffer belongs to.
static void StopP2Rumble(void);
int EnginePresentLabel(void)
{
    if (!g_qReady) return 0;
    if (!g_presentThread) g_presentThread = GetCurrentThreadId();
    // Runs on every presented frame, menus and pause included: switch player
    // 2's rumble off once nothing has driven it for a quarter of a second.
    if (g_rumbleDev && GetTickCount64() - g_rumbleTick > 250) StopP2Rumble();
    InterlockedIncrement(&g_presentSerial);
    EnterCriticalSection(&g_qLock);
    int depth = g_qCount, label = g_lastLabel;
    if (g_qCount > 0) {
        label = g_q[g_qHead];
        g_qHead = (g_qHead + 1) % LABEL_QUEUE;
        g_qCount--;
        g_lastLabel = label;
    }
    if (g_split && !g_needDrain) {
        g_depthHist[depth > 4 ? 4 : depth]++;
        // An Update whose frame never got presented leaves a stale label in
        // the queue for good, which swaps the halves. It shows up as the queue
        // never getting as short as it used to. The baseline is the shortest
        // depth seen over the first five windows after a drain; three windows
        // in a row above it trigger a re-drain.
        if (depth < g_winMin) g_winMin = depth;
        if (++g_winCount >= 64) {
            if (g_baseWindows < 5) {
                if (g_baseMin < 0 || g_winMin < g_baseMin) g_baseMin = g_winMin;
                g_baseWindows++;
            } else if (g_winMin > g_baseMin) {
                if (++g_highWindows >= 3) InterlockedExchange(&g_needDrain, 1);
            } else g_highWindows = 0;
            g_winMin = 99; g_winCount = 0;
        }
        if (depth >= 5) InterlockedExchange(&g_needDrain, 1);
    }
    LeaveCriticalSection(&g_qLock);
    return (label ^ g_labelFlip) & 1;
}

// player 2 HUD
//   0 = off (both halves show player 1's HUD)
//   1 = HUD scripts run for the player whose frame is being drawn
//   2 = same, opposite frame parity (if the HUDs come out swapped)
static int            g_hudMode    = 1;
static volatile LONG  g_hudCar     = -1;   // car index the HUD scripts should see, -1 = real
static volatile DWORD g_hudThread  = 0;

static int       g_camPerPlayer = 1;     // each camera reads its own player's device (F3)

// player 2 driving
static int       g_p2Drives     = 1;     // user/ini switch (F6)
static uint8_t  *g_pc2          = NULL;  // player 2's own PlayerControl
static void     *g_p2DevLogged  = NULL;
static int       g_p2CarLogged  = -2;

static volatile LONG c_tick = 0, c_update = 0;
volatile LONG g_presentCount = 0;        // incremented by the swapchain wrapper
static ULONGLONG g_lastStat = 0;
static int       g_statLines = 0;

// ---- safe memory access ---------------------------------------------------
// Every engine pointer the mod follows is checked before use, but asking the
// OS (VirtualQuery, a system call) on each read costs tens of thousands of
// system calls a second in the per-tick hooks. Two shortcuts remove nearly all
// of them:
//   - addresses inside the game's own image are always mapped;
//   - a page that was readable a moment ago is assumed readable for the next
//     quarter second.
#define PAGE_CACHE_SIZE 64
static uintptr_t g_okPages[PAGE_CACHE_SIZE];
static int       g_okCount = 0;
static ULONGLONG g_okStamp = 0;

static int PageKnownGood(uintptr_t page)
{
    for (int i = 0; i < g_okCount; i++) if (g_okPages[i] == page) return 1;
    return 0;
}
static int QueryReadable(const void *p, size_t n)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    return (uintptr_t)p + n <= end;
}
static int Readable(const void *p, size_t n)
{
    if (!p) return 0;
    uintptr_t a = (uintptr_t)p;
    if (a >= (uintptr_t)g_base && a + n <= (uintptr_t)g_base + WF_SIZEOFIMAGE) return 1;

    ULONGLONG now = GetTickCount64();
    if (now - g_okStamp > 250) { g_okCount = 0; g_okStamp = now; }
    uintptr_t first = a >> 12, last = (a + n - 1) >> 12;
    if (PageKnownGood(first) && (last == first || PageKnownGood(last))) return 1;

    if (!QueryReadable(p, n)) return 0;
    for (uintptr_t pg = first; pg <= last && pg - first < 2; pg++)
        if (g_okCount < PAGE_CACHE_SIZE && !PageKnownGood(pg)) g_okPages[g_okCount++] = pg;
    return 1;
}
template <typename T> static T Rd(const void *p, T def)
{
    if (!Readable(p, sizeof(T))) return def;
    T v; memcpy(&v, p, sizeof(T)); return v;
}
static void *Ptr(unsigned rva) { return g_base + rva; }
static unsigned VtRva(const void *obj)
{
    uint8_t *vt = (uint8_t *)Rd<void *>(obj, NULL);
    uintptr_t d = (uintptr_t)vt - (uintptr_t)g_base;
    return (vt && d < WF_SIZEOFIMAGE) ? (unsigned)d : 0;
}
static int CarCount(void)
{
    int n = Rd<int>(Ptr(RVA_CAR_COUNT), 0);
    return (n < 0 || n > MAX_CARS) ? 0 : n;
}
// The game has 24 car slots. An index outside them (-1 for "no such car") must
// not be looked up: slot -1 is whatever sits in front of the table, and on
// 25 Nov that was taken for a car and read (crash ef9b4006, in LogEqualCompare
// three seconds after a split that had lasted a fifth of a second).
static void *CarAt(int i)
{
    if (i < 0 || i >= 24) return NULL;
    return Rd<void *>((uint8_t *)Ptr(RVA_CAR_ARRAY) + 8 * i, NULL);
}
static int IndexOfCar(void *car)
{
    if (!car) return -1;
    int n = CarCount();
    for (int i = 0; i < n; i++) if (CarAt(i) == car) return i;
    return -1;
}
static int Racing(void) { return Rd<unsigned char>(Ptr(RVA_RACE_ACTIVE), 0) != 0; }
static void **Field(void *obj, unsigned off) { return (void **)((uint8_t *)obj + off); }

// ---- input devices --------------------------------------------------------
static void *InputMgr(void) { return Rd<void *>(Ptr(RVA_INPUTMGR_PTR), NULL); }
static void *InputCtl(int i)
{
    void *im = InputMgr();
    return im ? Rd<void *>(Field(im, INPUTMGR_CONTROLLERS + 8 * i), NULL) : NULL;
}
static int Connected(void *c) { return c && Rd<int>((uint8_t *)c + INPUTCTL_CONNECTED, 0) == 1; }
static int PadCount(void)
{
    int n = 0;
    for (int i = 0; i < 12; i++) {
        void *c = InputCtl(i);
        if (Connected(c) && VtRva(c) == RVA_VT_XINPUT) n++;
    }
    return n;
}

// ---- camera context switch ------------------------------------------------
static int CamerasOk(void *vm)
{
    for (int i = 0; i < NUM_CAMERAS; i++) {
        void *c = Rd<void *>(Field(vm, VM_CAMERAS + 8 * i), NULL);
        if (!Readable(c, CAMERA_SIZE)) return 0;
    }
    return 1;
}

// cameras 1..4 (simulation, previous, target, source): written by the tick
static void SwitchSim(int player)
{
    if (!g_split || player == g_loadedSim || !g_vm) return;
    for (int i = 1; i < NUM_CAMERAS; i++) {
        uint8_t *c = (uint8_t *)*Field(g_vm, VM_CAMERAS + 8 * i);
        memcpy(g_ctx[g_loadedSim].cam[i], c, CAMERA_SIZE);
        memcpy(c, g_ctx[player].cam[i], CAMERA_SIZE);
    }
    g_loadedSim = player;
}

// camera 0 (render) and the interpolation clock: written by the frame update.
// Only ever called from the frame update, never from a tick.
static void SwitchRender(int player)
{
    if (!g_split || player == g_loadedRender || !g_vm) return;
    uint8_t *c = (uint8_t *)*Field(g_vm, VM_CAMERAS);
    memcpy(g_ctx[g_loadedRender].cam[0], c, CAMERA_SIZE);
    memcpy(c, g_ctx[player].cam[0], CAMERA_SIZE);
    double *t = (double *)Ptr(RVA_INTERP_TIME);
    g_ctx[g_loadedRender].interpTime = *t;
    *t = g_ctx[player].interpTime;
    g_loadedRender = player;
}

static void SwitchTo(int player) { SwitchSim(player); SwitchRender(player); }

static void RestoreAspect(void);
static void HudStateStart(void);
static void HudStateStop(void);
static void HudStateNewCarP2(void);
static void MapUnmarkAll(void);
static void LogEqualStart(void);
static void EqualTrack(void);
static void PaintFinish(void);
static void LogEqualStats(void);

static void DisableSplit(const char *why)
{
    if (!g_split) return;
    MapUnmarkAll();
    HudStateStop();
    if (g_vm && CamerasOk(g_vm)) { SwitchTo(0); RestoreAspect(); }
    g_split = 0; g_loadedSim = g_loadedRender = 0; g_framePlayer = 0;
    EnterCriticalSection(&g_qLock);
    g_qHead = g_qCount = 0; g_lastLabel = 0;
    LeaveCriticalSection(&g_qLock);
    g_carA = g_carB = NULL;
    g_p2DevLogged = NULL; g_p2CarLogged = -2;
    g_mutedAiCtl = NULL;
    g_padsLostAt = 0; g_markerLogLeft = 2;
    g_p2Pick = NULL;                          // chosen afresh for the next race
    Logf("split: off (%s)", why);
}

// Conditions under which running player 2's camera is safe this tick.
static const char kWhyPads[] = "fewer than two controllers connected";
static const char *SplitBlocker(void *vm, int padsExcused)
{
    if (!g_wantSplit)                              return "switched off";
    if (!Racing())                                 return "no race session";
    if (g_cfg.split == 1 && !padsExcused && PadCount() < 2) return kWhyPads;
    if (vm != Rd<void *>(Ptr(RVA_VIEWMGR_PTR), NULL)) return "view manager changed";
    void *ctl = Rd<void *>(Field(vm, VM_ACTIVE_CONTROLLER), NULL);
    if (VtRva(ctl) != RVA_VT_CARCAMERA)            return "active camera is not the car camera";
    if (ctl != Rd<void *>(Field(vm, VM_CAR_CAMERA), NULL)) return "car camera instance mismatch";
    if (!Readable(ctl, CARCAM_SIZE))               return "car camera unreadable";
    if (!CamerasOk(vm))                            return "camera objects unreadable";
    if (CarCount() < 2)                            return "fewer than two cars";
    if (IndexOfCar(Rd<void *>(Field(ctl, CARCAM_TARGET_CAR), NULL)) < 0)
                                                   return "player 1 camera target is not a known car";
    return NULL;
}

static void *PickCarB(void *carA, void *after)
{
    int n = CarCount();
    int start = after ? IndexOfCar(after) : g_cfg.p2Car - 1;
    for (int k = 1; k <= n; k++) {
        void *c = CarAt(((start + k) % n + n) % n);
        if (c && c != carA) return c;
    }
    return NULL;
}

// The camera stores the aspect ratio it projects with. Which field holds it
// is not known from static analysis, so look for the one float that matches
// the backbuffer's width/height and log the neighbourhood either way.
static void FindAspectField(void *vm)
{
    uint8_t *cam = (uint8_t *)*Field(vm, VM_CAMERAS);
    char line[512]; int n = 0;
    for (unsigned off = 0x6C; off <= 0xA0 && n < 480; off += 4)
        n += _snprintf(line + n, sizeof(line) - n, " +%02X=%.4f", off, *(float *)(cam + off));
    Logf("camera: render camera floats:%s", line);

    g_aspectOff = 0;
    LONG w = g_bbWidth, h = g_bbHeight;
    if (w <= 0 || h <= 0) { Logf("camera: backbuffer size unknown, cannot look for the aspect field"); return; }
    float want = (float)w / (float)h;
    for (unsigned off = 0x7C; off <= 0xA0; off += 4) {
        float v = *(float *)(cam + off);
        if (v > want * 0.98f && v < want * 1.02f) {
            g_aspectOff = off; g_aspectOrig = v;
            Logf("camera: aspect ratio %.4f found at +0x%X (backbuffer %ldx%ld)", v, off, w, h);
            return;
        }
    }
    Logf("camera: no field matches the backbuffer aspect %.4f; full view would be distorted, "
         "so the cropped view is used instead", want);
}

static void RestoreAspect(void)
{
    if (!g_aspectOff || !g_vm || !CamerasOk(g_vm)) return;
    for (int i = 0; i < NUM_CAMERAS; i++)
        *(float *)((uint8_t *)*Field(g_vm, VM_CAMERAS + 8 * i) + g_aspectOff) = g_aspectOrig;
}

// Why the split is not running, written to the log whenever the reason
// changes (at most twice a second), with the game's input devices listed when
// the reason is the controller count.
static void LogSplitWait(const char *why)
{
    static const char *last = NULL;
    static ULONGLONG lastTick = 0;
    static int lines = 0;
    if (why == last || (last && !strcmp(why, last))) return;
    ULONGLONG now = GetTickCount64();
    if (now - lastTick < 500 || lines >= 200) return;
    last = why; lastTick = now; lines++;
    Logf("split: not started (%s)", why);
    if (!strstr(why, "controllers")) return;
    int any = 0;
    for (int i = 0; i < 12; i++) {
        void *c = InputCtl(i);
        if (!c || !Readable(c, INPUTCTL_CONNECTED + 4)) continue;
        any = 1;
        Logf("  input device %d: type %d%s, connected=%d", i, Rd<int>((uint8_t *)c + INPUTCTL_TYPE, -1),
             VtRva(c) == RVA_VT_XINPUT ? " (XInput pad)" : "", Rd<int>((uint8_t *)c + INPUTCTL_CONNECTED, -1));
    }
    if (!any) Logf("  the game lists no input devices");
}

static void TryEnableSplit(void *vm)
{
    const char *why = SplitBlocker(vm, 0);
    if (why) { LogSplitWait(why); return; }
    void *ctl  = *Field(vm, VM_ACTIVE_CONTROLLER);
    void *carA = *Field(ctl, CARCAM_TARGET_CAR);
    void *carB = PickCarB(carA, NULL);
    if (!carB) { LogSplitWait("no second car to follow"); return; }

    if (!g_ctrl2) g_ctrl2 = (uint8_t *)VirtualAlloc(NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!g_ctrl2) return;

    // Player 2's camera starts as an exact copy of player 1's, then gets its
    // own target car. From here on the two never share state.
    memcpy(g_ctrl2, ctl, CARCAM_SIZE);
    *Field(g_ctrl2, CARCAM_TARGET_CAR) = carB;
    for (int p = 0; p < 2; p++) {
        for (int i = 0; i < NUM_CAMERAS; i++)
            memcpy(g_ctx[p].cam[i], *Field(vm, VM_CAMERAS + 8 * i), CAMERA_SIZE);
        g_ctx[p].interpTime = *(double *)Ptr(RVA_INTERP_TIME);
    }
    g_vm = vm; g_carA = carA; g_carB = carB;
    g_loadedSim = g_loadedRender = 0; g_framePlayer = 0; g_split = 1;
    InterlockedExchange(&g_needDrain, 1);
    FindAspectField(vm);
    g_splitOnAt = GetTickCount64();
    Logf("split: on. player 1 = car[%d], player 2 = car[%d] of %d",
         IndexOfCar(carA), IndexOfCar(carB), CarCount());
    HudStateStart();
    LogEqualStart();
}

// ---- player 2 driving -----------------------------------------------------
// The game gives every car a BaseController and calls its Apply() once per
// tick. For AI cars the AI fills that controller in; for the local player a
// PlayerControl object reads the input devices, fills in its own
// BaseController and applies it. Player 2 gets a second PlayerControl bound to
// their car, and the AI's Apply for that car is replaced by it.
//
// PlayerControl merges every connected input device into one set of inputs,
// so each player's update runs with the other player's device hidden.

// Which device drives player 2.
//   Player2Device=0 (auto): two or more pads -> the second pad; exactly one
//                           pad -> the keyboard (player 1 keeps the pad).
//   1 = keyboard, 2 = first pad, 3 = second pad.
static void *SelectP2Device(void)
{
    void *pads[4] = {NULL, NULL, NULL, NULL}, *kbd = NULL;
    int np = 0;
    for (int i = 0; i < 12; i++) {
        void *c = InputCtl(i);
        if (!Connected(c)) continue;
        if (VtRva(c) == RVA_VT_XINPUT) { if (np < 4) pads[np++] = c; }
        else if (!kbd && Rd<int>((uint8_t *)c + INPUTCTL_TYPE, 0) == 2) kbd = c;
    }
    switch (g_cfg.p2Device) {
    case 1:  return kbd;
    case 2:  return pads[0];
    case 3:  return pads[1];
    default:
        if (np >= 2) {
            // Which of the two pads is whose. Windows numbers pads in the
            // order they connected, which changes from one evening to the
            // next, so that order alone made the players swap. Outside a race
            // the game keeps a single pad switched on - the one the menus are
            // being driven with - and that pad is player 1's. F6 swaps them.
            void *pick = NULL;
            for (int i = 0; i < np; i++) if (pads[i] == g_p2Pick) pick = pads[i];
            if (!pick) {
                int p1 = (g_menuPad == pads[1]) ? 1 : 0;
                if (g_swapPads) p1 ^= 1;
                pick = pads[p1 ^ 1];
                g_p2Pick = pick;
                Logf("controllers: player 1 has pad %d of the two, player 2 pad %d (%s%s)", p1 + 1, (p1 ^ 1) + 1,
                     g_menuPad == pads[0] || g_menuPad == pads[1] ? "player 1's is the one the menus were driven with"
                                                                  : "which pad drove the menus is not known; Windows' order",
                     g_swapPads ? ", swapped with F6" : "");
            }
            g_p2Sticky = pick;
            return pick;
        }
        if (g_split && g_padsLostAt) {
            // One pad is missing and the split is being held. Player 2 keeps
            // the pad they had if that is the one still there; otherwise
            // nobody drives player 2's car until theirs is back (and player
            // 1's pad is not handed to it).
            for (int i = 0; i < np; i++) if (pads[i] == g_p2Sticky) return pads[i];
            return NULL;
        }
        return np == 1 ? kbd : NULL;
    }
}

static int EnsurePc2(int carIndex)
{
    if (!g_pc2) {
        uint8_t *mem = (uint8_t *)VirtualAlloc(NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!mem) return 0;
        ((PFN_Ctor)Ptr(RVA_PLAYER_CTOR))(mem);
        // carry over player 1's driving options (gearbox mode and the like)
        uint8_t *pc1 = NULL;
        for (int i = 0; i < 24 && !pc1; i++)
            pc1 = (uint8_t *)Rd<void *>((uint8_t *)Ptr(RVA_PLAYERCONTROLS) + 8 * i, NULL);
        if (pc1 && Readable(pc1, 0xD0)) {
            memcpy(mem + 0x44, pc1 + 0x44, 4);
            memcpy(mem + 0x30, pc1 + 0x30, 8);
        }
        g_pc2 = mem;
        Logf("p2: created PlayerControl %p (base controller %p, template %p)",
             mem, *Field(mem, PLAYERCTL_BASE), pc1);
    }
    uint8_t *base = (uint8_t *)*Field(g_pc2, PLAYERCTL_BASE);
    if (!Readable(base, 0x38)) return 0;
    *(int *)(base + BASECTL_CAR_INDEX) = carIndex;
    return 1;
}

// Hides input devices from the game for the duration of one call by clearing
// their "connected" flag: either everything except `only`, or just `hide`.
struct DeviceMask { void *ctl[12]; int saved[12]; };
static void MaskDevices(DeviceMask *m, void *only, void *hide)
{
    for (int i = 0; i < 12; i++) {
        m->ctl[i] = InputCtl(i); m->saved[i] = -1;
        if (!m->ctl[i] || !Readable(m->ctl[i], INPUTCTL_CONNECTED + 4)) { m->ctl[i] = NULL; continue; }
        int *conn = (int *)((uint8_t *)m->ctl[i] + INPUTCTL_CONNECTED);
        if ((only && m->ctl[i] != only) || (hide && m->ctl[i] == hide)) { m->saved[i] = *conn; *conn = 0; }
    }
}
static void UnmaskDevices(DeviceMask *m)
{
    for (int i = 0; i < 12; i++)
        if (m->ctl[i] && m->saved[i] != -1) *(int *)((uint8_t *)m->ctl[i] + INPUTCTL_CONNECTED) = m->saved[i];
}
static void RunWithDevices(void *pc, void *frame, void *only, void *hide)
{
    DeviceMask m;
    MaskDevices(&m, only, hide);
    o_PlayerUpdate(pc, frame);
    UnmaskDevices(&m);
}

static int P2CarIndex(void)
{
    if (!g_split || !g_p2Drives) return -1;
    return IndexOfCar(g_carB);
}

// Player 1's update, called by the game: hide player 2's device from it.
static void __fastcall h_PlayerUpdate(void *pc, void *frame)
{
    void *dev = (P2CarIndex() >= 0) ? SelectP2Device() : NULL;
    if (dev) TIMED(t_player1, RunWithDevices(pc, frame, NULL, dev));
    else     TIMED(t_player1, o_PlayerUpdate(pc, frame));
}

// Unlike steering and throttle, which the AI only stores in its controller
// until Apply, SetGear shifts the car's gearbox the moment it is called. The
// AI keeps running for player 2's car, and when it decides the car is stuck
// (after a crash, say) it selects reverse - underneath the player, who can then
// only go backwards. So gear changes from that car's AI controller are dropped.
static void __fastcall h_SetGear(void *ctl, int gear, int how)
{
    if (ctl && ctl == g_mutedAiCtl) { InterlockedIncrement(&g_aiShiftsBlocked); return; }
    o_SetGear(ctl, gear, how);
}

// Every car's controller passes through here once per tick. When it is the AI
// controller of player 2's car, run player 2's PlayerControl in its place.
static void PromoteP2Sounds(int b);
static int PartFlags(int car);
static void __fastcall h_Apply(void *ctl, void *frame)
{
    int b = P2CarIndex();
    if (b >= 0 && b < 24 &&
        ctl == Rd<void *>((uint8_t *)Ptr(RVA_CONTROLLERS) + 8 * b, NULL)) {
        void *dev = SelectP2Device();
        if (dev != g_p2DevLogged || b != g_p2CarLogged) {
            g_p2DevLogged = dev; g_p2CarLogged = b;
            if (dev) Logf("p2: driving car[%d] with input device %p (type %d)", b, dev,
                          Rd<int>((uint8_t *)dev + INPUTCTL_TYPE, -1));
            else     Logf("p2: no input device for player 2, the AI keeps driving car[%d]", b);
        }
        if (dev && EnsurePc2(b)) {
            // The game takes a wrecked car's controls away by flagging its
            // controller. Player 2 drives through a controller of their own,
            // which the game does not know, so the flag is carried over.
            uint8_t *own = (uint8_t *)*Field(g_pc2, PLAYERCTL_BASE);
            unsigned char blocked = Rd<unsigned char>((uint8_t *)ctl + BASECTL_BLOCKED, 0) != 0;
            if (own[BASECTL_BLOCKED] != blocked) {
                own[BASECTL_BLOCKED] = blocked;
                static int lines = 0;
                if (lines < 40) { lines++; Logf("p2: the game has %s the controls of car[%d] (participant flags 0x%X)",
                                                blocked ? "taken away" : "given back", b, PartFlags(b)); }
            }
            if (Racing()) g_p2DroveRace = 1;
            g_mutedAiCtl = ctl;
            g_p2ApplyTick = GetTickCount64();
            PromoteP2Sounds(b);
            TIMED(t_apply2, RunWithDevices(g_pc2, frame, dev, NULL));
            return;
        }
        g_mutedAiCtl = NULL;
    }
    if (ctl == g_mutedAiCtl) g_mutedAiCtl = NULL;      // that car is back in the AI's hands
    o_Apply(ctl, frame);
}

// ---- player 2 HUD ---------------------------------------------------------
// The HUD and the damage meter are script modules compiled into the exe. They
// find "my car" by calling the engine's GetLocalPlayerCarIndex. While one of
// those modules is running for a frame that belongs to player 2, that call is
// answered with player 2's car. Nothing else in the game sees the change: the
// override is limited to the HUD module's own call tree on its own thread.
// ---- sound ----------------------------------------------------------------
// The game gives the local player's car two sound objects (EngineSounds and
// SurfaceSounds) and every other car one simple one (EngineSoundsAI), all
// stored per car slot and updated and freed by slot, whoever made them. They
// work from the car alone. So the car player 2 drives gets the player kind,
// built with the game's own constructors and allocator, and its opponent
// sound is destroyed.
//
// The game has one listener, on player 1's camera. A second one is added on
// player 2's camera (the game's Wwise build exports the listener functions),
// so what is near player 2 is heard too.
static uint8_t *P2RenderCam(void)
{
    if (!g_split || !g_vm) return NULL;
    return g_loadedRender == 1 ? (uint8_t *)*Field(g_vm, VM_CAMERAS) : g_ctx[1].cam[0];
}

static void PromoteP2Sounds(int b)
{
    if (!g_cfg.p2Sound || b < 0 || b >= 24) return;
    uint8_t *car = (uint8_t *)CarAt(b);
    if (!car || !Rd<unsigned char>(car + CAR_READY, 0)) return;
    void **eng  = (void **)Ptr(RVA_ENGSOUNDS) + b,  **ai = (void **)Ptr(RVA_ENGSOUNDS_AI) + b;
    void **surf = (void **)Ptr(RVA_SURFSOUNDS) + b, **data = (void **)Ptr(RVA_SURF_DATA) + b;

    // Tyre, brake and landing sounds: the player kind, in addition to whatever engine sound the car has.
    if (!*surf && !*eng && car != g_soundSkipLogged) {
        g_soundSkipLogged = car;                 // one attempt per car
        void *surface = NULL;
        if (Readable(*data, 0x400)) {
            void *mem2 = ((PFN_New)Ptr(RVA_GAME_NEW))(0x90);
            if (mem2) { surface = ((PFN_ObjCtor)Ptr(RVA_SURFSOUNDS_CTOR))(mem2, car); *surf = surface; }
        }
        Logf("sound: car[%d] %s", b, surface ? "now has the player's tyre and brake sounds"
                                             : "cannot have the player's tyre and brake sounds");
    }

    // Player2Sound=2 only: the player's engine sound as well, replacing the
    // opponent engine sound. In the first test this came out silent - most
    // likely the sound bank allows one player engine voice at a time - so it
    // is not the default.
    if (g_cfg.p2Sound < 2 || *eng || !*ai || !Readable(*ai, 0x60)) return;
    void *mem = ((PFN_New)Ptr(RVA_GAME_NEW))(0xC0);
    if (!mem) return;
    void *engine = ((PFN_ObjCtor)Ptr(RVA_ENGSOUNDS_CTOR))(mem, car);
    void *old = *ai;
    *ai  = NULL;
    *eng = engine;
    g_p2EngineObj = engine;
    void **vt = *(void ***)old;
    ((PFN_ObjDtor)vt[0])(old, 1);                // stops it and frees it
    Logf("sound: car[%d] now has the player's engine sounds (%p): started=%d, game object %llu, start event %u",
         b, engine, *((unsigned char *)engine + 0xBC), *(unsigned long long *)((uint8_t *)engine + 0x10),
         *(unsigned *)((uint8_t *)engine + 0x7C));
}

static float *Listener0(void)                   // the game's own listener record: pos, front, velocity
{
    void **pp = (void **)Rd<void *>(Ptr(RVA_AUDIO_PTR), NULL);
    uint8_t *mgr = pp ? (uint8_t *)Rd<void *>(pp, NULL) : NULL;
    float *tab = mgr ? (float *)Rd<void *>(mgr + 0x50, NULL) : NULL;
    return Readable(tab, 9 * sizeof(float)) ? tab : NULL;
}

// Player 2's engine sound works out a Doppler shift against the game's
// listener, which rides with player 1. For its update the listener record
// reads as player 2's own camera moving with player 2's car.
static void __fastcall h_EngSoundsUpdate(void *obj, void *frame)
{
    int b = g_split ? P2CarIndex() : -1;
    uint8_t *cam = (b >= 0 && b < 24 && obj == g_p2EngineObj && obj == Rd<void *>((void **)Ptr(RVA_ENGSOUNDS) + b, NULL))
                   ? P2RenderCam() : NULL;
    float *l0 = cam ? Listener0() : NULL;
    uint8_t *car = cam ? (uint8_t *)CarAt(b) : NULL;
    if (!l0 || !car || !Readable(car + CAR_VELOCITY, 12)) { o_EngSoundsUpdate(obj, frame); return; }
    float saved[9];
    memcpy(saved, l0, sizeof(saved));
    memcpy(l0,     cam + 0x40, 12);              // position
    memcpy(l0 + 3, cam + 0x30, 12);              // facing
    memcpy(l0 + 6, car + CAR_VELOCITY, 12);
    o_EngSoundsUpdate(obj, frame);
    memcpy(l0, saved, sizeof(saved));
}

// The opponent engine sound, which player 2's car keeps by default, works
// out its Doppler shift and its front/back "cone" against the game's listener
// and the view manager's camera - both player 1's. For player 2's own car
// they read as player 2's camera, so the engine does not change pitch as the
// two cars move apart.
static void __fastcall h_EngSoundsAIUpdate(void *obj, void *frame)
{
    int b = (g_split && g_cfg.p2Sound && GetTickCount64() - g_p2ApplyTick < 500) ? P2CarIndex() : -1;
    uint8_t *cam = (b >= 0 && b < 24 && obj == Rd<void *>((void **)Ptr(RVA_ENGSOUNDS_AI) + b, NULL)) ? P2RenderCam() : NULL;
    float *l0 = cam ? Listener0() : NULL;
    uint8_t *car = cam ? (uint8_t *)CarAt(b) : NULL;
    if (!l0 || !car || !g_ctrl2 || !g_vm || !Readable(car + CAR_VELOCITY, 12)) { o_EngSoundsAIUpdate(obj, frame); return; }
    float saved[9];
    memcpy(saved, l0, sizeof(saved));
    memcpy(l0,     cam + 0x40, 12);
    memcpy(l0 + 3, cam + 0x30, 12);
    memcpy(l0 + 6, car + CAR_VELOCITY, 12);
    void *save30 = *Field(g_vm, VM_ACTIVE_CONTROLLER);
    *Field(g_vm, VM_ACTIVE_CONTROLLER) = g_ctrl2;
    o_EngSoundsAIUpdate(obj, frame);
    *Field(g_vm, VM_ACTIVE_CONTROLLER) = save30;
    memcpy(l0, saved, sizeof(saved));
}

static void UpdateListener2(void)               // once per frame
{
    uint8_t *cam = (g_cfg.p2Listener && g_split && Racing()) ? P2RenderCam() : NULL;
    if (!cam) {
        if (g_listener2) {
            ((PFN_AkId)Ptr(RVA_AK_DEL_LISTENER))(LISTENER2_ID);
            ((PFN_AkId)Ptr(RVA_AK_UNREGISTER))(LISTENER2_ID);
            g_listener2 = 0;
            Logf("sound: second listener removed");
        }
        return;
    }
    if (!g_listener2) {
        int r1 = ((PFN_AkReg)Ptr(RVA_AK_REGISTER))(LISTENER2_ID, "Listener1");
        int r2 = ((PFN_AkId)Ptr(RVA_AK_ADD_LISTENER))(LISTENER2_ID);
        g_listener2 = 1;
        Logf("sound: second listener on player 2's camera (register=%d, add=%d; 1 means ok)", r1, r2);
    }
    // Player 2's sounds went quiet after pausing (25 Nov). Nothing in the log
    // says why; the likeliest is the game setting its listeners afresh on
    // resume, which would leave this one out. Adding it again is harmless when
    // it is still there, so it is added again after every resume and every
    // five seconds.
    {
        static ULONGLONG last = 0;
        ULONGLONG nowMs = GetTickCount64();
        if (g_relisten || nowMs - last > 5000) {
            if (g_relisten) { static int lines = 0; if (lines < 10) { lines++; Logf("sound: second listener added again after a pause"); } }
            g_relisten = 0; last = nowMs;
            ((PFN_AkId)Ptr(RVA_AK_ADD_LISTENER))(LISTENER2_ID);
        }
    }
    float t[9];                                  // AkTransform: front, top, position
    memcpy(t,     cam + 0x30, 12);
    memcpy(t + 3, cam + 0x20, 12);
    memcpy(t + 6, cam + 0x40, 12);
    ((PFN_AkPos)Ptr(RVA_AK_SET_POSITION))(LISTENER2_ID, t);
}

// ---- player 2 rumble ------------------------------------------------------
// Once per frame the game runs a loop (phase 6 of 0x2CF9F0) that calls
// PlayerControl::UpdateRumble for the local player's PlayerControl only.
// Player 2's PlayerControl is not in the game's table, so it gets its call
// here. The rumble routine itself works from the car and the device it is
// handed and has no notion of "the local player".
static int IsInputDevice(void *dev)
{
    if (!dev) return 0;
    for (int i = 0; i < 12; i++) if (InputCtl(i) == dev) return 1;
    return 0;
}

static void StopP2Rumble(void)
{
    void *dev = g_rumbleDev;
    g_rumbleDev = NULL;
    if (!IsInputDevice(dev) || VtRva(dev) != RVA_VT_XINPUT) return;
    void **vt = *(void ***)dev;
    ((PFN_DevReset)vt[2])(dev);              // the pad's own "vibration off"
}

static void __fastcall h_FramePhase(int phase, void *frame)
{
    o_FramePhase(phase, frame);
    if (phase != 6 || !g_split || !g_cfg.p2Rumble || !g_pc2) return;
    ULONGLONG now = GetTickCount64();
    if (now - g_p2ApplyTick > 200) return;                   // player 2 is not driving right now
    int b = P2CarIndex();
    uint8_t *car = b >= 0 ? (uint8_t *)CarAt(b) : NULL;
    void *dev = SelectP2Device();
    if (!car || !dev || !Connected(dev) || VtRva(dev) != RVA_VT_XINPUT) return;
    // what the rumble routine dereferences on the car
    void *data = Rd<void *>(car + CAR_RUMBLE_DATA, NULL), *wheels = Rd<void *>(car + CAR_WHEELS, NULL);
    if (!Readable(data, 0x80) || !Readable(wheels, 0x2988) || !Readable(dev, 0x1900)) {
        static int said = 0;
        if (!said) { said = 1; Logf("p2: rumble skipped, car[%d] data %p / wheels %p not readable", b, data, wheels); }
        return;
    }

    // The pad carries the vibration strength setting (+0x184) and a
    // vibration-enabled flag (+0x1898). If the game only filled those in on
    // player 1's pad, player 2's takes the same values.
    uint8_t *d2 = (uint8_t *)dev, *d1 = NULL;
    for (int i = 0; i < 12 && !d1; i++) {
        void *c = InputCtl(i);
        if (c && c != dev && Connected(c) && VtRva(c) == RVA_VT_XINPUT) d1 = (uint8_t *)c;
    }
    static void *described = NULL;
    if (described != dev) {
        described = dev;
        Logf("p2: rumble goes to input device %p: has-rumble=%d ready=%d strength=%d enabled=%d profile=%d "
             "(player 1's pad %p: strength=%d enabled=%d)", dev,
             *(int *)(d2 + 0x130), *(int *)(d2 + 0x138), *(int *)(d2 + PAD_VIB_STRENGTH),
             *(int *)(d2 + PAD_VIB_ENABLED), *(int *)(d2 + 0x140), d1,
             d1 ? *(int *)(d1 + PAD_VIB_STRENGTH) : -1, d1 ? *(int *)(d1 + PAD_VIB_ENABLED) : -1);
    }
    if (d1) {
        if (*(int *)(d2 + PAD_VIB_STRENGTH) <= 0 && *(int *)(d1 + PAD_VIB_STRENGTH) > 0)
            *(int *)(d2 + PAD_VIB_STRENGTH) = *(int *)(d1 + PAD_VIB_STRENGTH);
        if (*(int *)(d2 + PAD_VIB_ENABLED) == 0 && *(int *)(d1 + PAD_VIB_ENABLED) != 0)
            *(int *)(d2 + PAD_VIB_ENABLED) = *(int *)(d1 + PAD_VIB_ENABLED);
    }

    void **cur = Field(g_pc2, PLAYERCTL_DEVICE);
    void *saved = *cur;
    *cur = dev;
    ((PFN_VmFn)Ptr(RVA_PLAYER_RUMBLE))(g_pc2, frame);
    *cur = saved;
    g_rumbleDev = dev; g_rumbleTick = now;
}

// ---- player 2 change-view button ------------------------------------------
// The change-view button is handled by the game-flow script: it sees the
// button in an input table that covers every device and calls script API slot
// 0xC60, which steps the view manager's car camera - player 1's. When the
// button is down on player 2's device and on nobody else's, the step goes to
// player 2's camera instead.
static int ActionDown(void *dev, int action)
{
    if (!Connected(dev)) return 0;
    void **vt = *(void ***)dev;
    if (!Readable(vt, 8 * 8) || !vt[7]) return 0;
    return ((PFN_ActionDown)vt[7])(dev, action) != 0;
}

// Which player is holding an input action right now:
// 2 = player 2's device and nobody else's, 1 = some other device, 0 = nobody.
static int WhoHolds(int action)
{
    void *p2dev = (g_split && P2CarIndex() >= 0) ? SelectP2Device() : NULL;
    int p2 = p2dev && ActionDown(p2dev, action);
    for (int i = 0; i < 12; i++) {
        void *c = InputCtl(i);
        if (c && c != p2dev && ActionDown(c, action)) return 1;
    }
    return p2 ? 2 : 0;
}

static void __fastcall h_NextCarCam(int skipRearView)
{
    if (g_split && g_camPerPlayer && g_ctrl2 && g_vm && Rd<int>((uint8_t *)g_vm + VM_MODE, -1) == 0 &&
        WhoHolds(ACTION_CHANGE_CAMERA) == 2) {
        ((PFN_CamNext)Ptr(RVA_CARCAM_NEXT))(g_ctrl2, skipRearView);
        static int logged = 0;
        if (!logged) { logged = 1; Logf("camera: change-view from player 2's device goes to player 2's camera"); }
        return;
    }
    o_NextCarCam(skipRearView);
}

// The same script switches between the car camera and the view manager's
// mode 5 camera on action 0x11 (script API slot 0xD30). There is only one view
// manager mode, and anything but the car camera ends the split, so the press
// is not carried out when it comes from player 2's device. The script flips
// its own "car camera is active" flag right after the call, by re-reading it;
// writing 0 here makes that flip come out as 1, which is the truth.
static void __fastcall h_AltCamera(unsigned char carCameraActive)
{
    if (g_split && g_cfg.p2Buttons && carCameraActive && WhoHolds(ACTION_ALT_CAMERA) == 2) {
        *(unsigned char *)Ptr(RVA_SCRIPT_CARCAM_FLAG) = 0;
        static int logged = 0;
        if (!logged) { logged = 1; Logf("camera: other-camera button from player 2's device ignored while the screen is split"); }
        return;
    }
    o_AltCamera(carCameraActive);
}

// ---- player 2 reset button ------------------------------------------------
// The reset button is handled by the game-flow script as well. On the press
// it asks CanReset(local car) and posts itself a RESET message; the handler,
// at once or after the event's reset delay, calls ResetCar(local car). Both
// take the car index, and the cooldown CanReset applies is kept per car. So
// when the button is held on player 2's device only, both calls are made for
// player 2's car instead.
static int LocalCar(void)
{
    return o_GetLocalCar ? o_GetLocalCar() : ((PFN_GetLocalCar)Ptr(RVA_GET_LOCAL_CAR))();
}
static int P2Playing(void)      // player 2's own control ran within the last half second
{
    return g_split && g_cfg.p2Buttons && g_pc2 && P2CarIndex() >= 0 && GetTickCount64() - g_p2ApplyTick < 500;
}

static int __fastcall h_CanReset(int car)
{
    if (!g_inResetCore && P2Playing() && car == LocalCar()) {
        ULONGLONG now = GetTickCount64();
        int who = WhoHolds(ACTION_RESET);
        if (who == 2)      { g_resetOwner = 2; g_resetStamp = now; g_resetHudOwner = 2; g_resetHudStamp = now; }
        else if (who == 1) { g_resetOwner = 1; g_resetHudOwner = 1; }
        if (g_resetOwner == 2 && now - g_resetStamp < 1500) return o_CanReset(P2CarIndex());
    }
    return o_CanReset(car);
}

static void __fastcall h_ApiResetCar(int car)
{
    if (P2Playing() && car == LocalCar() && g_resetOwner == 2 && GetTickCount64() - g_resetStamp < 1500) {
        g_resetOwner = 0;
        static int logged = 0;
        if (!logged) { logged = 1; Logf("reset: reset button on player 2's device resets car[%d]", P2CarIndex()); }
        o_ApiResetCar(P2CarIndex());
        return;
    }
    o_ApiResetCar(car);
}

// ResetCar checks CanReset itself; that inner call must see the real car.
//
// The warp at the end of a reset (0x2C6820) cuts the camera and plays the
// reset sound only for the car the view manager's camera is following and
// for a car whose driver type (+0xE8) is "local player". For player 2's car
// both are arranged for the length of the reset: the view manager points at
// player 2's camera, and the car reads as locally driven.
static void __fastcall h_ResetCore(int car, unsigned char forced)
{
    uint8_t *carObj = NULL;
    void *save30 = NULL, *save38 = NULL;
    int *type = NULL, typeSaved = 0, swapped = 0;
    if (g_split && g_cfg.p2Buttons && g_ctrl2 && g_vm && car >= 0 && car == P2CarIndex() &&
        Rd<int>((uint8_t *)g_vm + VM_MODE, -1) == 0) {
        carObj = (uint8_t *)CarAt(car);
        save30 = *Field(g_vm, VM_ACTIVE_CONTROLLER); save38 = *Field(g_vm, VM_CAR_CAMERA);
        if (save30 != g_ctrl2 && save38 != g_ctrl2) {
            *Field(g_vm, VM_ACTIVE_CONTROLLER) = g_ctrl2;
            *Field(g_vm, VM_CAR_CAMERA)        = g_ctrl2;
            swapped = 1;
        }
        if (carObj && Readable(carObj + CAR_HUD_GAUGE_FLAG, 4) && GetTickCount64() - g_p2ApplyTick < 500) {
            type = (int *)(carObj + CAR_HUD_GAUGE_FLAG); typeSaved = *type; *type = 0;
        }
    }
    g_inResetCore++;
    o_ResetCore(car, forced);
    g_inResetCore--;
    if (type) *type = typeSaved;
    if (swapped) {
        *Field(g_vm, VM_ACTIVE_CONTROLLER) = save30;
        *Field(g_vm, VM_CAR_CAMERA)        = save38;
    }
}

// The AI resets a car it thinks is stuck through its controller. For the car
// player 2 drives that decision is player 2's.
static void __fastcall h_CtlReset(void *ctl)
{
    if (ctl == g_mutedAiCtl && g_cfg.p2Buttons) { InterlockedIncrement(&g_aiResetsBlocked); return; }
    o_CtlReset(ctl);
}

// ---- two players in one event ------------------------------------------------
// The rules script knows one human: the car whose driver type is 0. When that
// car is wrecked, or completes its last lap, it posts FINISH_RACE, and once a
// frame it ends the event when no human is left racing. Player 2's car is an
// AI car to it. So a derby ended for both players when player 1 was wrecked,
// and a race ended when player 1 crossed the line.
//
// With Player2Event on, while both players are racing those questions are
// answered for the pair: a player who is wrecked or home does not end the
// event while the other is still going, and the second one to be wrecked or
// to finish ends it, whichever player that is. A player who crossed the line
// waits at most Player2FinishWait seconds for the other (the game's own
// multiplayer rule is 60); a wrecked player waits as long as it takes.
// Tournament events are left alone.
//
// Results and career progress are worked out for the car
// GetLocalPlayerCarIndex() names: at FINISH_RACE the script looks that car up
// in the standings and hands the entry to the career code. When player 2 did
// better than player 1, those lookups - and only those, picked out by return
// address - are answered with player 2's car.
static int PartFlags(int car)
{
    void **pp = (void **)Ptr(RVA_PARTICIPANTS);
    void **p  = (void **)Rd<void *>(pp, NULL);
    uint8_t *tab = p ? (uint8_t *)Rd<void *>(p, NULL) : NULL;
    if (car < 0 || car >= 24 || !tab) return 0;
    return Rd<int>(tab + (size_t)car * 0x110 + 0x20, 0);
}
static uint8_t *PartEntry(int car)      // that car's entry in the rules data (0x110 bytes), or NULL
{
    void **pp = (void **)Ptr(RVA_PARTICIPANTS);
    void **p  = (void **)Rd<void *>(pp, NULL);
    uint8_t *tab = p ? (uint8_t *)Rd<void *>(p, NULL) : NULL;
    if (car < 0 || car >= 24 || !tab) return NULL;
    uint8_t *e = tab + (size_t)car * 0x110;
    return Readable(e, 0x110) ? e : NULL;
}

static int SplitPair(int *a, int *b)    // both players' cars, while two people are racing
{
    if (!g_split || !g_p2DroveRace) return 0;
    *a = LocalCar();
    *b = P2CarIndex();
    return *a >= 0 && *a < 24 && *b >= 0 && *b < 24 && *a != *b;
}

static void TrackFinish(void)          // once per frame
{
    int racing = Racing();
    if (racing && !g_raceWas) {         // a new race: forget the last one
        g_doneTick[0] = g_doneTick[1] = 0; g_doneOut[0] = g_doneOut[1] = 0;
        g_seenRacing[0] = g_seenRacing[1] = 0;
        g_p2DroveRace = 0; g_creditOn = 0; g_creditCar = -1; g_tachCar = -1;
        g_waitMs = 0; g_waitLast = 0; g_waitLogged = 0; g_holdLines = 0;
    }
    g_raceWas = racing;
    int car[2];
    if (!racing || !SplitPair(&car[0], &car[1])) return;
    for (int p = 0; p < 2; p++) {
        int f = PartFlags(car[p]);
        if (g_doneTick[p]) {
            if (f & PART_FINISHED) continue;
            // The flag is gone again: the race was restarted, or the car was put back in (respawn).
            g_doneTick[p] = 0; g_doneOut[p] = 0; g_creditOn = 0;
            g_waitMs = 0; g_waitLast = 0; g_waitLogged = 0; g_holdLines = 0;
            Logf("finish: player %d's car[%d] is racing again", p + 1, car[p]);
        }
        if (!(f & PART_FINISHED)) { g_seenRacing[p] = 1; continue; }
        if (!g_seenRacing[p]) continue;      // flagged before it was ever seen racing: not a result
        g_doneTick[p] = GetTickCount64();
        g_doneOut[p]  = (f & PART_OUT) != 0;
        int of = PartFlags(car[p ^ 1]);
        Logf("finish: player %d's car[%d] is %s (flags 0x%X); player %d's car[%d] %s (flags 0x%X)",
             p + 1, car[p], g_doneOut[p] ? "wrecked or out" : "home", f, (p ^ 1) + 1, car[p ^ 1],
             (of & PART_FINISHED) ? "was done before" : "is still racing", of);
    }
}

// Whether player 2's result is the better one. A player who is home beats one
// who is wrecked; of two who are home the earlier wins; of two who are wrecked
// the later one lasted longer. A flag raised in the very frame the event ends
// may not have been seen by TrackFinish yet, which every case below allows for.
static int P2Ahead(void)
{
    if (!g_cfg.p2WinCounts || !g_p2DroveRace) return 0;
    ULONGLONG t1 = g_doneTick[0], t2 = g_doneTick[1];
    int out1 = g_doneOut[0], out2 = g_doneOut[1];
    // TrackFinish looks once a frame. When the wreck that ends the event and
    // the end itself fall in the same tick - a derby down to the two players,
    // player 1 wrecked, player 2 the last one standing - it has seen neither
    // yet, and the result went to player 1 ("wrecked" for both, 25 Nov). So
    // flags it has not caught up with are read here, as of now.
    int a, b;
    if (SplitPair(&a, &b)) {
        ULONGLONG now = GetTickCount64();
        int fa = PartFlags(a), fb = PartFlags(b);
        if (!t1 && (fa & PART_FINISHED) && g_seenRacing[0]) { t1 = now; out1 = (fa & PART_OUT) != 0; }
        if (!t2 && (fb & PART_FINISHED) && g_seenRacing[1]) { t2 = now; out2 = (fb & PART_OUT) != 0; }
    }
    if (!t2)  return g_cfg.p2Event && t1 && out1;    // player 2 is still going (or was only just done)
    if (out2) return t1 && out1 && t1 < t2;
    return !t1 || out1 || t2 < t1;
}

static int CreditCar(void)             // car the rules script should take for the local one, or -1
{
    int a, b;
    if (!SplitPair(&a, &b) || !P2Ahead()) return -1;
    if (!(PartFlags(a) & PART_FINISHED)) return -1;           // not before player 1's own event is over
    if (!g_creditOn) {
        g_creditOn = 1; g_creditCar = b;
        Logf("finish: player 2 did better than player 1; the rules script is given player 2's result (car[%d])", b);
    }
    return b;
}

static uintptr_t __fastcall h_RulesEntry(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d,
                                         uintptr_t e, uintptr_t f, uintptr_t g, uintptr_t h)
{
    g_rulesThread = GetCurrentThreadId();
    if (g_split && Readable((void *)c, 4) && *(unsigned *)c == RULES_MSG_FINISH_RACE) {
        static int lines = 0;
        int pa = LocalCar(), pb = P2CarIndex();
        if (lines < 40) { lines++; Logf("rules: FINISH_RACE (state 0x%X): player 1 car[%d] flags 0x%X, player 2 car[%d] flags 0x%X",
                                        (unsigned)d, pa, PartFlags(pa), pb, PartFlags(pb)); }
    }
    InterlockedIncrement(&g_rulesDepth);
    uintptr_t r = o_RulesEntry(a, b, c, d, e, f, g, h);
    InterlockedDecrement(&g_rulesDepth);
    return r;
}

static int __fastcall h_GetLocalCar(void)
{
    LONG car = g_hudCar;
    DWORD tid = GetCurrentThreadId();
    if (car >= 0 && g_hudThread == tid) return (int)car;
    if (g_rulesDepth > 0 && g_rulesThread == tid && g_split && g_cfg.p2WinCounts) {
        uintptr_t from = (uintptr_t)__builtin_return_address(0) - (uintptr_t)g_base;
        if (from == RVA_RULES_FINISH_PICK || from == RVA_RULES_FINISH_CHECK || from == RVA_RULES_FINISH_WON) {
            int credit = CreditCar();
            if (credit >= 0) return credit;
        }
    }
    return o_GetLocalCar();
}

typedef int           (__fastcall *PFN_CarInt)(int car);
typedef unsigned char (__fastcall *PFN_CarBool)(int car);
static PFN_CarInt  o_DriverType = NULL;
static PFN_CarBool o_IsFinished = NULL;

static int TwoPlayerEvent(int *a, int *b)
{
    return g_cfg.p2Event && g_rulesDepth > 0 && g_rulesThread == GetCurrentThreadId() &&
           !Rd<int>(Ptr(RVA_TOURNAMENT_MODE), 0) && SplitPair(a, b);
}

// "Is this car the human's?", asked by the rules script about a car that was
// just wrecked or has just completed its last lap.
static int __fastcall h_DriverType(int car)
{
    int r = o_DriverType(car);
    uintptr_t from = (uintptr_t)__builtin_return_address(0) - (uintptr_t)g_base;
    if (from != RVA_RULES_WRECK_HUMAN && from != RVA_RULES_LMS_HUMAN && from != RVA_RULES_LAP_HUMAN) return r;
    int a, b;
    if (!TwoPlayerEvent(&a, &b)) return r;
    const char *what = from == RVA_RULES_LAP_HUMAN ? "has completed the last lap" : "is wrecked";
    if (car == a && r == 0 && !(PartFlags(b) & PART_FINISHED)) {
        if (g_holdLines < 12) { g_holdLines++; Logf("rules: player 1's car[%d] %s; player 2 (car[%d], flags 0x%X) is still racing, "
                                                    "so the event goes on", a, what, b, PartFlags(b)); }
        return 1;
    }
    if (car == b && r != 0 && (PartFlags(a) & PART_FINISHED)) {
        if (g_holdLines < 12) { g_holdLines++; Logf("rules: player 2's car[%d] %s and player 1 (car[%d], flags 0x%X) was done already; "
                                                    "this ends the event", b, what, a, PartFlags(a)); }
        return 0;
    }
    return r;
}

// "Is this human finished?", asked once a frame; when no human is left the
// script lets the clock run out and the event ends.
static unsigned char __fastcall h_IsFinished(int car)
{
    unsigned char r = o_IsFinished(car);
    if (!r) return r;
    uintptr_t from = (uintptr_t)__builtin_return_address(0) - (uintptr_t)g_base;
    if (from != RVA_RULES_HUMANS_DONE) return r;
    int a, b;
    if (!TwoPlayerEvent(&a, &b) || car != a || (PartFlags(b) & PART_FINISHED)) return r;
    if (PartFlags(a) & PART_OUT) return 0;                    // wrecked: wait for player 2 as long as it takes
    ULONGLONG now = GetTickCount64();                         // home: player 2 has Player2FinishWait seconds
    if (g_waitLast) { ULONGLONG dt = now - g_waitLast; g_waitMs += dt > 100 ? 100 : dt; }   // a pause does not count
    g_waitLast = now;
    if (g_waitMs < (ULONGLONG)g_cfg.p2FinishWait * 1000) return 0;
    if (!g_waitLogged) {
        g_waitLogged = 1;
        Logf("rules: player 2 did not reach the line within %d s of player 1; the event ends", g_cfg.p2FinishWait);
    }
    return r;
}

// ---- rev counter dial per player ------------------------------------------
// The dial (which numbers it shows, where the red line sits) is fitted to one
// car when the HUD is shown. When the two cars have different rev ranges it
// is re-fitted at the start of each player's HUD pass.
static int RevBucket(int car)
{
    if (car < 0 || !CarAt(car)) return -1;
    float v = ((PFN_CarFloat)Ptr(RVA_CAR_MAX_REVS))(car);
    int k = (int)(v / 1000.0f);
    return k < 4 ? 4 : (k > 9 ? 9 : k);
}
// ---- equal cars -------------------------------------------------------------
// Player 2 drives a car the game made for an AI driver. The game treats such a
// car differently from the player's in ways that change how it performs:
//  - the AI writes an engine torque multiplier (at most 1) into its car every
//    tick, to match it to the player's performance points and to rubber-band;
//  - the AI writes an extra sideways tyre force into its car every tick;
//  - damage to parts 2-5 (the wheels) has no effect on an AI car's steering;
//  - the car is in the "AI car" collision class, which pairs differently with
//    the player's class than two player cars do;
//  - its configuration uses the AI's ABS, traction control and stability
//    parts, and the AI set's own parts, not the player's.
// With Player2EqualCar on, the first four are neutralised for whichever car
// player 2 is driving. With Player2EqualCar=2 the car in player 2's slot is
// also created from player 1's own car: same vehicle, parts, paint job, damage
// mode and assists, built the way the player's car is built.
typedef int   (__fastcall *PFN_CreateCar)(uint8_t *params);
typedef void  (__fastcall *PFN_CarVoid)(uint8_t *car);
typedef void  (__fastcall *PFN_AiCarFloat)(int car, float v);
typedef float (__fastcall *PFN_MechEffect)(uint8_t *dmg, int part);
typedef void  (__fastcall *PFN_CarTick)(uint8_t *car, void *arg);
typedef int   (__fastcall *PFN_ResLoad)(const char *name, int type);
static PFN_CreateCar  o_CreateCar = NULL;
static PFN_CarVoid    o_BuildConfig = NULL;
static PFN_AiCarFloat o_AiSetTorque = NULL, o_AiSetGrip = NULL;
static PFN_MechEffect o_MechEffect = NULL;
static PFN_CarTick    o_CarTick = NULL;

static volatile LONG  g_eqIdx = -1;          // the car player 2 is driving right now, or -1
static uint8_t *volatile g_eqCar = NULL;
static uint8_t *volatile g_eqClassCar = NULL;   // car whose sub-bodies were moved to the player class
static uint8_t  g_p1Params[PARAMS_SIZE];
static ULONGLONG g_p1ParamsTick = 0;
static int      g_p1Slot = -1;
static volatile LONG g_eqBuildSlot = -1;     // slot of the car built as a copy of player 1's
static float    g_aiTorqueMin = 2.0f, g_aiGripMax = -1.0f;
static volatile LONG g_aiTorqueCalls = 0;

static void EqualTrack(void)                 // once a tick, on the main thread
{
    int idx = g_cfg.p2EqualCar ? P2CarIndex() : -1;
    uint8_t *car = idx >= 0 ? (uint8_t *)CarAt(idx) : NULL;
    if (!car) idx = -1;
    g_eqCar = car;
    InterlockedExchange(&g_eqIdx, idx);
}

static void __fastcall h_AiSetTorque(int car, float v)
{
    if (car >= 0 && car == g_eqIdx) {
        InterlockedIncrement(&g_aiTorqueCalls);
        if (v < g_aiTorqueMin) g_aiTorqueMin = v;
        v = 1.0f;
    }
    o_AiSetTorque(car, v);
}
static void __fastcall h_AiSetGrip(int car, float v)
{
    if (car >= 0 && car == g_eqIdx) {
        if (v > g_aiGripMax) g_aiGripMax = v;
        v = 0.0f;
    }
    o_AiSetGrip(car, v);
}

// The game's function, minus its "AI car, parts 2-5: no effect" exit. Used for
// player 2's car only; every other call goes to the game's own.
static float __fastcall h_MechEffect(uint8_t *dmg, int part)
{
    if (part < 2 || part > 5 || !dmg || *(uint8_t **)(dmg + 0x550) != g_eqCar || !g_eqCar)
        return o_MechEffect(dmg, part);
    uint8_t *mgr = *(uint8_t **)Ptr(RVA_RES_MGR_PTR);
    int hScale = *(int *)(dmg + 0x54C), hParts = *(int *)(dmg + 0x548);
    if (!mgr || hScale <= 0 || hScale >= RES_ENTRY_COUNT || hParts <= 0 || hParts >= RES_ENTRY_COUNT)
        return o_MechEffect(dmg, part);
    uint8_t *scales = *(uint8_t **)(mgr + RES_ENTRIES + (size_t)hScale * RES_ENTRY_SIZE + RES_ENTRY_DATA);
    uint8_t *parts  = *(uint8_t **)(mgr + RES_ENTRIES + (size_t)hParts * RES_ENTRY_SIZE + RES_ENTRY_DATA);
    if (!scales || !parts) return o_MechEffect(dmg, part);
    float scale = 1.0f;
    uint8_t *a = *(uint8_t **)scales;                        // { int part; float scale; }
    for (int i = 0, n = *(int *)(scales + 8); a && i < n; i++)
        if (*(int *)(a + i * 8) == part) { scale = *(float *)(a + i * 8 + 4); break; }
    uint8_t *b = *(uint8_t **)parts;                         // { int part; int index; float threshold; ... } 0x14 each
    for (int i = 0, n = *(int *)(parts + 8); b && i < n; i++) {
        uint8_t *e = b + i * 0x14;
        if (*(int *)e != part) continue;
        float lo = *(float *)(e + 8);
        float v = *(float *)(dmg + ((size_t)(*(int *)(e + 4)) + 0x2D) * 0x20);
        float r = (v - lo) / (1.0f - lo);
        if (!(r > 0.0f)) r = 0.0f;
        if (r > 1.0f) r = 1.0f;
        return r * scale;
    }
    return 0.0f;
}

static void __fastcall h_CarTick(uint8_t *car, void *arg)
{
    o_CarTick(car, arg);
    if (car && car == g_eqCar) {
        uint8_t *c = car + CAR_CLASS;
        if (*c >= 5 && *c <= 12 && ((*c - 5) & 2)) *c -= 2;
        for (int i = 0; i < 4; i++) {
            c = car + kCarBodyClass[i];
            if (*c >= 5 && *c <= 12 && ((*c - 5) & 2)) *c -= 2;
        }
        g_eqClassCar = car;
    } else if (car && car == g_eqClassCar) {         // back in the AI's hands: the main body resets itself each tick
        g_eqClassCar = NULL;
        if (*(int *)(car + CAR_HUD_GAUGE_FLAG) == 1)
            for (int i = 0; i < 4; i++) {
                uint8_t *c = car + kCarBodyClass[i];
                if (*c >= 5 && *c <= 10 && !((*c - 5) & 2)) *c += 2;
            }
    }
}

// Controllers as Windows sees them. The game's own device list is no use while
// a race loads: outside a race it keeps only one pad marked as connected (the
// log of 23 Nov shows the second one at connected=0 until the race is
// running), and the car is created during the load.
static int PhysicalPads(void)
{
    typedef DWORD (WINAPI *PFN_XGetState)(DWORD, void *);
    static PFN_XGetState fn = NULL;
    static int tried = 0;
    if (!tried) {
        tried = 1;
        static const char *names[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
        for (int pass = 0; pass < 2 && !fn; pass++)          // one the game has loaded first
            for (int i = 0; i < 3 && !fn; i++) {
                HMODULE h = pass ? LoadLibraryA(names[i]) : GetModuleHandleA(names[i]);
                if (h) fn = (PFN_XGetState)(void *)GetProcAddress(h, "XInputGetState");
            }
    }
    if (!fn) return -1;
    int n = 0;
    for (DWORD i = 0; i < 4; i++) { unsigned char state[64]; if (fn(i, state) == 0) n++; }
    return n;
}
// Buttons held on one XInput pad (XINPUT_GAMEPAD bits), or 0.
static int PadButtons(int slot)
{
    typedef DWORD (WINAPI *PFN_XGetState)(DWORD, void *);
    static PFN_XGetState fn = NULL;
    static int tried = 0;
    if (!tried) {
        tried = 1;
        static const char *names[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
        for (int pass = 0; pass < 2 && !fn; pass++)
            for (int i = 0; i < 3 && !fn; i++) {
                HMODULE h = pass ? LoadLibraryA(names[i]) : GetModuleHandleA(names[i]);
                if (h) fn = (PFN_XGetState)(void *)GetProcAddress(h, "XInputGetState");
            }
    }
    if (!fn || slot < 0 || slot > 3) return 0;
    unsigned char state[64] = {0};
    if (fn((DWORD)slot, state) != 0) return 0;
    return *(unsigned short *)(state + 4);
}
static int EqualBuildWanted(void)
{
    return g_cfg.p2EqualCar >= 2 && g_wantSplit && g_cfg.split != 0 && g_p2Drives &&
           (g_cfg.split == 2 || PadCount() >= 2 || PhysicalPads() >= 2);
}

// ---- player 2's paint ---------------------------------------------------------
// A car's colours (0x377590): the paint part gives the base colour (data+0x14,
// 0xAARRGGBB), the livery three more (+0x10, +0x14, +0x18), and a "custom
// colours" block the car points at (car+0xAACF08, from CarParams+0x70) replaces
// the base (flag 1) and the three livery colours (flag 2) with HSV values:
// hue in degrees, saturation 0-1, value 0-0.9. Player 2's copy of player 1's
// car gets player 1's paint and livery with a block of its own in which every
// colour is the opposite of the one player 1's car ends up with.
struct CarColours { unsigned flags; float base[3]; float livery[3][3]; };     // 0x34 bytes, the game's layout
static CarColours g_p2Colours;                   // the car keeps a pointer to it for as long as it lives

typedef int (__fastcall *PFN_ResFind)(void *mgr, const char *name);
static uint8_t *ResData(int handle)
{
    uint8_t *mgr = *(uint8_t **)Ptr(RVA_RES_MGR_PTR);
    if (!mgr || handle <= 0 || handle >= RES_ENTRY_COUNT) return NULL;
    uint8_t *e = mgr + RES_ENTRIES + (size_t)handle * RES_ENTRY_SIZE;
    if (!Readable(e, RES_ENTRY_SIZE) || *(int *)e != handle) return NULL;
    return *(uint8_t **)(e + RES_ENTRY_DATA);
}
static void ArgbToHsv(unsigned c, float *hsv)
{
    float r = ((c >> 16) & 0xFF) / 255.0f, g = ((c >> 8) & 0xFF) / 255.0f, b = (c & 0xFF) / 255.0f;
    float mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b), d = mx - mn;
    float h = 0;
    if (d > 0.0001f) {
        if (mx == r)      h = 60.0f * ((g - b) / d);
        else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
        else              h = 60.0f * ((r - g) / d + 4.0f);
        if (h < 0) h += 360.0f;
    }
    hsv[0] = h; hsv[1] = mx > 0.0001f ? d / mx : 0.0f; hsv[2] = mx;
}
// The opposite of a colour, as something a person would call opposite: the hue
// across the wheel; white for black and black for white where there is no hue
// to speak of; and a dark colour answered with a bright one, since two dark
// cars look alike whatever their hue.
static void OppositeHsv(const float *in, float *out)
{
    float h = in[0], s = in[1], v = in[2];
    if (v > 0.9f) v = 0.9f;
    if (v < 0) v = 0;
    if (s < 0.15f) {                                 // white, grey, silver, black
        out[0] = h; out[1] = s;
        out[2] = v >= 0.45f ? 0.04f : 0.9f;
        return;
    }
    h += 180.0f; if (h >= 360.0f) h -= 360.0f;
    out[0] = h;
    out[1] = v < 0.3f && s < 0.6f ? 0.6f : s;
    out[2] = v < 0.3f ? 0.85f : v;
}
// What player 1's car is painted in, read the way 0x377590 reads it. Returns 0
// when the car's configuration cannot be followed.
static int P1Colours(uint8_t *p1car, float base[3], float livery[3][3])
{
    uint8_t *cfg = *(uint8_t **)(p1car + CAR_CONFIG);
    if (!Readable(cfg, 0x80)) return 0;
    uint8_t *veh = ResData(*(int *)(cfg + 0x78));
    if (!Readable(veh, 0x2F0)) return 0;
    uint8_t *paintRef = ResData(*(int *)(veh + 0x2C8)), *liv = ResData(*(int *)(veh + 0x2E8));
    if (!Readable(paintRef, 0x20) || !Readable(liv, 0x30)) return 0;
    uint8_t *paint = ResData(*(int *)(paintRef + 0x18));
    uint8_t *over = ResData(*(int *)(liv + 0x28));   // a livery can bring its own paint
    if (Readable(over, 0x30)) paint = over;
    if (!Readable(paint, 0x30)) return 0;
    ArgbToHsv(*(unsigned *)(paint + 0x14), base);
    for (int i = 0; i < 3; i++) ArgbToHsv(*(unsigned *)(liv + 0x10 + 4 * i), livery[i]);
    const CarColours *own = *(const CarColours **)(p1car + CAR_COLOURS);
    if (Readable(own, sizeof(CarColours))) {
        if (own->flags & 1) memcpy(base, own->base, sizeof(float) * 3);
        if (own->flags & 2) memcpy(livery, own->livery, sizeof(float) * 9);
    }
    return 1;
}

static int VehicleIdLen(const char *v)       // the vehicle id is the part before any ':' or '/'
{
    int n = 0;
    while (n < 0x5F && v[n] && v[n] != ':' && v[n] != '/' && v[n] != '\\') n++;
    return n;
}

// The configuration builder decides "player or AI" from car+0xAACDFC alone,
// and nothing else reads that field. For the copy of player 1's car it is set
// to "player", so the car gets the player's ABS, traction control, stability
// control and gearbox settings from the assists block it was given.
static void __fastcall h_BuildConfig(uint8_t *car)
{
    if (car && g_eqBuildSlot >= 0 && *(int *)(car + CAR_SLOT) == g_eqBuildSlot && *(int *)(car + CAR_ASSISTS) > 0)
        *(int *)(car + CAR_CFG_DRIVER) = 0;
    o_BuildConfig(car);
}

static volatile LONG g_p2PaintPending = 0;   // player 2's colours still have to be worked out from player 1's finished car
static ULONGLONG     g_p2PaintSince = 0;

static void NoteP1Params(const uint8_t *params, int slot)     // player 1's car is being made: remember how
{
    memcpy(g_p1Params, params, PARAMS_SIZE);
    g_p1ParamsTick = GetTickCount64();
    g_p1Slot = slot < 0 ? 0 : slot;
    InterlockedExchange(&g_eqBuildSlot, -1);
    InterlockedExchange(&g_p2PaintPending, 0);
    static int lines = 0;
    if (lines < 20) { lines++; Logf("equal: player 1's car is being created for slot %d (\"%.40s\", parts list %p, custom colours %p, "
                                    "paint id %d, livery id %d)", g_p1Slot, (const char *)(params + PARAMS_VEHICLE),
                                    *(void **)(params + PARAMS_PARTS), *(void **)(params + PARAMS_COLOURS),
                                    *(int *)(params + PARAMS_PAINT), *(int *)(params + PARAMS_LIVERY)); }
}

// The player's car goes through the game's background creation, the AI cars
// through the direct one (below), some time later.
typedef unsigned char (__fastcall *PFN_CreateCarBg)(uint8_t *params, unsigned char a, int b, int c, int d);
static PFN_CreateCarBg o_CreateCarBg = NULL;
static unsigned char __fastcall h_CreateCarBg(uint8_t *params, unsigned char a, int b, int c, int d)
{
    if (g_cfg.p2EqualCar && Readable(params, PARAMS_SIZE) && params[PARAMS_IS_PLAYER])
        NoteP1Params(params, *(int *)(params + PARAMS_SLOT));
    return o_CreateCarBg(params, a, b, c, d);
}

static int __fastcall h_CreateCar(uint8_t *params)
{
    if (!params || !g_cfg.p2EqualCar) return o_CreateCar(params);
    int slot = *(int *)(params + PARAMS_SLOT);
    if (slot <= 0) for (slot = 0; slot < 24 && CarAt(slot); slot++) {}     // the game takes the first free of its 24 slots

    if (params[PARAMS_IS_PLAYER]) {                  // player 1's car, made directly
        NoteP1Params(params, slot);
        int r = o_CreateCar(params);
        g_p1Slot = r;
        return r;
    }

    int target = g_cfg.p2Car; if (target == g_p1Slot) target++;
    int known = g_p1Slot >= 0 && g_p1ParamsTick && GetTickCount64() - g_p1ParamsTick < 300000;
    if (slot != target || !EqualBuildWanted() || !known || g_eqBuildSlot >= 0) {
        static int lines = 0;
        if (lines < 30 && slot <= target + 1) {      // for the log: why the car near player 2's slot stays the game's own
            lines++;
            Logf("equal: car for slot %d (player 2's would be %d, player 1's is %d) is left as the game makes it (\"%.40s\"): %s",
                 slot, target, g_p1Slot, (const char *)(params + PARAMS_VEHICLE),
                 slot != target ? "not player 2's slot" :
                 !EqualBuildWanted() ? (PadCount() < 2 && PhysicalPads() < 2 && g_cfg.split != 2
                                            ? "fewer than two controllers were connected when the race loaded"
                                            : "the split or player 2's driving is switched off") :
                 !known ? "how player 1's car is made was not seen (or too long ago)" : "a copy was already made for this race");
        }
        return o_CreateCar(params);
    }

    // Build this car from player 1's: vehicle and settings name, parts list and
    // damage mode, and (Player2Paint) its paint job in the opposite colours.
    // The script's record is put back afterwards; only the car keeps the change.
    uint8_t saved[PARAMS_SIZE];
    memcpy(saved, params, PARAMS_SIZE);
    char was[0x60]; memcpy(was, params + PARAMS_VEHICLE, 0x60); was[0x5F] = 0;
    memcpy(params + PARAMS_VEHICLE, g_p1Params + PARAMS_VEHICLE, 0x60);
    memcpy(params + PARAMS_PARTS,   g_p1Params + PARAMS_PARTS,   8);
    memcpy(params + PARAMS_DAMAGE,  g_p1Params + PARAMS_DAMAGE,  12);

    // Paint. The car gets player 1's paint and livery ids (for the player these
    // are -1: the paint comes with the parts list) and a colours block of the
    // mod's own. What player 1's car ends up painted in can only be read from
    // the finished car, which need not exist yet, so for now the block holds
    // the opposites of whatever custom colours player 1 has set; PaintFinish
    // fills in the rest once both cars are there.
    int painted = 0;
    if (g_cfg.p2Paint) {
        memcpy(params + PARAMS_PAINT, g_p1Params + PARAMS_PAINT, 8);          // paint id and livery id
        memset(&g_p2Colours, 0, sizeof(g_p2Colours));
        const CarColours *own = *(const CarColours **)(g_p1Params + PARAMS_COLOURS);
        if (Readable(own, sizeof(CarColours))) {
            if (own->flags & 1) { OppositeHsv(own->base, g_p2Colours.base); g_p2Colours.flags |= 1; }
            if (own->flags & 2) { for (int i = 0; i < 3; i++) OppositeHsv(own->livery[i], g_p2Colours.livery[i]); g_p2Colours.flags |= 2; }
        }
        if (g_cfg.p2Color >= 0) {                    // Player2Color: a colour of the user's choosing instead
            ArgbToHsv((unsigned)g_cfg.p2Color & 0xFFFFFF, g_p2Colours.base);
            if (g_p2Colours.base[2] > 0.9f) g_p2Colours.base[2] = 0.9f;
            g_p2Colours.flags |= 1;
        }
        *(void **)(params + PARAMS_COLOURS) = &g_p2Colours;
        g_p2PaintSince = GetTickCount64();
        InterlockedExchange(&g_p2PaintPending, 1);
        painted = 1;
    }

    // Its own reference to player 1's assists block, taken by name the way the
    // game loads it; the car releases it when it is destroyed.
    int assists = 0, p1assists = *(int *)(g_p1Params + PARAMS_ASSISTS);
    uint8_t *mgr = *(uint8_t **)Ptr(RVA_RES_MGR_PTR);
    if (*(int *)(params + PARAMS_ASSISTS) == 0 && mgr && p1assists > 0 && p1assists < RES_ENTRY_COUNT) {
        uint8_t *e = mgr + RES_ENTRIES + (size_t)p1assists * RES_ENTRY_SIZE;
        const char *name = (const char *)(e + 0x34);
        if (Readable(e, RES_ENTRY_SIZE) && *(int *)e == p1assists && name[0] && memchr(name, 0, 0x100))
            assists = ((PFN_ResLoad)Ptr(RVA_RES_LOAD))(name, *(int *)Ptr(RVA_ASSISTS_TYPE));
        if (assists > 0) *(int *)(params + PARAMS_ASSISTS) = assists;
    }

    InterlockedExchange(&g_eqBuildSlot, slot);
    int r = o_CreateCar(params);
    memcpy(params + PARAMS_VEHICLE, saved + PARAMS_VEHICLE, PARAMS_SIZE - PARAMS_VEHICLE);
    if (r != slot) InterlockedExchange(&g_eqBuildSlot, r);

    const char *now = (const char *)(g_p1Params + PARAMS_VEHICLE);
    int same = VehicleIdLen(was) == VehicleIdLen(now) && !memcmp(was, now, VehicleIdLen(now));
    Logf("equal: car[%d] was built as a copy of player 1's car (slot %d): vehicle \"%.60s\" (the game's choice was \"%.60s\"%s), "
         "parts list %p, %s, assists handle %d",
         r, g_p1Slot, now, was, same ? ", same model" : ", a different model", *(void **)(g_p1Params + PARAMS_PARTS),
         painted ? "player 1's paint job, colours to follow" : "its own paint", assists);
    return r;
}

// Once both cars are finished: read what player 1's car is painted in, give
// player 2's the opposite of each colour, and ask the game to apply the
// colours again - the request the paint shop makes when a slider moves
// (0x2C1ED0), which the car's next frame update carries out.
static void PaintFinish(void)                // once a tick, on the main thread
{
    if (!g_p2PaintPending) return;
    int b = (int)g_eqBuildSlot, a = LocalCar();
    uint8_t *carA = a >= 0 ? (uint8_t *)CarAt(a) : NULL, *carB = b >= 0 ? (uint8_t *)CarAt(b) : NULL;
    if (!carA || !carB || a == b || !Rd<unsigned char>(carA + CAR_READY, 0) || !Rd<unsigned char>(carB + CAR_READY, 0)) {
        if (GetTickCount64() - g_p2PaintSince > 300000) {
            InterlockedExchange(&g_p2PaintPending, 0);
            Logf("equal: paint: the two cars were never both ready; player 2's car keeps player 1's colours");
        }
        return;
    }
    if (*(void **)(carB + CAR_COLOURS) != (void *)&g_p2Colours) {      // not the car that was made as the copy
        InterlockedExchange(&g_p2PaintPending, 0);
        return;
    }
    if (g_p2PaintPending == 1) {
        float base[3], livery[3][3];
        if (!P1Colours(carA, base, livery)) {
            InterlockedExchange(&g_p2PaintPending, 0);
            Logf("equal: paint: player 1's colours could not be read from the car; player 2's car keeps player 1's colours");
            return;
        }
        OppositeHsv(base, g_p2Colours.base);
        if (g_cfg.p2Color >= 0) {
            ArgbToHsv((unsigned)g_cfg.p2Color & 0xFFFFFF, g_p2Colours.base);
            if (g_p2Colours.base[2] > 0.9f) g_p2Colours.base[2] = 0.9f;
        }
        for (int i = 0; i < 3; i++) OppositeHsv(livery[i], g_p2Colours.livery[i]);
        g_p2Colours.flags = 3;
        InterlockedExchange(&g_p2PaintPending, 2);
        Logf("equal: paint: player 1's car[%d] is hue %.0f sat %.2f val %.2f (livery hues %.0f %.0f %.0f); player 2's car[%d] gets "
             "hue %.0f sat %.2f val %.2f (livery hues %.0f %.0f %.0f)", a, base[0], base[1], base[2],
             livery[0][0], livery[1][0], livery[2][0], b, g_p2Colours.base[0], g_p2Colours.base[1], g_p2Colours.base[2],
             g_p2Colours.livery[0][0], g_p2Colours.livery[1][0], g_p2Colours.livery[2][0]);
    }
    int *pending = (int *)(carB + CAR_REPAINT);
    if (*pending != 0) return;                   // the car has other work queued; ask on the next tick
    *pending = 2;
    InterlockedExchange(&g_p2PaintPending, 0);
}

static void LogCarBuild(const char *who, int idx)
{
    uint8_t *car = (uint8_t *)CarAt(idx);
    if (!car) return;
    const uint8_t *str = car + CAR_VEHICLE_NAME;
    const char *veh = (*(size_t *)(str + 0x18) >= 0x10) ? *(const char **)str : (const char *)str;
    if (!Readable(veh, 1)) veh = "?";
    uint8_t *cfg = *(uint8_t **)(car + CAR_CONFIG);
    float peak = 0, sum = 0, power = 0;
    if (Readable(cfg, 0x1C0)) {
        power = *(float *)(cfg + 0x154);
        float *tq = *(float **)(cfg + 0x1B8);
        if (Readable(tq, 0x200)) for (int i = 0; i < 0x80; i++) { sum += tq[i]; if (tq[i] > peak) peak = tq[i]; }
    }
    uint8_t *parts = *(uint8_t **)(car + CAR_PARTS);
    Logf("equal: %s car[%d] vehicle \"%.40s\" mass %.1f, torque curve peak %.3f sum %.2f, parts power factor %.3f, "
         "%d parts listed, custom colours %p, assists %d, built as %s, collision class %d, torque scale %.3f, grip aid %.3f",
         who, idx, veh, *(float *)(car + CAR_MASS), peak, sum, power,
         Readable(parts, 12) ? *(int *)(parts + 8) : -1, *(void **)(car + CAR_COLOURS), *(int *)(car + CAR_ASSISTS),
         *(int *)(car + CAR_CFG_DRIVER) == 0 ? "player" : "AI", car[CAR_CLASS],
         *(float *)(car + CAR_TORQUE_SCALE), *(float *)(car + CAR_GRIP_AID));
}
static ULONGLONG g_eqCompareAt = 0;          // when to compare the two cars for the log (0 = done)
static void LogEqualStart(void)
{
    if (!g_cfg.p2EqualCar) return;
    LogCarBuild("player 1", IndexOfCar(g_carA));
    LogCarBuild("player 2", IndexOfCar(g_carB));
    g_aiTorqueMin = 2.0f; g_aiGripMax = -1.0f; InterlockedExchange(&g_aiTorqueCalls, 0);
    g_eqCompareAt = GetTickCount64() + 3000;
}
// A few seconds into the race: is player 2's car the same as player 1's in
// everything the game works a car's performance and toughness out from?
//  - the configuration (0x1E0 bytes at car+0xAACE00: mass, gearing, parts'
//    factors, ...), compared value by value, pointers left out;
//  - the engine torque table it points to;
//  - the collision class in effect now (the mod corrects it after every tick);
//  - hit points: the damage tracker's per-car record (0x40 bytes: +4 maximum,
//    from the vehicle's damage_sectors file, +0x38 current).
// And the class and performance index in the rules record (+0x50, +0x54),
// which the game filled in for the AI driver's original car, are set to
// player 1's when the car was built as a copy - they are what the standings
// and results show.
static void LogEqualCompare(void)
{
    if (!g_split || !g_carA || !g_carB) return;          // the split it was meant for is over
    int a = IndexOfCar(g_carA), b = IndexOfCar(g_carB);
    uint8_t *carA = (uint8_t *)CarAt(a), *carB = (uint8_t *)CarAt(b);
    if (a < 0 || b < 0 || !carA || !carB) return;
    if (!Readable(carA + CAR_CONFIG, 8) || !Readable(carB + CAR_CONFIG, 8)) return;
    if (!Rd<unsigned char>(carA + CAR_READY, 0) || !Rd<unsigned char>(carB + CAR_READY, 0)) return;
    uint8_t *cfgA = *(uint8_t **)(carA + CAR_CONFIG), *cfgB = *(uint8_t **)(carB + CAR_CONFIG);
    char diff[400]; int n = 0, differing = 0;
    diff[0] = 0;
    if (Readable(cfgA, 0x1E0) && Readable(cfgB, 0x1E0)) {
        for (int off = 0; off < 0x1E0; off += 4) {
            unsigned va = *(unsigned *)(cfgA + off), vb = *(unsigned *)(cfgB + off);
            if (va == vb) continue;
            // half of a pointer: both cars have their own tables behind these
            int al = off & ~7;
            unsigned long long qa = *(unsigned long long *)(cfgA + al), qb = *(unsigned long long *)(cfgB + al);
            if ((qa >> 32) && (qb >> 32) && !(qa >> 47) && !(qb >> 47) && Readable((void *)qa, 8) && Readable((void *)qb, 8)) continue;
            differing++;
            if (n < (int)sizeof(diff) - 60)
                n += snprintf(diff + n, sizeof(diff) - n, " +0x%X: %g / %g (0x%X / 0x%X)", off,
                              (double)*(float *)(cfgA + off), (double)*(float *)(cfgB + off), va, vb);
        }
    }
    float tqDiff = -1.0f;
    if (Readable(cfgA, 0x1C0) && Readable(cfgB, 0x1C0)) {
        float *ta = *(float **)(cfgA + 0x1B8), *tb = *(float **)(cfgB + 0x1B8);
        if (Readable(ta, 0x200) && Readable(tb, 0x200)) {
            tqDiff = 0;
            for (int i = 0; i < 0x80; i++) { float d = ta[i] - tb[i]; if (d < 0) d = -d; if (d > tqDiff) tqDiff = d; }
        }
    }
    int hpA = -1, hpB = -1; float curA = -1, curB = -1;
    uint8_t *mgr = *(uint8_t **)Ptr(RVA_RES_MGR_PTR);
    uint8_t *tracker = mgr ? ResData(((PFN_ResFind)Ptr(RVA_RES_FIND))(mgr, "damage_tracker")) : NULL;
    if (Readable(tracker, 0x10)) {
        uint8_t *recs = *(uint8_t **)tracker;
        int count = *(int *)(tracker + 8);
        if (a < count && b < count && Readable(recs + (size_t)a * 0x40, 0x40) && Readable(recs + (size_t)b * 0x40, 0x40)) {
            hpA = *(int *)(recs + (size_t)a * 0x40 + 4); curA = *(float *)(recs + (size_t)a * 0x40 + 0x38);
            hpB = *(int *)(recs + (size_t)b * 0x40 + 4); curB = *(float *)(recs + (size_t)b * 0x40 + 0x38);
        }
    }
    uint8_t *recA = PartEntry(a), *recB = PartEntry(b);
    int clsA = recA ? *(int *)(recA + 0x50) : -1, piA = recA ? *(int *)(recA + 0x54) : -1;
    int clsB = recB ? *(int *)(recB + 0x50) : -1, piB = recB ? *(int *)(recB + 0x54) : -1;
    Logf("equal: check: configuration %s%s; torque table max difference %.4f; mass %.1f / %.1f; collision class now %d / %d; "
         "hit points %d (%.0f left) / %d (%.0f left); shown class %d / %d, performance index %d / %d",
         differing ? "differs at" : "identical", differing ? diff : "", tqDiff,
         *(float *)(carA + CAR_MASS), *(float *)(carB + CAR_MASS), carA[CAR_CLASS], carB[CAR_CLASS],
         hpA, curA, hpB, curB, clsA, clsB, piA, piB);
    if (recA && recB && b == (int)g_eqBuildSlot && (clsA != clsB || piA != piB) && clsA >= 0 && clsA < 16 && piA > 0) {
        *(int *)(recB + 0x50) = clsA;
        *(int *)(recB + 0x54) = piA;
        Logf("equal: player 2's entry showed class %d, performance index %d - the figures of the car the game had picked; "
             "set to player 1's (%d, %d)", clsB, piB, clsA, piA);
    }
}

static void LogEqualStats(void)          // once a second while the split runs
{
    if (g_eqCompareAt && GetTickCount64() >= g_eqCompareAt && g_cfg.p2EqualCar) { g_eqCompareAt = 0; LogEqualCompare(); }

    static float lastMin = 2.0f, lastGrip = -1.0f;
    static int lines = 0;
    if (!g_cfg.p2EqualCar || g_eqIdx < 0 || !g_aiTorqueCalls || lines >= 60) return;
    if (g_aiTorqueMin < lastMin - 0.02f || g_aiGripMax > lastGrip + 0.02f || lastMin > 1.5f) {
        lines++;
        lastMin = g_aiTorqueMin; lastGrip = g_aiGripMax;
        Logf("equal: the AI asked for engine torque down to %.0f%% and a grip aid up to %.3f on player 2's car; "
             "both are overridden (100%% and 0)", g_aiTorqueMin * 100.0f, g_aiGripMax < 0 ? 0.0f : g_aiGripMax);
    }
}

// ---- per-player HUD state ---------------------------------------------------
// One HUD is drawn for both players, on alternating frames, with the car it
// believes is "mine" swapped. Everything the script works out again each frame
// comes out right that way. What it keeps between frames does not:
//  - the damage diagram is only recomputed when a "damage changed" message
//    arrives for the HUD's own car; the part states (engine, gearbox, ...) and
//    the health number last shown are remembered;
//  - every notification is an entry in one of five popup queues, drawn and
//    aged for whoever's frame it is - so both players saw all of them;
//  - score popups come from comparing "my car's" record in the rules data
//    (hits, wrecks, lap, ...) with the copy kept from the last frame. On
//    alternating frames that copy was the other player's car;
//  - fastest lap, combo tier, wrong way, "X is out" and the like are tracked in
//    statics of hud::UpdatePlayerEvents (0x87D840).
// Each player has their own copy of exactly those, swapped in before any HUD
// call of theirs. `events` marks the ones that go with Player2Notifications.
struct HudRange { unsigned rva, size; int events; };
static const HudRange kHudState[] = {
    { RVA_HUD_DAMAGE_STATE,  HUD_DAMAGE_STATE_SIZE, 0 },
    { RVA_HUD_HEALTH_STATE,  HUD_HEALTH_STATE_SIZE, 0 },
    { RVA_HUD_HEALTH_CHANGE, 4, 0 },
    { RVA_HUD_POPUP_QUEUES + 0 * HUD_POPUP_QUEUE_SIZE, HUD_POPUP_QUEUE_SIZE, 1 },
    { RVA_HUD_POPUP_QUEUES + 1 * HUD_POPUP_QUEUE_SIZE, HUD_POPUP_QUEUE_SIZE, 1 },
    { RVA_HUD_POPUP_QUEUES + 2 * HUD_POPUP_QUEUE_SIZE, HUD_POPUP_QUEUE_SIZE, 1 },
    { RVA_HUD_POPUP_QUEUES + 3 * HUD_POPUP_QUEUE_SIZE, HUD_POPUP_QUEUE_SIZE, 0 },   // part damage popups
    { RVA_HUD_POPUP_QUEUES + 4 * HUD_POPUP_QUEUE_SIZE, HUD_POPUP_QUEUE_SIZE, 1 },
    { RVA_HUD_POPUP_SUMS,    0x30, 1 },
    { 0x125C934, 4,   1 },     // car that holds the fastest lap
    { 0x19FAE38, 4,   1 },     // ...and its time
    { 0x125D3B4, 4,   1 },     // combo tier last announced
    { 0x125E920, 0xC, 1 },     // wrong way: state, since when, fade
    { 0x19FAE21, 1,   1 },     // reset prompt showing
    { 0x19FAE28, 8,   1 },     // reset prompt: since when
    { 0x19FAE4C, 4,   1 },     // score multiplier shown
    { 0x19FBA58, 0xC, 1 },     // score multiplier: since when, sound played
    { 0x19FBEE8, 4,   1 },     // cars already announced as out
    { 0x19FC23C, 0xC, 1 },     // fades and the time of the last pass
    { 0x19FC250, 4,   1 },
    // Minimap (0x858E80). While the hud's car is slow or stopped the map stops
    // turning with it: the heading is held (0x19FBFC0) on a timer (0x19FBFB4,
    // target 0x19FBFB8) and blended back when the car moves off; 0x19FBFB0,
    // 0x19FBFBC and the byte 0x19FBA7E drive a pulse. Shared between two HUDs
    // these made each player's map hold and blend towards the other player's
    // heading - the drifting, wrongly turned map of 25 Nov, worst in the derby
    // modes where cars stand still a lot.
    { 0x19FBFB0, 0x14, 0 },
    { 0x19FBA7E, 1,    0 },
};
#define HUD_RANGES     (sizeof(kHudState) / sizeof(kHudState[0]))
#define HUD_HIT_BYTES  (24 * 8)
static uint8_t g_hudState[2][0x10000];
static uint8_t g_hudSnap[2][CARDATA_SIZE];
static int     g_hudSnapOk[2] = {0, 0};
static int     g_hudStateOn = 0, g_hudStateOwner = 0;     // owner: whose values the game's statics hold now
static ULONGLONG g_damageRefresh[2];
static double    g_hudFrameAny = 0, g_hudFrameOwn[2] = {0, 0};   // when the last HUD frame update ran: anyone's, each player's
static uint8_t *ResEntry(uint8_t *mgr, int handle, int needRefs);

static int HudRangeOn(size_t i) { return !kHudState[i].events || g_cfg.p2Notify; }
static size_t HudStateBytes(void)
{
    size_t n = g_cfg.p2Notify ? HUD_HIT_BYTES : 0;
    for (size_t i = 0; i < HUD_RANGES; i++) if (HudRangeOn(i)) n += kHudState[i].size;
    return n;
}
static uint8_t *HudBuf(uint8_t *buf, unsigned rva)        // where a static's copy sits in a player's buffer, or NULL
{
    for (size_t i = 0; i < HUD_RANGES; i++) {
        if (!HudRangeOn(i)) continue;
        if (rva >= kHudState[i].rva && rva < kHudState[i].rva + kHudState[i].size) return buf + (rva - kHudState[i].rva);
        buf += kHudState[i].size;
    }
    return NULL;
}

static void HudStateCopy(int player, int toGame)
{
    uint8_t *buf = g_hudState[player];
    for (size_t i = 0; i < HUD_RANGES; i++) {
        if (!HudRangeOn(i)) continue;
        if (toGame) memcpy(Ptr(kHudState[i].rva), buf, kHudState[i].size);
        else        memcpy(buf, Ptr(kHudState[i].rva), kHudState[i].size);
        buf += kHudState[i].size;
    }
    if (!g_cfg.p2Notify) return;
    for (int i = 0; i < 24; i++, buf += 8) {
        uint8_t *mark = (uint8_t *)Ptr(RVA_HUD_HIT_MARKS) + (size_t)i * HUD_HIT_MARK_STRIDE;
        if (toGame) memcpy(mark, buf, 8); else memcpy(buf, mark, 8);
    }
}

// The script's copy of "my car's" rules record from the last frame: the data
// block of the resource whose handle is the first int of the script's context
// (script API slot 0xFA70 on that handle). It is looked up while the script's
// entry is running, when the context is certainly alive, and afterwards only
// used while that resource is still the same one.
static int      g_snapHandle = -1;
static uint8_t *g_snapData   = NULL;
static void HudNoteContext(uintptr_t ctx)
{
    if (!g_cfg.p2Notify || !Readable((void *)ctx, 4)) return;
    uint8_t *mgr = *(uint8_t **)Ptr(RVA_RES_MGR_PTR);
    int handle = *(int *)ctx;
    uint8_t *e = mgr ? ResEntry(mgr, handle, 0) : NULL;
    uint8_t *data = e ? *(uint8_t **)(e + RES_ENTRY_DATA) : NULL;
    if (!Readable(data, CARDATA_SIZE)) return;
    int id = *(int *)data;
    if (id < -1 || id >= 24) return;                      // a car record starts with its car id
    if (handle != g_snapHandle || data != g_snapData) {
        static int lines = 0;
        if (lines < 8) { lines++; Logf("hud: the script's last-frame car record is resource %d at %p (car id %d)", handle, data, id); }
        g_snapHandle = handle; g_snapData = data;
        g_hudSnapOk[0] = g_hudSnapOk[1] = 0;              // a new block: nothing saved applies to it
    }
}
static uint8_t *HudSnapshot(void)
{
    if (!g_cfg.p2Notify || g_snapHandle < 0 || !g_snapData) return NULL;
    uint8_t *mgr = *(uint8_t **)Ptr(RVA_RES_MGR_PTR);
    uint8_t *e = mgr ? ResEntry(mgr, g_snapHandle, 0) : NULL;
    if (!e || *(uint8_t **)(e + RES_ENTRY_DATA) != g_snapData || !Readable(g_snapData, CARDATA_SIZE)) return NULL;
    return g_snapData;
}
static void SnapCopy(uint8_t *dst, const uint8_t *src)    // everything except the two name objects
{
    memcpy(dst, src, CARDATA_NAMES);
    memcpy(dst + CARDATA_NAMES_END, src + CARDATA_NAMES_END, CARDATA_SIZE - CARDATA_NAMES_END);
}
static void SnapSwitch(int from, int to)
{
    uint8_t *snap = HudSnapshot();
    if (!snap) return;
    SnapCopy(g_hudSnap[from], snap); g_hudSnapOk[from] = 1;
    if (g_hudSnapOk[to]) { SnapCopy(snap, g_hudSnap[to]); return; }
    // First time for this player: start from that player's car as it stands,
    // so that nothing it has already scored is announced as new.
    uint8_t *cur = PartEntry(to == 1 ? IndexOfCar(g_carB) : LocalCar());
    if (cur) SnapCopy(snap, cur);
    g_hudSnapOk[to] = 1;
}

// The script skips work when a value equals the one it applied last. After a
// swap "last applied" is the other player's, so those are made to mismatch.
static void HudStateInvalidate(void)
{
    uint8_t *dmg = (uint8_t *)Ptr(RVA_HUD_DAMAGE_STATE);
    for (int i = 0; i < 4; i++) *(unsigned *)(dmg + i * 12 + 8) = 1;        // sector colour: never a real colour
    int *health = (int *)Ptr(RVA_HUD_HEALTH_STATE);
    health[1] = -1;                                  // health text: write it again
    if (health[2] < 0) health[2] = 0;                // popup idle: 0 makes the script hide it once more
}

// A fresh state for a car the HUD has not shown yet, as the script's own reset (0x881650) leaves it.
static void HudStateBlank(uint8_t *buf)
{
    uint8_t *dmg = HudBuf(buf, RVA_HUD_DAMAGE_STATE);
    for (int i = 0; i < 4; i++) {
        uint8_t *part = dmg + HUD_DAMAGE_PARTS + i * 0x18;
        memset(part + 4, 0, 12); *(int *)(part + 0x10) = -10000; part[0x14] = 0;
        uint8_t *wheel = dmg + HUD_DAMAGE_WHEELS + i * 0x10;
        *(int *)(wheel + 4) = 0; *(int *)(wheel + 8) = -10000; wheel[0xC] = 0;
    }
    for (int q = 0; q < HUD_POPUP_QUEUE_COUNT; q++) {
        uint8_t *queue = HudBuf(buf, RVA_HUD_POPUP_QUEUES + q * HUD_POPUP_QUEUE_SIZE);
        if (!queue) continue;
        for (int i = 0; i < 20; i++) *(int *)(queue + 0x28 + i * 0x238) = 0;     // no popups waiting or showing
        *(int *)(queue + 0x2C8C) = 0;
    }
    uint8_t *sums = HudBuf(buf, RVA_HUD_POPUP_SUMS);
    if (sums) memset(sums, 0, 0x30);                 // they point at queue entries
}

static void HudStateSwitch(int player)
{
    if (!g_hudStateOn || player == g_hudStateOwner) return;
    HudStateCopy(g_hudStateOwner, 0);
    HudStateCopy(player, 1);
    SnapSwitch(g_hudStateOwner, player);
    g_hudStateOwner = player;
    HudStateInvalidate();
}

// The split has just come on. Both players start from the script's own reset
// state: the game resets these statics itself at the start of a race, but if
// that reset came after this point it would only reach the copy loaded at the
// time (HudStateResync deals with the one reset that is known, INIT). Starting
// blank costs one thing: if the split is switched on in the middle of a race,
// a part that is already damaged announces itself again.
static void HudStateStart(void)
{
    if (!g_cfg.p2Damage) return;
    if (HudStateBytes() > sizeof(g_hudState[0])) { Logf("hud: per-player state does not fit; left off"); return; }
    HudStateCopy(0, 0);
    HudStateBlank(g_hudState[0]);
    memcpy(g_hudState[1], g_hudState[0], sizeof(g_hudState[0]));
    HudStateCopy(0, 1);
    HudStateInvalidate();
    g_hudStateOwner = 0; g_hudStateOn = 1;
    g_hudSnapOk[0] = g_hudSnapOk[1] = 0;
    g_damageRefresh[0] = g_damageRefresh[1] = 0;
    g_hudFrameAny = g_hudFrameOwn[0] = g_hudFrameOwn[1] = 0;
    Logf("hud: kept per player: damage diagram, part states and part popups%s (%u bytes each)",
         g_cfg.p2Notify ? ", notifications, score popups and event tracking" : "", (unsigned)HudStateBytes());
}

static void HudStateStop(void)          // hand the game back player 1's values
{
    if (!g_hudStateOn) return;
    HudStateSwitch(0);
    g_hudStateOn = 0;
}

static void HudStateNewCarP2(void)      // player 2 moved to another car
{
    if (!g_hudStateOn) return;
    HudStateSwitch(0);
    HudStateCopy(1, 0);                 // from player 1's values as they stand...
    HudStateBlank(g_hudState[1]);       // ...with nothing showing and no damage known
    g_hudSnapOk[1] = 0;
    g_damageRefresh[1] = 0;
}

// The script has just run its INIT (a new event): what it reset, it reset in
// the copy that was loaded - player 1's. Player 2 starts from the same.
static void HudStateResync(void)
{
    if (!g_hudStateOn) return;
    HudStateSwitch(0);
    HudStateCopy(1, 0);
    HudStateBlank(g_hudState[1]);
    g_hudSnapOk[1] = 0;
    g_damageRefresh[0] = g_damageRefresh[1] = 0;
    Logf("hud: the script initialised a new event; player 2's notification state starts again from player 1's");
}

// The script counts its timers down by the time since the last HUD frame,
// whoever's frame that was. A player's own timers are only counted down on
// that player's frames, so they would run at half speed (popups staying twice
// as long). After a player's frame update the time the other player's frame
// took is taken off as well, the same way the script does it.
static int IsHudFrameUpdate(uintptr_t c, uintptr_t d)
{
    return (unsigned)d != 0 && Readable((void *)c, 4) && *(unsigned *)c == HUD_MSG_FRAME;
}
static double HudNowMs(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER t;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
}
static int HudMissedMs(int player)      // call once per frame update, before the script runs
{
    double now = HudNowMs(), missed = 0;
    if (g_hudFrameOwn[player] > 0 && g_hudFrameAny > g_hudFrameOwn[player])
        missed = g_hudFrameAny - g_hudFrameOwn[player];
    g_hudFrameAny = g_hudFrameOwn[player] = now;
    return (missed > 0 && missed < 250) ? (int)(missed + 0.5) : 0;
}
static void HudAgeState(int ms)         // the game's statics hold the state of the player whose frame this is
{
    if (!g_hudStateOn || ms <= 0) return;
    int *health = (int *)Ptr(RVA_HUD_HEALTH_STATE);
    if (health[2] > 0) health[2] -= ms;
    uint8_t *dmg = (uint8_t *)Ptr(RVA_HUD_DAMAGE_STATE);
    for (int i = 0; i < 4; i++) {
        int *partTimer = (int *)(dmg + HUD_DAMAGE_PARTS + i * 0x18 + 0x10);
        if (*partTimer > 0) *partTimer -= ms;
        uint8_t *wheel = dmg + HUD_DAMAGE_WHEELS + i * 0x10;
        if (*(int *)(wheel + 4) != 0 && *(int *)(wheel + 8) > 0) *(int *)(wheel + 8) -= ms;
    }
    for (int q = 0; q < HUD_POPUP_QUEUE_COUNT; q++) {
        if (q != 3 && !g_cfg.p2Notify) continue;             // only the queues that are kept per player
        uint8_t *queue = (uint8_t *)Ptr(RVA_HUD_POPUP_QUEUES) + (size_t)q * HUD_POPUP_QUEUE_SIZE;
        if (*(int *)(queue + 0x2C8C) > 0) *(int *)(queue + 0x2C8C) -= ms;
        for (int i = 0; i < 20; i++) {
            uint8_t *entry = queue + 0x28 + i * 0x238;
            if (*(int *)entry == 2 && *(int *)(entry + 0x210) > 0) *(int *)(entry + 0x210) -= ms;
        }
    }
}
static int HudPopupCount(void)          // popups waiting or showing, in the state that is loaded
{
    int n = 0;
    for (int q = 0; q < HUD_POPUP_QUEUE_COUNT; q++)
        for (int i = 0; i < 20; i++)
            if (*(int *)((uint8_t *)Ptr(RVA_HUD_POPUP_QUEUES) + (size_t)q * HUD_POPUP_QUEUE_SIZE + 0x28 + i * 0x238) != 0) n++;
    return n;
}

// The damage diagram is only recomputed on a message that names the HUD's car,
// and such a message is dropped when it arrives during the other player's
// frame. So ten times a second, ahead of a player's frame update, the script
// is handed that message for that player's car. It recomputes from the car's
// current damage and changes nothing when nothing changed.
static void HudRefreshDamage(int player, int car, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d,
                             uintptr_t e, uintptr_t f, uintptr_t g, uintptr_t h)
{
    if (!g_hudStateOn || car < 0 || !Racing() || !IsHudFrameUpdate(c, d)) return;
    if (!Readable((void *)c, HUD_MSG_PARAM + 4)) return;
    ULONGLONG now = GetTickCount64();
    if (now - g_damageRefresh[player] < 100) return;
    g_damageRefresh[player] = now;
    static uint8_t msg[0x400];
    memset(msg, 0, sizeof(msg));
    memcpy(msg, (void *)c, Readable((void *)c, 0x100) ? 0x100 : HUD_MSG_PARAM + 4);
    *(unsigned *)msg = HUD_MSG_DAMAGE;
    *(int *)(msg + HUD_MSG_PARAM) = car;
    o_HudEntry(a, b, (uintptr_t)msg, 0, e, f, g, h);

    // For the log: what the script now holds for this player, whenever a part state changes.
    static int seen[2][4] = {{-1, -1, -1, -1}, {-1, -1, -1, -1}}, lines = 0;
    uint8_t *dmg = (uint8_t *)Ptr(RVA_HUD_DAMAGE_STATE);
    int st[4], changed = 0;
    for (int i = 0; i < 4; i++) {
        st[i] = *(int *)(dmg + HUD_DAMAGE_PARTS + i * 0x18 + 4);
        if (st[i] != seen[player][i]) { seen[player][i] = st[i]; changed = 1; }
    }
    if (changed && lines < 80) {
        lines++;
        float *sec = (float *)dmg;
        Logf("hud: player %d (car[%d]) part states %d %d %d %d, body damage %.2f/%.0f %.2f/%.0f %.2f/%.0f %.2f/%.0f",
             player + 1, car, st[0], st[1], st[2], st[3],
             sec[0], sec[1], sec[3], sec[4], sec[6], sec[7], sec[9], sec[10]);
    }
}

// The game's dial set-up (0x871CA0 -> 0x871EA0, once per element) releases the
// seven bitmaps each of four HUD elements holds and loads the ones for the new
// rev range. It checks nothing: when the HUD has been taken down (pause menu,
// end of the race) the elements are gone, the lookup comes back with -1, and
// the handles it then releases are stale - a second release of a freed bitmap
// crashes in the bitmap's destructor (0x3CB850, null object), and a stale
// handle whose slot was handed out again takes a reference away from whoever
// owns it now. So the set-up is only called while all four elements exist and
// every handle they hold is a live resource.
static const unsigned kTachElements[4] = { 0x756CB624u, 0x60A00EAFu, 0xE3B478E8u, 0x00C70823u };
static uint8_t *ResEntry(uint8_t *mgr, int handle, int needRefs)
{
    if (handle <= 0 || handle >= RES_ENTRY_COUNT) return NULL;
    uint8_t *e = mgr + RES_ENTRIES + (size_t)handle * RES_ENTRY_SIZE;
    if (!Readable(e, RES_ENTRY_SIZE) || *(int *)e != handle || !*(void **)(e + RES_ENTRY_DATA)) return NULL;
    if (needRefs && *(int *)(e + RES_ENTRY_REFS) <= 0) return NULL;
    return e;
}
#define RES_TYPE_BMAP 0x626D6170       // 'bmap': the type id the bitmap load and release calls pass

// Whether the four elements can be handed to the game's set-up, after making
// them safe for it. Every release in that set-up takes one reference off the
// bitmap in a slot and destroys the bitmap at zero; it crashes when a slot
// names a bitmap that is already gone. That cannot happen while every bitmap
// has at least as many references as there are slots naming it. A check that
// each handle was merely alive was not enough: the crash of 16 Nov 22:09 was
// the third element releasing bitmaps the first element's releases had just
// destroyed - both named the same ones, with too few references between them.
// How the count comes to be short is not known yet, so this both logs it and
// puts it right: a slot naming something that is no longer a rev counter
// bitmap is emptied (the set-up skips empty slots), and a bitmap that is short
// of references is given the missing ones, by name, the way the game loads it.
static int TachMakeSafe(void)
{
    static int lines = 0;
    uint8_t *mgr = *(uint8_t **)Ptr(RVA_RES_MGR_PTR);
    if (!mgr) return 0;
    int *slot[28]; int n = 0;
    for (int k = 0; k < 4; k++) {
        char path[64];
        snprintf(path, sizeof(path), "menu/element/%d", (int)kTachElements[k]);
        int id = ((PFN_ResFind)Ptr(RVA_RES_FIND))(mgr, path);
        if (id < 0) {       // in case the game's own formatter prints the id unsigned
            snprintf(path, sizeof(path), "menu/element/%u", kTachElements[k]);
            id = ((PFN_ResFind)Ptr(RVA_RES_FIND))(mgr, path);
        }
        uint8_t *e = ResEntry(mgr, id, 0);
        if (!e) return 0;
        uint8_t *block = *(uint8_t **)(e + RES_ENTRY_DATA);
        if (!Readable(block + HUD_ELEM_BITMAPS, 16)) return 0;
        int *handles = *(int **)(block + HUD_ELEM_BITMAPS);
        int count = *(int *)(block + HUD_ELEM_BITMAPS + 8);
        if (count < 7 || !Readable(handles, 7 * sizeof(int))) return 0;
        for (int i = 0; i < 7; i++) slot[n++] = &handles[i];
    }
    int emptied = 0, added = 0;
    for (int i = 0; i < n; i++) {
        int h = *slot[i];
        if (h <= 0) continue;                               // empty: the set-up skips it
        uint8_t *e = ResEntry(mgr, h, 1);
        const char *name = e ? (const char *)(e + 0x34) : NULL;
        if (!e || !memchr(name, 0, 0x100) || !strstr(name, "tachometer")) {
            if (lines < 40) { lines++; Logf("hud: rev counter slot %d named handle %d, which is %s; emptied it",
                                            i, h, e ? "another resource now" : "no longer loaded"); }
            *slot[i] = 0; emptied++;
        }
    }
    for (int i = 0; i < n; i++) {
        int h = *slot[i];
        if (h <= 0) continue;
        int first = 1, holders = 0;
        for (int j = 0; j < n; j++) if (*slot[j] == h) { if (j < i) first = 0; holders++; }
        if (!first) continue;
        uint8_t *e = ResEntry(mgr, h, 1);
        if (!e) return 0;
        int refs = *(int *)(e + RES_ENTRY_REFS);
        if (refs >= holders) continue;
        const char *name = (const char *)(e + 0x34);
        if (lines < 40) { lines++; Logf("hud: rev counter bitmap %d (%.90s) is named by %d slots but has %d references; adding %d",
                                        h, name, holders, refs, holders - refs); }
        for (int k = refs; k < holders; k++) {
            int got = ((PFN_ResLoad)Ptr(RVA_RES_LOAD))(name, RES_TYPE_BMAP);
            added++;
            if (got != h) {
                if (lines < 40) { lines++; Logf("hud: loading it again gave handle %d, not %d; leaving the rev counter alone", got, h); }
                return 0;
            }
        }
        if (*(int *)(e + RES_ENTRY_REFS) < holders) return 0;
    }
    (void)emptied; (void)added;
    return 1;
}

static void FitRevCounter(int car)     // the cached-car static must already name `car`
{
    if (!g_cfg.p2RevDial || car < 0 || car == g_tachCar || !CarAt(car)) return;
    if (*(float *)Ptr(RVA_HUD_TACH_SCALE) <= 0.0f) return;      // the game has not set the HUD up yet
    int other = (car == P2CarIndex()) ? LocalCar() : P2CarIndex();
    int same = RevBucket(car) == RevBucket(other);
    if (same && g_tachCar >= 0) { g_tachCar = car; return; }     // one dial fits both cars
    static int wasLive = 1, busy = 0, nested = 0;
    if (busy) {                                 // a HUD call arrived while the set-up was running
        if (!nested) { nested = 1; Logf("hud: rev counter set-up was re-entered; the inner call was skipped"); }
        return;
    }
    int live = TachMakeSafe();
    if (live != wasLive) {
        wasLive = live;
        Logf(live ? "hud: rev counter is back, fitting it per player again"
                  : "hud: rev counter is not on screen or not consistent, leaving it alone");
    }
    if (!live) { g_tachCar = -1; return; }      // the game fits it itself when the HUD comes back
    busy = 1;
    ((PFN_Void)Ptr(RVA_HUD_TACH_SETUP))();
    busy = 0;
    g_tachCar = car;
}

// ---- the other player on the minimap -----------------------------------------
// The minimap (hud 0x858D70, run from the draw message) gives every car but
// the hud's own the same dot: settings colour "Default Car Color", or the
// team's, or "Wrecked Car Color". With a full grid the other player is one
// dot among twenty. After each player's draw message, the dot of the other
// player's car is given a colour of its own, full opacity and a larger size.
// The script puts its own colour back on its next pass (it compares the
// element's colour with the one it wants), so nothing has to be undone for
// colour; the size it only writes when a dot comes into view, so that is
// tracked and put back when a car stops being the other player's.
typedef void (__fastcall *PFN_SetColour)(void *api, unsigned element, unsigned colour);
static float g_mapMine[24], g_mapBase[24];       // the scale written for a slot's dot (0 = none) and what the script had there
// The size of an ordinary dot in this event. Until 25 Nov the enlarged size was
// worked out from whatever the dot's size was at that moment. Where the script
// moves a dot's size itself (dots that pulse in the combat modes), or where an
// enlarged size was still in place when the split came back on, that took an
// already enlarged dot as the starting point and enlarged it again, over and
// over. Now the starting point is the smallest size seen on an ordinary dot
// since the event began, and the highlight is always that times the setting.
static float     g_mapRef   = 0.0f;
static ULONGLONG g_mapRefAt = 0;

static uint8_t *ElementBlock(unsigned id)        // a HUD element's data block, or NULL when it does not exist
{
    uint8_t *mgr = *(uint8_t **)Ptr(RVA_RES_MGR_PTR);
    if (!mgr) return NULL;
    char path[64];
    snprintf(path, sizeof(path), "menu/element/%d", (int)id);
    int h = ((PFN_ResFind)Ptr(RVA_RES_FIND))(mgr, path);
    uint8_t *e = ResEntry(mgr, h, 0);
    uint8_t *block = e ? *(uint8_t **)(e + RES_ENTRY_DATA) : NULL;
    return Readable(block, HUD_ELEM_SPRITE + 4) ? block : NULL;
}
static void ElementSetScale(uint8_t *block, float v)
{
    *(float *)(block + HUD_ELEM_SCALE_X) = v;
    *(float *)(block + HUD_ELEM_SCALE_Y) = v;
    uint8_t *mgr = *(uint8_t **)Ptr(RVA_RES_MGR_PTR);
    uint8_t *e = mgr ? ResEntry(mgr, *(int *)(block + HUD_ELEM_SPRITE), 0) : NULL;
    uint8_t *sprite = e ? *(uint8_t **)(e + RES_ENTRY_DATA) : NULL;
    if (Readable(sprite, 0x14)) { *(float *)(sprite + 0xC) = v; *(float *)(sprite + 0x10) = v; }
}
static void MapUnmark(int slot)
{
    if (slot < 0 || slot >= 24 || g_mapMine[slot] == 0.0f) return;
    uint8_t *block = ElementBlock(((unsigned *)Ptr(RVA_HUD_MAP_CAR_ICONS))[slot]);
    if (block && *(float *)(block + HUD_ELEM_SCALE_X) == g_mapMine[slot]) ElementSetScale(block, g_mapBase[slot]);
    g_mapMine[slot] = 0.0f;
}
static void MapUnmarkAll(void) { for (int i = 0; i < 24; i++) MapUnmark(i); }

static void MapMarkOther(int player)             // right after `player`'s draw message
{
    if (!g_cfg.mapMark || !g_split || !g_p2DroveRace || !Racing()) return;
    int a = LocalCar(), b = P2CarIndex();
    if (a < 0 || a >= 24 || b < 0 || b >= 24 || a == b) return;
    for (int i = 0; i < 24; i++) if (i != a && i != b) MapUnmark(i);     // player 2 moved to another car
    int other = player == 0 ? b : a;
    void *api = *(void **)Ptr(RVA_HUD_API_PTR);
    unsigned id = ((unsigned *)Ptr(RVA_HUD_MAP_CAR_ICONS))[other];
    uint8_t *block = api ? ElementBlock(id) : NULL;
    if (!block || *(float *)(block + HUD_ELEM_ALPHA) <= 0.0f) return;    // no minimap, or the car is outside it
    unsigned *colours = *(unsigned **)(block + HUD_ELEM_COLOURS);
    if (*(int *)(block + HUD_ELEM_COLOURS + 8) <= 0 || !Readable(colours, 16)) return;

    static int logged = 0;
    if (!logged) {
        logged = 1;
        uint8_t *own = ElementBlock(*(unsigned *)Ptr(RVA_HUD_MAP_OWN_ICON));
        unsigned *oc = own ? *(unsigned **)(own + HUD_ELEM_COLOURS) : NULL;
        Logf("map: the game draws another car as %08X at scale %.3f and the player's own as %08X; "
             "the other player's car is drawn as %06X at %d%%", colours[0], *(float *)(block + HUD_ELEM_SCALE_X),
             Readable(oc, 4) ? oc[0] : 0, (unsigned)g_cfg.mapColor, g_cfg.mapScale);
    }

    float cur = *(float *)(block + HUD_ELEM_SCALE_X);
    float factor = (float)g_cfg.mapScale / 100.0f;
    ULONGLONG nowMs = GetTickCount64();
    if (nowMs - g_mapRefAt > 500) {                                      // twice a second is plenty
        g_mapRefAt = nowMs;
        const unsigned *ids = (const unsigned *)Ptr(RVA_HUD_MAP_CAR_ICONS);
        int seen = 0;
        for (int i = 0; i < 24 && seen < 4; i++) {                       // other cars' dots, as the script draws them
            if (i == a || i == b) continue;
            uint8_t *bl = ElementBlock(ids[i]);
            if (!bl || *(float *)(bl + HUD_ELEM_ALPHA) <= 0.0f) continue;
            float sc = *(float *)(bl + HUD_ELEM_SCALE_X);
            if (sc > 0.05f && sc < 50.0f) { seen++; if (g_mapRef <= 0.0f || sc < g_mapRef) g_mapRef = sc; }
        }
        // only the two players on the map: go by this dot itself, when the size on it is not the mod's own
        float mine = g_mapRef > 0.0f ? g_mapRef * factor : 0.0f;
        float d = cur - mine; if (d < 0) d = -d;
        if (!seen && cur > 0.05f && cur < 50.0f && (mine <= 0.0f || d > 0.001f) && (g_mapRef <= 0.0f || cur < g_mapRef))
            g_mapRef = cur;
    }
    if (g_mapRef > 0.0f) {
        float want = g_mapRef * factor;
        if (cur != want) ElementSetScale(block, want);
        g_mapMine[other] = want;
        g_mapBase[other] = g_mapRef;
    }
    *(float *)(block + HUD_ELEM_ALPHA) = 1.0f;
    if (PartFlags(other) & 0x02) return;                                 // wrecked: the game's wrecked colour stays
    unsigned want = 0xFF000000u | ((unsigned)g_cfg.mapColor & 0xFFFFFFu);
    if (colours[0] != want) ((PFN_SetColour)Ptr(RVA_HUD_SET_COLOUR))(api, id, want);
}

// The script lays the minimap out in its draw message and hands the view its
// draw message straight after (0x860920), still inside the same call - so the
// dot has to be changed between the two, not after the script returns. (The
// first version changed it afterwards: every frame, one step too late.)
typedef void (__fastcall *PFN_Minimap)(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d);
static PFN_Minimap o_Minimap = NULL;
static void __fastcall h_Minimap(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
    o_Minimap(a, b, c, d);
    MapMarkOther(g_hudCar >= 0 && g_hudThread == GetCurrentThreadId() ? 1 : 0);
}

static LONG HudCarForThisFrame(void)
{
    if (!g_split || g_hudMode == 0) return -1;
    int player = (g_hudMode == 2) ? (g_framePlayer ^ 1) : g_framePlayer;
    return player == 1 ? (LONG)IndexOfCar(g_carB) : -1;
}

// What a message to the hud script is, for deciding whose HUD it belongs to.
//  FRAME: the per-frame update and draw, and everything not listed below. It
//         belongs to whoever's frame it is, as before.
//  CAR:   an event that names a car and that the script ignores unless that
//         car is "mine" (penalties, hits, wheel damage, damage changed, ...).
//         It is given to both players' HUDs; each acts on its own car only.
//         (Left to the frame's player, half of them were lost: an event for
//         player 1's car that arrived on player 2's frame matched nobody.)
//  LOCAL: something the sender has already worked out for the local player
//         (reset prompts, career notices). Player 1's HUD only.
//  INIT:  the script's set-up for a new event. Player 1's, then both copies
//         are brought into line.
enum { HUD_KIND_FRAME = 0, HUD_KIND_CAR, HUD_KIND_LOCAL, HUD_KIND_INIT };
static int HudMsgKind(uintptr_t c, uintptr_t d)
{
    if ((unsigned)d != 0 || !g_cfg.p2Notify || !g_hudStateOn || !Readable((void *)c, 4)) return HUD_KIND_FRAME;
    switch (*(unsigned *)c) {
    case HUD_MSG_INIT:
        return HUD_KIND_INIT;
    case HUD_MSG_DAMAGE:                                 // damage changed (car)
    case 0x20B85C1Du:                                    // a text for one car
    case 0x8146AA68u:                                    // attacker hit victim for so much
    case 0x98D11622u: case 0xDA127B64u: case 0xF90870FEu: case 0xB6D3C8EFu: case 0x6C8A7B46u:   // penalties, bonuses, warnings
    case 0x8FEAE9F8u: case 0x4EC443F5u: case 0x2F285BCBu:
    case 0xEAAEB71Fu: case 0xEBAEB8B2u: case 0xECAEBA45u:                                       // wheel damage
    case 0xB7457680u: case 0x080E479Bu: case 0x5F116AFBu: case 0x81E14601u:                     // scores that add up (asks for the local car)
        return HUD_KIND_CAR;
    case 0x0A3F240Cu:                                    // CAR_RESET_NOT_ALLOWED
    case 0x5527BC71u: case 0xB6A5339Du: case 0xB5C82689u:   // reset fade, RESET_STOP, RESET_INTERRUPTED
    case 0x741ED766u: case 0x1D5DB861u:                  // notices for the local player
        return HUD_KIND_LOCAL;
    }
    return HUD_KIND_FRAME;
}

static void HudLogPopups(int player, int before, uintptr_t c)
{
    static int lines = 0;
    if (lines >= 60 || !g_cfg.p2Notify || !g_hudStateOn) return;
    int after = HudPopupCount();
    if (after <= before) return;
    lines++;
    Logf("hud: %d new notification(s) for player %d (message %08X, param %d)", after - before, player + 1,
         Readable((void *)c, 4) ? *(unsigned *)c : 0,
         Readable((void *)c, HUD_MSG_PARAM + 4) ? *(int *)(c + HUD_MSG_PARAM) : 0);
}

// (A "HealthAlways" setting lived here for a day: it switched the health
// display back on in events where the game hides it - vehicle damage set to
// Extreme, flag 0x125B101. In that mode the game takes no hit points away, the
// display sat at 100 and the user reported it glitching other things. Removed
// at their request on 26 Nov; do not bring it back.)
static void HudNameApply(void);
// For the log: after a player's HUD update, the record the script reads its
// position readout from (its last-frame car record) should be that player's
// car with that car's current position. When it is not, say so - at most once
// every two seconds per player - with what it holds instead.
static void HudCheckShown(int player, int car)
{
    static ULONGLONG last[2] = {0, 0};
    static int lines = 0;
    if (!g_split || !g_hudStateOn || car < 0 || lines >= 60) return;
    uint8_t *snap = HudSnapshot(), *cur = PartEntry(car);
    if (!snap || !cur) return;
    int id = *(int *)snap, shown = (signed char)snap[0x24], real = (signed char)cur[0x24];
    int cached = *(int *)Ptr(RVA_HUD_CACHED_CAR);
    if (id == car && shown == real) return;
    ULONGLONG now = GetTickCount64();
    if (now - last[player & 1] < 2000) return;
    last[player & 1] = now; lines++;
    Logf("hud: after player %d's update the script's record is car[%d] at position %d; player %d is car[%d] at position %d "
         "(the script's own car at that moment: car[%d])", player + 1, id, shown + 1, player + 1, car, real + 1, cached);
}
// Player 1's HUD: the game as it is, with player 1's copy of the kept state.
// `frame` says the call is part of player 1's own frame (not an event handed
// over in the middle of player 2's).
static uintptr_t HudRunP1(int frame, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d,
                          uintptr_t e, uintptr_t f, uintptr_t g, uintptr_t h)
{
    // put the dial back if player 2's pass changed it
    if (frame && g_tachCar >= 0 && Racing()) {
        int own = *(int *)Ptr(RVA_HUD_CACHED_CAR);
        if (own == LocalCar()) FitRevCounter(own);
    }
    int missed = 0, before = 0;
    if (g_hudStateOn) {
        HudStateSwitch(0);
        int own = *(int *)Ptr(RVA_HUD_CACHED_CAR);
        // Player 1's HUD must never be showing player 2's car (see the
        // CAR_TARGET_SELECTED note in h_HudEntry). If it is, it is put back on
        // player 1's own, with the script's last-frame record to match.
        int p1car = LocalCar(), p2car = g_split ? IndexOfCar(g_carB) : -1;
        if (frame && p2car >= 0 && own == p2car && p1car >= 0 && p1car != p2car && g_p2DroveRace) {
            *(int *)Ptr(RVA_HUD_CACHED_CAR) = own = p1car;
            uint8_t *snap = HudSnapshot(), *cur = PartEntry(p1car);
            if (snap && cur) SnapCopy(snap, cur);
            HudStateInvalidate();
            static int lines = 0;
            if (lines < 10) { lines++; Logf("hud: player 1's HUD was showing player 2's car[%d]; put back on car[%d]", p2car, p1car); }
        }
        if (frame && own == LocalCar()) HudRefreshDamage(0, own, a, b, c, d, e, f, g, h);
        if (IsHudFrameUpdate(c, d)) missed = HudMissedMs(0);
        before = HudPopupCount();
    }
    if (frame && IsHudFrameUpdate(c, d)) HudNameApply();
    uintptr_t r; TIMED(t_hud, r = o_HudEntry(a, b, c, d, e, f, g, h));
    HudAgeState(missed);
    HudLogPopups(0, before, c);
    if (frame && IsHudFrameUpdate(c, d)) HudCheckShown(0, LocalCar());
    return r;
}

// Player 2's HUD: the script's "my car" static and the engine's answer to
// GetLocalPlayerCarIndex both name player 2's car for the length of the call.
// The hud script asks for the local car once and then keeps it in a static of
// its own, which it reads in over a hundred places. Both have to agree, or the
// script decides it is showing somebody else's car and flips into its
// spectator presentation - on alternating frames that is a full HUD rebuild
// every frame.
static uintptr_t HudRunP2(int frame, LONG car, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d,
                          uintptr_t e, uintptr_t f, uintptr_t g, uintptr_t h)
{
    int *cached = (int *)Ptr(RVA_HUD_CACHED_CAR);
    int saved = *cached;
    *cached = (int)car;
    HudStateSwitch(1);
    if (frame && saved == LocalCar() && Racing()) {
        if (g_tachCar < 0) g_tachCar = saved;        // the dial as the game set it up is player 1's
        FitRevCounter((int)car);
    }

    // The hud script fades the speedometer, rev counter and gear display out
    // for any car whose int at +0xE8 is not zero (script API slot 0xA80,
    // 0x2C4760); that is the case for every car the game itself is not
    // driving for the local player. Player 2's car reads as zero for the
    // length of player 2's own HUD pass, and gets its real value back after.
    int *gauge = NULL, gaugeSaved = 0;
    uint8_t *carObj = (uint8_t *)CarAt((int)car);
    if (g_cfg.p2Gauges && carObj && Readable(carObj + CAR_HUD_GAUGE_FLAG, 4)) {
        gauge = (int *)(carObj + CAR_HUD_GAUGE_FLAG);
        gaugeSaved = *gauge;
        static int logged = 0;
        if (!logged) {
            logged = 1;
            uint8_t *carP1 = (uint8_t *)g_carA;
            Logf("hud: speedometer switch (car+0xE8) reads %d for player 2's car and %d for player 1's; "
                 "player 2's is shown as 0 to the HUD", gaugeSaved,
                 (carP1 && Readable(carP1 + CAR_HUD_GAUGE_FLAG, 4)) ? *(int *)(carP1 + CAR_HUD_GAUGE_FLAG) : -1);
        }
        *gauge = 0;
    }

    g_hudThread = GetCurrentThreadId();
    g_hudCar = car;
    if (frame) HudRefreshDamage(1, (int)car, a, b, c, d, e, f, g, h);
    int missed = (g_hudStateOn && IsHudFrameUpdate(c, d)) ? HudMissedMs(1) : 0;
    int before = g_hudStateOn ? HudPopupCount() : 0;
    uintptr_t r; TIMED(t_hud, r = o_HudEntry(a, b, c, d, e, f, g, h));
    HudAgeState(missed);
    HudLogPopups(1, before, c);
    if (frame && g_hudStateOn && IsHudFrameUpdate(c, d)) HudCheckShown(1, (int)car);
    g_hudCar = -1;
    if (gauge) *gauge = gaugeSaved;
    *cached = saved;
    return r;
}

static uintptr_t __fastcall h_HudEntry(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d,
                                       uintptr_t e, uintptr_t f, uintptr_t g, uintptr_t h)
{
    // A call that arrives while the script is already running (it sent itself
    // a message, say) is part of whichever player's pass is in progress.
    static int depth = 0;
    static DWORD depthThread = 0;
    if (g_hudCar >= 0 || (depth > 0 && depthThread == GetCurrentThreadId())) {
        uintptr_t r; TIMED(t_hud, r = o_HudEntry(a, b, c, d, e, f, g, h));
        return r;
    }
    struct Scope {
        int &n; LONGLONG t0;
        Scope(int &v) : n(v), t0(Now()) { n++; }
        ~Scope() { n--; LONGLONG dt = Now() - t0; g_hudAll += dt; if (dt > g_hudWorst) g_hudWorst = dt; }
    } scope(depth);
    depthThread = GetCurrentThreadId();
    if (g_hudStateOn && IsHudFrameUpdate(c, d)) HudNoteContext(b);       // once per player frame is plenty
    LONG car = HudCarForThisFrame();
    int kind = HudMsgKind(c, d);
    LONG car2 = (g_split && g_hudMode != 0) ? (LONG)IndexOfCar(g_carB) : -1;
    // BO_MSG_CAR_TARGET_SELECTED (0xFA1712B9, param = car): "the HUD follows
    // this car from now on". The script takes the car as its own (0x883B8C),
    // copies that car's record over its last-frame one and resets its damage
    // state. It comes from outside the hud script when a camera target is
    // chosen. With two players it must not reach player 1's HUD naming player
    // 2's car: from then on both halves showed player 2's position and
    // readouts (26 Nov, mid-race). Naming player 2's car it is dropped (player
    // 2's HUD is on that car anyway); naming any other it is player 1's
    // business alone, whoever's frame it arrives on.
    if (car2 >= 0 && g_p2DroveRace && Readable((void *)c, HUD_MSG_PARAM + 4) && *(unsigned *)c == 0xFA1712B9u) {
        int param = *(int *)(c + HUD_MSG_PARAM);
        static int lines = 0;
        if (lines < 12) { lines++; Logf("hud: \"follow car[%d]\" arrived on player %d's frame (player 1 is car[%d], player 2 car[%d]): %s",
                                        param, car < 0 ? 1 : 2, LocalCar(), (int)car2,
                                        param == car2 ? "dropped" : "given to player 1's HUD"); }
        if (param == car2) return 0;
        return HudRunP1(0, a, b, c, d, e, f, g, h);
    }
    if (kind == HUD_KIND_FRAME)
        return car < 0 ? HudRunP1(1, a, b, c, d, e, f, g, h) : HudRunP2(1, car, a, b, c, d, e, f, g, h);

    {   // for the log: the first few of each kind of message
        static unsigned seenId[24]; static int seenCount[24], ids = 0;
        unsigned id = *(unsigned *)c;
        int k = 0;
        while (k < ids && seenId[k] != id) k++;
        if (k == ids && ids < 24) { seenId[ids] = id; seenCount[ids] = 0; ids++; }
        if (k < ids && seenCount[k] < 3) {
            seenCount[k]++;
            Logf("hud: message %08X (param %d) on player %d's frame goes to %s", id,
                 Readable((void *)c, HUD_MSG_PARAM + 4) ? *(int *)(c + HUD_MSG_PARAM) : 0, car < 0 ? 1 : 2,
                 kind == HUD_KIND_CAR && car2 >= 0 ? "both players' HUDs" : "player 1's HUD");
        }
    }
    // The two that come in floods during a crash name their car in the open,
    // so they go straight to the one HUD that will act on them (each change of
    // player copies the kept state both ways).
    if (kind == HUD_KIND_CAR && car2 >= 0 && Readable((void *)c, HUD_MSG_PARAM + 4)) {
        unsigned id = *(unsigned *)c;
        int param = *(int *)(c + HUD_MSG_PARAM), named = -1;
        if (id == HUD_MSG_DAMAGE)   named = param;
        if (id == 0x8146AA68u)      named = (param >> 16) & 0xFF;       // the attacker
        if (named >= 0)
            return named == car2 ? HudRunP2(0, car2, a, b, c, d, e, f, g, h) : HudRunP1(0, a, b, c, d, e, f, g, h);
    }
    // What the game tells "the player" about a reset (not allowed yet, the
    // fade, stopped, interrupted) belongs on the half of whoever pressed it.
    if (kind == HUD_KIND_LOCAL && car2 >= 0 && g_resetHudOwner == 2 && GetTickCount64() - g_resetHudStamp < 12000) {
        unsigned id = *(unsigned *)c;
        if (id == 0x0A3F240Cu || id == 0x5527BC71u || id == 0xB6A5339Du || id == 0xB5C82689u) {
            static int logged = 0;
            if (!logged) { logged = 1; Logf("hud: reset messages after player 2's press go to player 2's HUD"); }
            return HudRunP2(0, car2, a, b, c, d, e, f, g, h);
        }
    }
    uintptr_t r = HudRunP1(0, a, b, c, d, e, f, g, h);
    if (kind == HUD_KIND_CAR && car2 >= 0) HudRunP2(0, car2, a, b, c, d, e, f, g, h);
    if (kind == HUD_KIND_INIT) { HudStateResync(); g_mapRef = 0.0f; g_mapRefAt = 0; }
    return r;
}

static uintptr_t __fastcall h_DamageEntry(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d,
                                          uintptr_t e, uintptr_t f, uintptr_t g, uintptr_t h)
{
    LONG car = HudCarForThisFrame();
    if (car < 0 || g_hudCar >= 0) {
        uintptr_t r; TIMED(t_damage, r = o_DamageEntry(a, b, c, d, e, f, g, h)); return r;
    }
    g_hudThread = GetCurrentThreadId();
    g_hudCar = car;
    uintptr_t r; TIMED(t_damage, r = o_DamageEntry(a, b, c, d, e, f, g, h));
    g_hudCar = -1;
    return r;
}

// ---- detours --------------------------------------------------------------
// Simulation tick: the engine advances player 1's camera, then we run the very
// same function again with player 2's camera objects and controller swapped in.
// One player's camera tick, plus a repair the alternating frames make necessary.
//
// The engine interpolates the render camera from a "source" camera (the state
// at the start of the current simulation tick) to a "target" (the state at its
// end). It refreshes the source only inside ViewManager::Update, which assumes
// an Update between every two ticks. With the screen split each player gets an
// Update every other frame, so two or more ticks pass in between and the
// source goes stale by a tick: the camera is then interpolated from too far
// back and the car appears to jump against it. So after any tick that produced
// a new target, the old target is put in place as the source here.
typedef void (__fastcall *PFN_CamCopy)(void *dst, void *src);
#define CAM_STATE_OFF  0x10
#define CAM_STATE_LEN  0x7C          // transform through the projection fields, 0x10..0x8B
// The interpolation in Update runs over the whole stretch of game time the
// frame simulated (frame+0x38 start, frame+0x30 length), which is two or three
// ticks whenever a frame is longer than 16 ms. The source therefore has to be
// the camera as it stood before the FIRST tick of the frame. Replacing it
// after every tick (what this did until 23 Nov) left it one tick too new in
// such frames, and the camera was drawn up to 8 ms of travel ahead of the car
// for that one frame: a twitch that grows with speed, about 2.5 times a second
// at a steady 60 frames and far more often below that.
static int g_ticksThisFrame[2] = {0, 0};
static volatile LONG g_multiTickFrames = 0;
static void TickOnePlayer(void *vm, void *frame, int player)
{
    uint8_t *target = (uint8_t *)*Field(vm, VM_CAMERAS + 8 * 3);   // +0x80
    uint8_t *source = (uint8_t *)*Field(vm, VM_CAMERAS + 8 * 4);   // +0x88
    static uint8_t oldTarget[CAMERA_SIZE];
    uint8_t preSource[CAM_STATE_LEN];
    memcpy(oldTarget, target, CAMERA_SIZE);
    memcpy(preSource, source + CAM_STATE_OFF, CAM_STATE_LEN);

    o_Tick(vm, frame);

    int snapped   = memcmp(source + CAM_STATE_OFF, preSource, CAM_STATE_LEN) != 0;   // a camera cut
    int newTarget = memcmp(target + CAM_STATE_OFF, oldTarget + CAM_STATE_OFF, CAM_STATE_LEN) != 0;
    int first = g_ticksThisFrame[player & 1]++ == 0;
    if (!first && player == 0 && g_ticksThisFrame[0] == 2) InterlockedIncrement(&g_multiTickFrames);
    if (newTarget && !snapped && g_cfg.fixSource && (first || g_cfg.fixSource == 3))
        ((PFN_CamCopy)Ptr(RVA_CAMERA_COPY))(source, oldTarget);
}

static void TickBody(void *vm, void *frame);
static void __fastcall h_Tick(void *vm, void *frame)
{
    InterlockedIncrement(&c_tick);
    InterlockedIncrement(&g_tickTotal);
    LONGLONG t0 = Now();
    TIMED(t_tick, TickBody(vm, frame));
    LONGLONG dt = Now() - t0; if (dt > g_tickWorst) g_tickWorst = dt;
}
static void TickBody(void *vm, void *frame)
{

    if (g_split) {
        // A controller that drops out for a moment (a wireless pad losing its
        // link, the game listing its devices afresh) does not end the split
        // at once: it is held for ControllerGrace seconds.
        int excused = 0;
        if (g_cfg.split == 1 && g_cfg.padGrace > 0 && PadCount() < 2) {
            ULONGLONG now = GetTickCount64();
            if (!g_padsLostAt) {
                g_padsLostAt = now;
                Logf("split: a controller has dropped out; holding the split for up to %d s", g_cfg.padGrace);
            }
            excused = now - g_padsLostAt < (ULONGLONG)g_cfg.padGrace * 1000;
        } else if (g_padsLostAt) {
            Logf("split: both controllers are back after %.1f s", (double)(GetTickCount64() - g_padsLostAt) / 1000.0);
            g_padsLostAt = 0;
        }
        const char *why = SplitBlocker(vm, excused);
        if (!why && vm != g_vm) why = "view manager changed";
        if (!why && IndexOfCar(g_carB) < 0) why = "player 2 car is gone";
        if (why) DisableSplit(why);
    } else {
        // remember the pad the menus are driven with (see SelectP2Device)
        void *only = NULL; int pads = 0;
        for (int i = 0; i < 12; i++) {
            void *c = InputCtl(i);
            if (Connected(c) && VtRva(c) == RVA_VT_XINPUT) { pads++; only = c; }
        }
        if (pads == 1) g_menuPad = only;
        TryEnableSplit(vm);
    }
    EqualTrack();
    PaintFinish();
    if (!g_split) { o_Tick(vm, frame); return; }

    // The car camera reads its look-back and look-around buttons from every
    // connected device at once, so each player's camera pass runs with the
    // other player's device hidden. The input manager's "active" device is
    // pointed at the player's own device as well, for the places that use it.
    void *p2dev = (g_camPerPlayer && P2CarIndex() >= 0) ? SelectP2Device() : NULL;
    int  *active = NULL, savedActive = 0, p1idx = -1, p2idx = -1;
    if (p2dev && InputMgr() && Readable(InputMgr(), 0x90)) {
        active = (int *)((uint8_t *)InputMgr() + INPUTMGR_ACTIVE);
        savedActive = *active;
        for (int i = 0; i < 12; i++) {
            void *c = InputCtl(i);
            if (!Connected(c)) continue;
            if (c == p2dev) p2idx = i;
            else if (p1idx < 0 || (VtRva(c) == RVA_VT_XINPUT && VtRva(InputCtl(p1idx)) != RVA_VT_XINPUT)) p1idx = i;
        }
        if (p1idx < 0 || p2idx < 0) active = NULL;
    }
    DeviceMask mask;

    SwitchSim(0);
    if (active) *active = p1idx;
    if (p2dev) MaskDevices(&mask, NULL, p2dev);
    TickOnePlayer(vm, frame, 0);
    if (p2dev) UnmaskDevices(&mask);

    // keep following whatever car player 1's camera follows
    void *ctl = *Field(vm, VM_ACTIVE_CONTROLLER);
    g_carA = *Field(ctl, CARCAM_TARGET_CAR);

    if (InterlockedExchange(&g_nextCarRequest, 0)) {
        void *next = PickCarB(g_carA, g_carB);
        if (next) {
            g_carB = next;
            Logf("split: player 2 now follows car[%d]", IndexOfCar(next));
            HudStateNewCarP2();
        }
    }
    // F2: give player 2 a fresh camera, copied from player 1's as it is now.
    if (InterlockedExchange(&g_resetCam2, 0) && VtRva(ctl) == RVA_VT_CARCAMERA) {
        memcpy(g_ctrl2, ctl, CARCAM_SIZE);
        for (int i = 1; i < NUM_CAMERAS; i++)
            memcpy(g_ctx[1].cam[i], *Field(vm, VM_CAMERAS + 8 * i), CAMERA_SIZE);
        // The render camera is left alone if player 2's is the one on screen
        // right now; the next frame update rebuilds it from the new cameras.
        if (g_loadedRender == 0) {
            memcpy(g_ctx[1].cam[0], *Field(vm, VM_CAMERAS), CAMERA_SIZE);
            g_ctx[1].interpTime = *(double *)Ptr(RVA_INTERP_TIME);
        }
        Logf("split: player 2 camera reset");
    }
    *Field(g_ctrl2, CARCAM_TARGET_CAR) = g_carB;

    SwitchSim(1);
    void *save30 = *Field(vm, VM_ACTIVE_CONTROLLER), *save38 = *Field(vm, VM_CAR_CAMERA);
    *Field(vm, VM_ACTIVE_CONTROLLER) = g_ctrl2;
    *Field(vm, VM_CAR_CAMERA)        = g_ctrl2;
    if (active) *active = p2idx;
    if (p2dev) MaskDevices(&mask, p2dev, NULL);
    TickOnePlayer(vm, frame, 1);
    if (p2dev) UnmaskDevices(&mask);
    if (active) *active = savedActive;
    *Field(vm, VM_ACTIVE_CONTROLLER) = save30;
    *Field(vm, VM_CAR_CAMERA)        = save38;

    // The render camera was not touched: the frame in progress may still be
    // drawing from it.
    SwitchSim(g_framePlayer);
}

// Three keys, and only while the game's own window is in front, so pressing
// F5 in a browser does not change the game. Everything else that used to be on
// a key (camera reset, HUD mode, who drives, which half is on top) was there
// for debugging and is a setting in wfss.ini now.
static int GameInFront(void)
{
    DWORD pid = 0;
    HWND w = GetForegroundWindow();
    if (!w) return 0;
    GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId();
}

static void Hotkeys(void)
{
    static int f5 = 0, f8 = 0, f9 = 0, f6 = 0;
    int d6 = (GetAsyncKeyState(VK_F6) & 0x8000) != 0;
    if (d6 && !f6 && GameInFront()) {
        g_swapPads ^= 1;
        g_p2Pick = NULL;                      // picked again on the next tick, the other way round
        Logf("key: F6, the two players' controllers are swapped");
    }
    f6 = d6;
    int d5 = (GetAsyncKeyState(VK_F5) & 0x8000) != 0;
    int d8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    int d9 = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    int front = (d5 || d8 || d9) ? GameInFront() : 0;
    if (d5 && !f5 && front) {
        g_viewMode = (g_viewMode == 2) ? 0 : 2;
        ConfigSaveInt("ViewMode", g_viewMode);          // remembered for next time
        Logf("key: F5, view=%s", g_viewMode == 2 ? "true proportions with black borders" : "full width");
    }
    if (d8 && !f8 && front) { g_wantSplit = !g_wantSplit; Logf("key: F8, split wanted=%d", g_wantSplit); }
    if (d9 && !f9 && front) InterlockedExchange(&g_nextCarRequest, 1);
    f5 = d5; f8 = d8; f9 = d9;
}

// ---- marker over the other player's car --------------------------------------
// Worked out once per frame for the player whose frame it is, from that
// player's render camera as the frame update has just left it, and drawn by
// the swapchain wrapper when it puts the two halves together.
//
// Camera object: right +0x10, up +0x20, front +0x30, position +0x40 (the
// game hands front, up and position to the sound engine from these), field of
// view +0x78 (radians, top to bottom), aspect ratio where FindAspectField found
// it. Car: position +0x7D0, velocity +0x7E0. The car's numbers are those of
// the end of the last tick, a little ahead of the picture, so the car is moved
// back along its velocity by that much.
#define CAR_POSITION 0x7D0
struct MarkerState { int show; float x, y, size; };
static MarkerState g_marker[2];
static int g_camSign = 1, g_camSignLocked = 0, g_camFrontSeen = 0, g_camBackSeen = 0;
// Whether +0x78 is the whole top-to-bottom angle or half of it could not be
// read out of the renderer. The whole angle fits what is known (30 degrees for
// the chase camera, 45 for a closer one; the half-angle reading would make
// the latter 90 degrees top to bottom). As a check, the player's own car must
// come out inside the picture: if the whole-angle reading puts its centre off
// the bottom or top on most frames, the half-angle reading is taken.
static int g_fovHalf = 0, g_fovOutside = 0;

static void MarkerUpdate(void *vm, uint8_t *frame, int player)
{
    MarkerState *m = &g_marker[player & 1];
    m->show = 0;
    if (!g_cfg.marker || !g_split || vm != g_vm) return;
    uint8_t *cam   = (uint8_t *)*Field(vm, VM_CAMERAS);
    uint8_t *own   = (uint8_t *)(player ? g_carB : g_carA);
    uint8_t *other = (uint8_t *)(player ? g_carA : g_carB);
    if (!cam || !own || !other || own == other || IndexOfCar(own) < 0 || IndexOfCar(other) < 0) return;
    if (!Readable(cam, 0x90) || !Readable(other + CAR_POSITION, 0x20) || !Readable(own + CAR_POSITION, 12)) return;
    const float *R = (const float *)(cam + 0x10), *U = (const float *)(cam + 0x20),
                *F = (const float *)(cam + 0x30), *P = (const float *)(cam + 0x40);
    const float *op = (const float *)(other + CAR_POSITION), *ov = (const float *)(other + CAR_VELOCITY);
    const float *wp = (const float *)(own + CAR_POSITION);

    double ahead = 0;
    if (frame && Readable(frame, 0xF0)) {
        ahead = (*(double *)(frame + 0x38) + (double)*(float *)(frame + 0x30))
              - ((double)*(float *)(frame + 0xE0) + *(double *)(frame + 0xE8));
        if (!(ahead > 0 && ahead < 0.1)) ahead = 0;
    }
    float d[3], o[3];
    for (int i = 0; i < 3; i++) { d[i] = op[i] - ov[i] * (float)ahead - P[i]; o[i] = wp[i] - P[i]; }

    // Which way the camera looks along its third axis is settled by the
    // player's own car, which a chase camera always has in front of it.
    float zo = o[0] * F[0] + o[1] * F[1] + o[2] * F[2];
    float fovRaw = *(float *)(cam + 0x78);
    if (!g_camSignLocked) {
        if (zo > 4.f) g_camFrontSeen++; else if (zo < -4.f) g_camBackSeen++;
        if ((zo > 4.f || zo < -4.f) && fovRaw > 0.1f && fovRaw < 1.5f) {
            float oyc = o[0] * U[0] + o[1] * U[1] + o[2] * U[2];
            float nyWhole = oyc / ((zo < 0 ? -zo : zo) * (float)tan((double)fovRaw * 0.5));
            if (nyWhole < -1.0f || nyWhole > 1.0f) g_fovOutside++;
        }
        if (g_camFrontSeen + g_camBackSeen >= 120) {
            g_camSign = g_camBackSeen > g_camFrontSeen ? -1 : 1;
            g_camSignLocked = 1;
            g_fovHalf = g_cfg.markerFov == 2 || (g_cfg.markerFov == 0 && g_fovOutside > 60);
            Logf("marker: the camera looks along %s of its third axis (own car in front on %d frames, behind on %d); "
                 "field of view read as the %s angle (own car outside the picture on %d of those frames otherwise)",
                 g_camSign > 0 ? "the positive side" : "the negative side", g_camFrontSeen, g_camBackSeen,
                 g_fovHalf ? "half" : "whole", g_fovOutside);
        }
    }
    float x = (d[0] * R[0] + d[1] * R[1] + d[2] * R[2]) * (float)g_camSign;
    float y =  d[0] * U[0] + d[1] * U[1] + d[2] * U[2] + 1.5f;       // a metre and a half above the car, as the camera sees "above"
    float z = (d[0] * F[0] + d[1] * F[1] + d[2] * F[2]) * (float)g_camSign;

    float fov = *(float *)(cam + 0x78);
    float aspect = g_aspectOff ? *(float *)(cam + g_aspectOff) : 0.f;
    if (!(aspect > 0.5f && aspect < 8.f)) {
        LONG w = g_bbWidth, h = g_bbHeight;
        aspect = (w > 0 && h > 0) ? (float)w / (float)h : 16.f / 9.f;
    }
    if (!(fov > 0.1f && fov < 2.6f)) return;
    int half = g_camSignLocked ? g_fovHalf : (g_cfg.markerFov == 2);
    if (half && fov > 1.5f) half = 0;
    float t = (float)tan((double)fov * (half ? 1.0 : 0.5));
    if (g_markerLogLeft > 0) {
        static int frames = 0;
        if (++frames >= 240) {
            frames = 0; g_markerLogLeft--;
            float ox = o[0] * R[0] + o[1] * R[1] + o[2] * R[2], oy = o[0] * U[0] + o[1] * U[1] + o[2] * U[2];
            Logf("marker: player %d's camera: field of view %.4f, aspect %.4f; own car %.1f m ahead, at (%.2f, %.2f) of the "
                 "half-frame; other car %.1f m ahead, at (%.2f, %.2f); car numbers %.1f ms ahead of the picture",
                 player + 1, fov, aspect, zo, zo ? ox / (zo * t * aspect) : 0.f, zo ? oy / (zo * t) : 0.f,
                 z, z ? x / (z * t * aspect) : 0.f, z ? y / (z * t) : 0.f, ahead * 1000.0);
        }
    }
    if (z < 1.5f) return;                            // behind the camera, or on top of it
    float nx = x / (z * t * aspect), ny = y / (z * t);
    if (nx < -1.25f || nx > 1.25f || ny < -1.25f || ny > 1.25f) return;
    m->x = nx; m->y = ny;
    // its height as a fraction of the frame's: the size of something 1.1 m
    // across at that distance, kept between 2.8% and 12% so it is neither a
    // speck far away nor a wall up close
    float size = 1.1f / (z * t) * 0.5f;
    if (size < 0.028f) size = 0.028f;
    if (size > 0.12f)  size = 0.12f;
    m->size = size * (float)g_cfg.markerSize / 100.f;
    m->show = 1;
}

// ---- player 2's Start button ------------------------------------------------
// The game-flow script pauses on the Start button (action 0x18). Whether it
// sees the press on player 2's pad is not known, so this only steps in when
// the game has not reacted: 0.6 s after the press, if the simulation is still
// in the state it was in (running, or stopped), the Escape key is pressed for
// the player - the keyboard's pause and resume.
static void SendScanKey(int scan, int up)
{
    INPUT in; ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD;
    in.ki.wScan = (WORD)scan;
    in.ki.dwFlags = KEYEVENTF_SCANCODE | (up ? KEYEVENTF_KEYUP : 0);
    SendInput(1, &in, sizeof(in));
}
static int GameInFront(void);
static void P2PauseButton(void)
{
    // First build of this (25 Nov): waited 0.6 s to see whether the game paused
    // by itself before pressing Escape. The log showed the game does nothing
    // with Start on player 2's pad during a race, and the wait made the button
    // feel dead - a second press then closed the menu again. Now: racing, the
    // press pauses at once; in the pause menu the game gets half a second to
    // act on the press itself and only then is Escape pressed to resume; and
    // after either, the button is ignored for 1.2 s.
    static int was = 0, slot = -1, pausedWas = 0, lines = 0;
    static ULONGLONG pressedAt = 0, upAt = 0, lastTickAt = 0, quietUntil = 0;
    static LONG lastTicks = 0;
    ULONGLONG now = GetTickCount64();
    if (upAt && now >= upAt) { SendScanKey(0x01, 1); upAt = 0; }
    LONG ticks = g_tickTotal;
    if (ticks != lastTicks || !lastTickAt) { lastTicks = ticks; lastTickAt = now; }
    int paused = now - lastTickAt > 200;             // no simulation tick for a fifth of a second
    if (paused != pausedWas) {
        pausedWas = paused;
        if (g_split && lines < 40) { lines++; Logf("pause: the game has %s", paused ? "stopped the simulation (paused)" : "resumed"); }
        if (!paused) g_relisten = 1;                 // the second listener is put back in case the pause dropped it
    }
    if (!g_cfg.p2Pause || !g_split) { was = 0; pressedAt = 0; return; }
    // Player 2's pad as XInput numbers it. Kept from the last time it could be
    // worked out: in menus the game may list that pad as switched off.
    void *dev = SelectP2Device();
    int k = 0;
    for (int i = 0; i < 12 && dev; i++) {
        void *c = InputCtl(i);
        if (!c || VtRva(c) != RVA_VT_XINPUT) continue;
        if (c == dev) { if (k <= 3) slot = k; break; }
        k++;
    }
    if (slot < 0) return;
    int down = (PadButtons(slot) & 0x0010) != 0;     // XINPUT_GAMEPAD_START
    int edge = down && !was;
    was = down;
    if (now < quietUntil) { pressedAt = 0; return; }
    if (edge) {
        if (!paused) {
            if (GameInFront()) {
                SendScanKey(0x01, 0); upAt = now + 60; quietUntil = now + 1200;
                if (lines < 40) { lines++; Logf("pause: Start on player 2's pad (XInput pad %d): Escape pressed to pause", slot); }
            }
        } else {
            pressedAt = now;
        }
    }
    if (pressedAt && now - pressedAt >= 500) {
        pressedAt = 0;
        if (paused && GameInFront()) {
            SendScanKey(0x01, 0); upAt = now + 60; quietUntil = now + 1200;
            if (lines < 40) { lines++; Logf("pause: Start on player 2's pad in the pause menu: Escape pressed to resume"); }
        }
    }
}

// ---- player 2's name ---------------------------------------------------------
// The rules script keeps each car's driver name in its record (text field at
// +0x80: length, then a pointer at +0x88) and the position list and results
// are written from those records. Player 2's car comes with an AI driver's
// name; it is replaced here with the game's own "set this text" routine
// (0xE369C0), once a second in case the script writes it again.
#define RVA_TEXT_ASSIGN 0xE369C0
// Writes the name into one car record. Returns 1 if it was changed.
static int NameSet(uint8_t *rec, int b, const char *where)
{
    if (!rec || !Readable(rec + 0x80, 0x20)) return 0;
    int len = *(int *)(rec + 0x80);
    const char *cur = *(const char **)(rec + 0x88);
    static int refused = 0, lines = 0;
    int empty = len == 0 && (!cur || (Readable(cur, 1) && cur[0] == 0));     // an AI car may have none: the list then uses "ai name index" (+0x9A)
    if (!empty && (len <= 0 || len > 64 || !cur || !Readable(cur, (size_t)len + 1) || cur[len] != 0 || (int)strlen(cur) != len)) {
        if (refused < 3) { refused++; Logf("name: car[%d]'s record in %s does not hold a name where one is expected (length %d, text %p); left alone", b, where, len, cur); }
        return 0;
    }
    if (!empty && strcmp(cur, g_cfg.p2Name) == 0) return 0;
    if (lines < 12) { lines++; Logf("name: car[%d] \"%.40s\" (ai name index %d) in %s (record %p) is now \"%s\"", b, empty ? "" : cur,
                                    (int)*(short *)(rec + 0x9A), where, rec, g_cfg.p2Name); }
    typedef void (__fastcall *PFN_TextAssign)(void *field, const char *text);
    ((PFN_TextAssign)Ptr(RVA_TEXT_ASSIGN))(rec + 0x80, g_cfg.p2Name);
    return 1;
}
static int NameWanted(void)
{
    if (!g_cfg.p2Name[0] || !g_split || !g_p2DroveRace) return 0;
    // Not in the first seconds of a split: while an event loads the split can
    // come on for a moment before the rules script has set its records up.
    return GetTickCount64() - g_splitOnAt >= 3000 && Racing();
}
static void P2NameApply(void)              // once a second, from the frame update
{
    if (!NameWanted()) return;
    int b = P2CarIndex();
    if (b >= 0) NameSet(PartEntry(b), b, "the rules' table");
}
// The first version only wrote the record above, and the screen kept the AI
// driver's name (26 Nov). The hud script reads names from its own block of car
// records, "gameplay_rule_data" as its API hands it out (slot 0xFD50; the block
// is a data pointer and a count, records of 0x110 bytes, 0x852640), so the name
// goes in there as well. Called inside a HUD call.
static void HudNameApply(void)
{
    static ULONGLONG last = 0;
    ULONGLONG now = GetTickCount64();
    if (now - last < 1000) return;
    last = now;
    if (!NameWanted()) return;
    int b = P2CarIndex();
    uint8_t *api = *(uint8_t **)Ptr(RVA_HUD_API_PTR);
    if (b < 0 || !api || !Readable(api + 0xFD50, 8)) return;
    typedef uint8_t *(__fastcall *PFN_Block)(const char *name);
    PFN_Block find = *(PFN_Block *)(api + 0xFD50);
    if (!find) return;
    uint8_t *block = find("gameplay_rule_data");
    if (!Readable(block, 0x10)) return;
    uint8_t *data = *(uint8_t **)block;
    int count = *(int *)(block + 8);
    static int told = 0;
    if (!told) { told = 1; Logf("name: the hud's car records are at %p (%d of them); the rules' table has car[%d] at %p", data, count, b, PartEntry(b)); }
    if (!data || b >= count || count > 64) return;
    NameSet(data + (size_t)b * CARDATA_SIZE, b, "the hud's block");
}

// Once per rendered frame. Frames alternate between the two players; each
// frame's finished picture is filed under its player by the swapchain wrapper.
static void __fastcall h_Update(void *vm, void *frame)
{
    InterlockedIncrement(&c_update);
    {
        LONGLONG t = Now();
        if (g_frameLast) {
            LONGLONG gap = t - g_frameLast;
            if (gap > g_gapWorst) g_gapWorst = gap;
            if (Ms(gap) > 25.0) g_gapSlow++;
        }
        g_frameLast = t;
    }
    Hotkeys();
    TrackFinish();
    UpdateListener2();

    if (!g_updateThread) g_updateThread = GetCurrentThreadId();
    if (g_split && vm == g_vm) {
        if (g_needDrain) Drain();
        g_framePlayer ^= 1;
        SwitchTo(g_framePlayer);
        PushLabel(g_framePlayer);
        int p = g_framePlayer & 1;
        if (g_ownLast[p] && g_frameLast - g_ownLast[p] > g_ownGapWorst[p]) g_ownGapWorst[p] = g_frameLast - g_ownLast[p];
        g_ownLast[p] = g_frameLast;
        g_ownFrames[p]++;
    } else {
        g_framePlayer = 0;
        g_ownLast[0] = g_ownLast[1] = 0;
    }
    TIMED(t_update, o_Update(vm, frame));
    g_ticksThisFrame[0] = g_ticksThisFrame[1] = 0;      // the next tick is the first of a new frame

    // Full view: project this frame with twice the aspect ratio, so that
    // scaling it into a half-height band gives correct proportions.
    if (g_split && vm == g_vm && g_aspectOff) {
        float *a = (float *)((uint8_t *)*Field(vm, VM_CAMERAS) + g_aspectOff);
        *a = (g_viewMode == 0) ? g_aspectOrig * 2.0f : g_aspectOrig;
    }
    if (g_split) MarkerUpdate(vm, (uint8_t *)frame, g_framePlayer & 1);
    P2PauseButton();

    ULONGLONG now = GetTickCount64();
    if (!g_lastStat) g_lastStat = now;
    if (now - g_lastStat >= 1000) {
        LONG t = InterlockedExchange(&c_tick, 0), u = InterlockedExchange(&c_update, 0),
             p = InterlockedExchange(&g_presentCount, 0);
        double hudMs = Ms(t_hud.ticks), dmgMs = Ms(t_damage.ticks);
        static int splitWas = 0, splitSecs = 0, hudSlow = 0;
        static double hudBase = -1.0;                 // ms per frame without the player 2 HUD
        if (g_split != splitWas) { splitWas = g_split; splitSecs = 0; }
        if (g_split) splitSecs++;
        LogEqualStats();
        P2NameApply();
        int verbose = g_statLines < 15 || (g_split && splitSecs <= 45) || (g_statLines % 10) == 0;
        if (verbose) {
            Logf("rate: frames=%ld presents=%ld simTicks=%ld race=%d split=%d", u, p, t, Racing(), g_split);
            if (g_split)
                Logf("time: per second, ms (calls): hud=%.1f (%ld) damage=%.1f (%ld) camTick=%.1f (%ld) "
                     "camUpdate=%.1f (%ld) p1input=%.1f (%ld) p2input=%.1f (%ld) compose=%.1f (%ld) hudMode=%d hudBaseline=%.2f ms/frame",
                     hudMs, t_hud.calls, dmgMs, t_damage.calls, Ms(t_tick.ticks), t_tick.calls,
                     Ms(t_update.ticks), t_update.calls, Ms(t_player1.ticks), t_player1.calls,
                     Ms(t_apply2.ticks), t_apply2.calls, Ms(g_tCompose.ticks), g_tCompose.calls, g_hudMode, hudBase);
            if (g_split)
                Logf("pace: longest gap between frames %.1f ms, %d over 25 ms; player 1 %d frames (longest gap %.1f ms), "
                     "player 2 %d frames (longest gap %.1f ms); HUD hook %.1f ms in all, longest call %.2f ms; longest tick %.2f ms; "
                     "frames with two or more ticks %ld; frames kept back for their pair %ld; waiting in Present %.1f ms (%ld)",
                     Ms(g_gapWorst), g_gapSlow, g_ownFrames[0], Ms(g_ownGapWorst[0]), g_ownFrames[1], Ms(g_ownGapWorst[1]),
                     Ms(g_hudAll), Ms(g_hudWorst), Ms(g_tickWorst), InterlockedExchange(&g_multiTickFrames, 0),
                     InterlockedExchange(&g_heldPresents, 0), Ms(g_tPresent.ticks), g_tPresent.calls);
            if (g_split) {
                LONG blocked = InterlockedExchange(&g_aiShiftsBlocked, 0);
                if (blocked) Logf("p2: dropped %ld gear change(s) from the AI for player 2's car", blocked);
                LONG resets = InterlockedExchange(&g_aiResetsBlocked, 0);
                if (resets) Logf("p2: dropped %ld car reset(s) from the AI for player 2's car", resets);
                Logf("labels: queue depth at present 0:%ld 1:%ld 2:%ld 3:%ld 4+:%ld  drains=%ld (timed out %ld)  "
                     "update thread %lu, present thread %lu",
                     g_depthHist[0], g_depthHist[1], g_depthHist[2], g_depthHist[3], g_depthHist[4],
                     g_drains, g_drainTimeouts, g_updateThread, g_presentThread);
                memset(g_depthHist, 0, sizeof(g_depthHist));
            }
        }
        // Safety net: if the player 2 HUD costs several times what the HUD
        // normally costs per frame, turn it off rather than leave the game slow.
        double perFrame = u > 0 ? (hudMs + dmgMs) / (double)u : 0.0;
        if (!(g_split && g_hudMode != 0)) {
            if (u >= 10) hudBase = hudBase < 0 ? perFrame : hudBase * 0.8 + perFrame * 0.2;
            hudSlow = 0;
        } else {
            double limit = hudBase > 0 ? hudBase * 4.0 : 4.0;
            if (limit < 2.0) limit = 2.0;
            if (perFrame > limit && hudMs + dmgMs > 200.0) {
                if (++hudSlow >= 2) {
                    // This used to switch player 2's HUD off for the rest of the
                    // session (the key that switched it back on is long gone).
                    // At 150+ frames a second the HUD passes legitimately add
                    // up to this much, so it is only noted now.
                    static int notes = 0;
                    if (notes < 10) { notes++; Logf("hud: the HUD scripts cost %.1f ms a frame with both HUDs on (%.1f ms in this second)",
                                                    perFrame, hudMs + dmgMs); }
                    hudSlow = 0;
                }
            } else hudSlow = 0;
        }
        memset(&t_hud, 0, sizeof(t_hud)); memset(&t_damage, 0, sizeof(t_damage));
        memset(&t_tick, 0, sizeof(t_tick)); memset(&t_update, 0, sizeof(t_update));
        memset(&t_apply2, 0, sizeof(t_apply2)); memset(&t_player1, 0, sizeof(t_player1));
        g_tCompose.ticks = 0; g_tCompose.calls = 0;
        g_tPresent.ticks = 0; g_tPresent.calls = 0;
        g_gapWorst = g_ownGapWorst[0] = g_ownGapWorst[1] = g_hudWorst = g_tickWorst = g_hudAll = 0;
        g_gapSlow = g_ownFrames[0] = g_ownFrames[1] = 0;
        g_statLines++;
        g_lastStat = now;
    }
}

int EngineSplitActive(void)  { return g_split; }
int EnginePairFrames(void)   { return g_cfg.pairFrames && g_split; }
int EngineMarker(int half, float *x, float *y, float *size, unsigned *rgb)
{
    const MarkerState *m = &g_marker[(half ^ g_labelFlip) & 1];
    if (!g_split || !g_cfg.marker || !m->show) return 0;
    *x = m->x; *y = m->y; *size = m->size;
    *rgb = (unsigned)(g_cfg.markerColor >= 0 ? g_cfg.markerColor : g_cfg.mapColor) & 0xFFFFFF;
    return 1;
}
// 0 = scale whole frames into the halves, 1 = copy the middle band.
// Full view is only offered when the aspect ratio can be corrected.
// 0 = full width (rendered at double aspect ratio, needs the aspect field),
// 2 = true proportions with black borders left and right, 1 = cropped band.
int EngineViewMode(void)
{
    if (g_viewMode == 2) return 2;
    return (g_viewMode == 0 && g_aspectOff) ? 0 : 1;
}


// ---- install --------------------------------------------------------------
static int Hook(unsigned rva, void *detour, void **orig, const char *what)
{
    void *target = Ptr(rva);
    MH_STATUS s = MH_CreateHook(target, detour, orig);
    if (s == MH_OK) s = MH_EnableHook(target);
    Logf("engine: hook %s at exe+0x%X: %s", what, rva, MH_StatusToString(s));
    return s == MH_OK;
}

void EngineInit(void)
{
    static int tried = 0;
    if (tried) return;
    tried = 1;
    InitializeCriticalSection(&g_qLock);
    g_qReady = 1;

    g_base = (uint8_t *)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)g_base;
    IMAGE_NT_HEADERS *nt  = (IMAGE_NT_HEADERS *)(g_base + dos->e_lfanew);
    unsigned ts = nt->FileHeader.TimeDateStamp, sz = nt->OptionalHeader.SizeOfImage;
    Logf("engine: exe base=%p TimeDateStamp=0x%08X SizeOfImage=0x%08X", g_base, ts, sz);
    if (ts != WF_TIMEDATESTAMP || sz != WF_SIZEOFIMAGE) {
        Logf("engine: this is not the Wreckfest build the mod knows (wanted 0x%08X / 0x%08X). "
             "No engine hooks installed.", WF_TIMEDATESTAMP, WF_SIZEOFIMAGE);
        return;
    }
    if (!g_cfg.engineHooks) { Logf("engine: EngineHooks=0, skipping"); return; }
    g_wantSplit = g_cfg.split;
    g_p2Drives  = g_cfg.p2Drives;
    g_camPerPlayer = g_cfg.camPerPlayer;
    g_viewMode  = (g_cfg.viewMode >= 0 && g_cfg.viewMode <= 2) ? g_cfg.viewMode : 0;
    g_labelFlip = g_cfg.swapHalves ? 1 : 0;
    g_hudMode   = (g_cfg.p2Hud >= 0 && g_cfg.p2Hud <= 2) ? g_cfg.p2Hud : 1;

    MH_STATUS s = MH_Initialize();
    if (s != MH_OK && s != MH_ERROR_ALREADY_INITIALIZED) {
        Logf("engine: MinHook init failed: %s", MH_StatusToString(s));
        return;
    }
    int ok = 0;
    ok += Hook(RVA_VIEWMGR_TICK,   (void *)&h_Tick,   (void **)&o_Tick,   "ViewManager::Tick");
    ok += Hook(RVA_VIEWMGR_UPDATE, (void *)&h_Update, (void **)&o_Update, "ViewManager::Update");
    ok += Hook(RVA_PLAYER_UPDATE,  (void *)&h_PlayerUpdate, (void **)&o_PlayerUpdate, "PlayerControl::Update");
    ok += Hook(RVA_BASECTL_APPLY,  (void *)&h_Apply,        (void **)&o_Apply,        "BaseController::Apply");
    ok += Hook(RVA_BASECTL_SETGEAR,(void *)&h_SetGear,      (void **)&o_SetGear,      "BaseController::SetGear");
    if (g_cfg.hudHooks) {
        ok += Hook(RVA_GET_LOCAL_CAR,   (void *)&h_GetLocalCar,  (void **)&o_GetLocalCar,  "GetLocalPlayerCarIndex");
        ok += Hook(RVA_MACHINE_HUD,     (void *)&h_HudEntry,     (void **)&o_HudEntry,     "hud script entry");
        ok += Hook(RVA_MACHINE_DAMAGE,  (void *)&h_DamageEntry,  (void **)&o_DamageEntry,  "damage script entry");
    }
    ok += Hook(RVA_FRAME_PHASE,     (void *)&h_FramePhase, (void **)&o_FramePhase, "per-frame car phases (rumble)");
    ok += Hook(RVA_API_NEXT_CARCAM, (void *)&h_NextCarCam, (void **)&o_NextCarCam, "script API: next car camera");
    int extra = 0;
    if (g_cfg.hudHooks) {
        ok += Hook(RVA_MACHINE_RULES, (void *)&h_RulesEntry, (void **)&o_RulesEntry, "rules script entry");
        if (g_cfg.mapMark) {
            ok += Hook(RVA_HUD_MINIMAP, (void *)&h_Minimap, (void **)&o_Minimap, "hud: minimap layout");
            extra += 1;
        }
        if (g_cfg.p2Event) {
            ok += Hook(RVA_GET_DRIVER_TYPE, (void *)&h_DriverType, (void **)&o_DriverType, "rules: is this car the human's");
            ok += Hook(RVA_IS_FINISHED,     (void *)&h_IsFinished, (void **)&o_IsFinished, "rules: is this car finished");
            extra += 2;
        }
    }
    ok += Hook(RVA_ENGSOUNDS_UPDATE, (void *)&h_EngSoundsUpdate, (void **)&o_EngSoundsUpdate, "EngineSounds::Update");
    ok += Hook(RVA_ENGSOUNDS_AI_UPDATE, (void *)&h_EngSoundsAIUpdate, (void **)&o_EngSoundsAIUpdate, "EngineSoundsAI::Update");
    ok += Hook(RVA_CAN_RESET,       (void *)&h_CanReset,    (void **)&o_CanReset,    "CanReset");
    ok += Hook(RVA_RESET_CORE,      (void *)&h_ResetCore,   (void **)&o_ResetCore,   "ResetCar");
    ok += Hook(RVA_API_RESET_CAR,   (void *)&h_ApiResetCar, (void **)&o_ApiResetCar, "script API: reset car");
    ok += Hook(RVA_BASECTL_RESET,   (void *)&h_CtlReset,    (void **)&o_CtlReset,    "BaseController::Reset");
    ok += Hook(RVA_API_ALT_CAMERA,  (void *)&h_AltCamera,   (void **)&o_AltCamera,   "script API: other camera mode");
    int want = (g_cfg.hudHooks ? 18 : 14) + extra;
    if (g_cfg.p2EqualCar) {
        ok += Hook(RVA_AI_SET_TORQUE, (void *)&h_AiSetTorque, (void **)&o_AiSetTorque, "AI: engine torque multiplier");
        ok += Hook(RVA_AI_SET_GRIP,   (void *)&h_AiSetGrip,   (void **)&o_AiSetGrip,   "AI: grip aid");
        ok += Hook(RVA_MECH_EFFECT,   (void *)&h_MechEffect,  (void **)&o_MechEffect,  "part damage effect");
        ok += Hook(RVA_CAR_TICK,      (void *)&h_CarTick,     (void **)&o_CarTick,     "car tick (collision class)");
        want += 4;
        if (g_cfg.p2EqualCar >= 2) {
            ok += Hook(RVA_CREATE_CAR,       (void *)&h_CreateCar,   (void **)&o_CreateCar,   "create car");
            ok += Hook(RVA_CAR_BUILD_CONFIG, (void *)&h_BuildConfig, (void **)&o_BuildConfig, "car configuration");
            ok += Hook(RVA_CREATE_CAR_BG,    (void *)&h_CreateCarBg, (void **)&o_CreateCarBg, "create car in the background");
            want += 3;
        }
    }
    // Wrong-way sign. hud::UpdatePlayerEvents starts the sign's fade over
    // whenever the car it is showing differs from the one it showed last
    // (0x87D9CD: cmp hudCar, [0x125D3D4]; je +0x1B). With two HUDs taking turns
    // that is every frame, and the sign never appears. Its state is kept per
    // player by the mod already, so the restart is skipped: je becomes jmp.
    if (g_cfg.hudHooks && g_cfg.wrongWay && g_cfg.p2Notify) {
        static const unsigned char want8[8] = {0x3B, 0x0D, 0x01, 0xFA, 0x9D, 0x00, 0x74, 0x1B};
        unsigned char *site = (unsigned char *)Ptr(0x87D9CD);
        DWORD old = 0;
        if (Readable(site, 8) && memcmp(site, want8, 8) == 0 && VirtualProtect(site + 6, 1, PAGE_EXECUTE_READWRITE, &old)) {
            site[6] = 0xEB;
            VirtualProtect(site + 6, 1, old, &old);
            FlushInstructionCache(GetCurrentProcess(), site + 6, 1);
            Logf("engine: wrong-way sign: the per-frame restart of its fade is switched off");
        } else {
            Logf("engine: wrong-way sign: the code is not what was expected at exe+0x87D9CD; left alone");
        }
    }
    Logf("engine: %d/%d hooks installed. Keys: F5 full width / black borders, F6 swap the players' controllers, "
         "F8 split on/off, F9 next car for player 2.", ok, want);
}

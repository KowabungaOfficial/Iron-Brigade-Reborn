// Iron Brigade Reborn  -  drop-in dinput8.dll
// Addresses in the code are for the 21 May 2015 build (link stamp 1432243345); VA() translates them for the
// 25 September 2015 build (1443173528) with the table in addr_sept.h.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#ifndef IBR_VERSION
#define IBR_VERSION "3.6.0"          // also in README.md and README.txt
#endif
#define IBR_WIDE2(s) L##s
#define IBR_WIDE(s) IBR_WIDE2(s)
#define IBR_VERSIONW IBR_WIDE(IBR_VERSION)
struct Settings {
    int   frameRate = 120;      // simulation + render rate; applied at startup only
    int   dof = 0, vignette = 0;                 // lens effects (off by default)
    int   colorGrade = 1, fog = 1;
    float bloomStrength = 1.0f;
    float shadowDistance = 1.0f, drawDistance = 1.0f, lodDistance = 1.0f, grass = 1.0f;
    int   anisotropy = 16;
    int   showFps = 0;
    int   morePads = 1;         // read every controller through SDL (otherwise only the game's own XInput)
    int   buttonIcons = 0;      // 0 follow the pad in use, 1 Xbox, 2 PlayStation
    int   ssaa = 1;             // supersampling: 1 off, 2 (twice as wide), 4 (twice as wide and high)
    int   borderless = 0;       // the game's windowed mode without a frame, covering the screen
    int   menuKey = VK_F10;
    int   grassReach = 0;       // 0 each kind of grass at its own distance, 1 to 176 units, 2 to 336, 3 to 496
    int   grassBright = 50;     // grass brightness in percent; 100 is the game's own (lit without shadows, it glows on sunny maps)
    int   smoke = 1;            // smoke and dust clouds (the game's alpha-blended particles) drawn
    int   shadowRes = 0;        // sun shadow maps: 0 the game's 1216 x 1216 per cascade, 1 twice as fine (2432 x 2432)
    float padSens = 8.5f;       // camera turn speed with a controller, on the game's Mouse Sensitivity scale (3 to 12)
    int   gyroMode = 0;         // gyro aiming: 0 off, 1 always, 2 only while aiming (left trigger, or looking through a scope)
    float gyroSens = 1.0f;      // 1: the camera turns as far as the controller
    int   gyroSpace = 0;        // which turns count: 0 player space, 1 world space, 2 local yaw, 3 local roll
    int   splitLayout = 0;      // split screen with two players: 0 one above the other, 1 side by side
    int   taa = 0;              // temporal anti-aliasing (off by default)
    int   taaSharp = 50;        // TAA Sharpness, 0 (none) to 100
    int   netMode = 0;          // online play: 0 Internet (the host's game is the server), 1 P2P, 2 your network (LAN), 3 Steam
    int   netPort = 28650;      // the host's game port (TCP)
    uint32_t netKey = 0;        // who this player is online when Steam is not signed in
    int   hudEdges = 1;         // on a screen wider than 16:9: the HUD's side elements at the screen's edges (0: in the middle 16:9)
    int   updateCheck = 1;      // look on GitHub for a newer version after the start, and offer it on the main menu
    int   vulkan = 1;           // draw through DXVK (Direct3D 9 on Vulkan) from the dxvk folder (default); off: Windows' Direct3D 9. Next start.
};
extern Settings cfg;
extern int   g_activeRate;       // the game's updates per second right now (30 = untouched; online: the host's)
extern int   g_ownRate;          // this player's own frame rate in this run (what they see at most, also online)
bool SimSetRate(int rate);       // the game's thread only
void SimRateSync();              // the game's thread: switch to the rate this game should run at
int  OnlineTargetRate(bool* now); // the rate this game should update at online (0: its own); now: switch at once, not at the next load
bool OnlineTogether();           // in an online game with other players
void OnlineWorldSeen(bool between);
void OnlineRateChanged(int rate);
extern "C" uint8_t g_drawEveryPass;   // the game draws a frame on every pass of its loop, not only after an update
extern bool  g_exeOk, g_simPatched, g_gfxPatched;
extern char  g_status[256];
extern uintptr_t g_delta;        // ASLR slide
uintptr_t VA(uintptr_t a);
extern int g_build;             // 0 unknown, 5 May 2015, 9 September 2015
template<class T> static inline T& MEM(uintptr_t a) { return *(T*)VA(a); }

void Log(const char* fmt, ...);
void LoadSettings();
void SaveSettings();

// patches.cpp
bool ApplyPatches(HMODULE exe);
uint8_t* Profile();              // player options block (shifted so field offsets match the May build), or null
uint8_t* Engine();               // renderer settings block, or null
uint32_t WorldTicks();
extern volatile LONG g_requestSaveOptions;
extern volatile LONG g_optionsMenuOpen;

bool PokePtr(uintptr_t at, void* value);
bool PokeBytes(uintptr_t at, const void* p, size_t n);
void ShadowResChoose(unsigned maxTexW, unsigned maxTexH);   // once the device exists, before the game makes its shadow map
const void* ShadowResShader(const void* code, void*& tmp);   // a copy of a shader with the shadow map size changed, or the code as is

// main.cpp
bool HookImport(HMODULE exe, const char* dll, const char* fn, void* to, void** was = nullptr);
bool HookOrdinal(HMODULE exe, const char* dll, int ord, void* to, void** was);

// menu.cpp, pad.cpp
void InstallMenu(HMODULE exe);
void InstallPads(HMODULE exe);
void PadPump();
void PadKeepConnected(bool on);           // split screen: pad slot 1 always present
void PadTap(WORD buttons, DWORD ms);      // split screen: press buttons in pad slot 1 for a moment
enum { kPadXbox = 0, kPadPlayStation = 1, kPadNintendo = 2, kPadOther = 3 };
struct PadInfo { int slot, kind; bool mapped; char name[80]; };
int  PadList(PadInfo* out, int max);       // connected controllers
bool PadsBySdl();                          // SDL is reading the controllers
// gyro.cpp: gyro aiming
enum { kCalNone = 0, kCalRunning = 1, kCalDone = 2, kCalMoved = 3, kCalNoGyro = 4 };
void InstallGyro();
void GyroCalibrate();                      // measure the gyro's drift now: the controller has to lie still
int  GyroCalState();                       // kCal*: running, or how it ended (for five seconds)
int  GyroCount();                          // connected controllers with a gyro
bool GyroOf(int slot);                     // this one has a gyro (PadInfo::slot)
float SettingVFov();                       // patches.cpp: the FOV setting, in vertical degrees
void PadsQuiet();                          // the game is closing: stop every rumble
bool PadsHideDirectInput();                // the game's own DirectInput pads must be hidden (SDL reads them)
extern volatile LONG g_padKind;            // kind of the pad used last
extern volatile LONG g_padLookTick, g_mouseLookTick;   // when the right stick / the mouse last turned the camera (GetTickCount)
void InstallIcons(HMODULE exe);            // icons.cpp
void* IconSwap(void* texture);
void IconRefresh(void* device);
bool UsePsIcons();
int  IconCount();
void* GameTexture(const char* name);
size_t InflateZ(const uint8_t* src, size_t n, uint8_t* dst, size_t cap);   // menu.cpp
const char* ModDir();                      // main.cpp
void ApplyPreset(int n);         // 1 clean, 2 original, 3 highest, 4 defaults
extern bool g_menuReady, g_nativeMenu;

// display.cpp
void InstallDisplay(HMODULE exe);
void InstallWindow(HMODULE exe);  // the game's window messages (overlay.cpp)
void InstallSound(HMODULE exe);   // the game's sound engine (sound.cpp)
void InstallWide();              // screens wider than 16:9 (wide.cpp)
void WideUpdate();
void DisplayPump();
void DisplayBeforeReset(void* presentParams, HWND deviceWindow);
void DisplayBeforeCreate(void* presentParams, HWND deviceWindow);
void DisplayRequestRebuild();
bool SplitViewHostSize(unsigned* w, unsigned* h);   // splitview.cpp
void DisplayDeviceCaps(UINT maxW, UINT maxH);
void DisplaySetBorderless(bool on);
bool DisplayBorderless();        // the game is in a borderless window right now
int  DisplaySsaaLive();          // supersampling factor in use

// renderer.cpp
struct IDirect3D9;
void RendererEarly();              // DllMain, after LoadSettings
IDirect3D9* RendererCreate(UINT sdk);
int  RendererInUse();              // 0 Windows' Direct3D 9, 1 Vulkan (DXVK), 2 a d3d9.dll in the game folder
bool RendererDxvkFound();
bool RendererRestartPending();     // the Vulkan setting differs from what this run started with
const char* RendererProblem();     // why Vulkan was asked for but not used ("" if it was not)
const char* RendererGpu();

// overlay.cpp
struct IUnknown;
IUnknown* WINAPI Hook_Direct3DCreate9(UINT sdk);
bool OverlayOpen();
void OverlayKeepHooks();           // put the Direct3D hooks back if Windows took them out
bool WritePtr(void** slot, void* value);
extern float g_fps, g_tps;

// split.cpp
void FovChosen(float vertical);        // patches.cpp: the F10 panel set the FOV
float ReticleSpotNow();               // patches.cpp: the reticle's spot for the FOV now (fraction of the screen height), 0 if none
extern int g_player;               // 1 the copy you started, 2-4 a copy started for another player
void SplitEarly();
void SplitSettings();          // after LoadSettings
bool SplitGuest();
bool SplitWindowed(unsigned* w, unsigned* h);   // another player's copy: the size it draws at
void InstallSplit(HMODULE exe);
void SplitPump();
bool SplitStart(int player, int w, int h);
void SplitStop();
void InputInjectKey(int dik, bool down);   // main.cpp: a key for this copy only (split screen)
bool InputReadReal(bool mouse, void* state, DWORD size);   // main.cpp: player 1's own keyboard or mouse, read directly
void InputDrainReal();                     // main.cpp: throw away the buffered keys and mouse events nobody here wants
DWORD InputMouseSize();                    // main.cpp: the size of the game's mouse state (0 until it has read it)
bool InputBlocked();                       // the mod has a screen open over the game: the game gets no input

// ------------------------------------------------------------ split screen input (splitinput.cpp)
// Player 1's copy reads every keyboard, mouse and controller and hands each player's own device to that player's copy.
struct SplitPadIn { WORD b; BYTE lt, rt; SHORT lx, ly, rx, ry; };     // as XInput has it
struct SplitIn {
    volatile LONG kind;          // 0 nothing yet, 1 keyboard and mouse, 2 a controller
    volatile LONG icons;         // kPad*: the button icons that player's controller wants
    volatile LONG seq;           // changes with every write
    SplitPadIn pad;
    uint8_t keys[256];           // keyboard, as DirectInput has it
    volatile LONG mx, my, mz;    // mouse movement so far (totals that only grow)
    uint8_t mb[8];               // mouse buttons
    volatile LONG rumble;        // low << 16 | high: what that player's copy wants (written by that copy)
    volatile LONG gx, gy, gt;    // gyro aiming: turned to the right and up so far (1/8192 degree), microseconds between reports
    volatile LONG zoom;          // that player looks through a scope (written by that copy)
};
SplitIn* SplitNetInput(int player);         // splitnet.cpp: in the shared memory
int  SplitPadOwner(int padId);              // -1 split screen input is off, 0 nobody's, else the player
void SplitPadSeen(int padId, int icons, const char* name, const void* xpad);   // pad.cpp's thread: every controller, every pass
void SplitPadGone(int padId);
void SplitPadBack(int padId, int icons, const char* name);   // takes the seat of a player whose controller is gone, if there is one
void SplitPadOut(int player, int icons, const void* xpad);
bool SplitRumbleFor(int player, WORD* low, WORD* high);
int  SplitKbmOwner();                       // -1 off, 0 nobody, else the player with the keyboard and mouse
bool SplitInputMessage(HWND h, UINT m, WPARAM w, LPARAM l);   // player 1's window: true when the message was used
bool SplitJoinOpen();
// update.cpp: a newer version on GitHub, offered on the title screen's main menu
void UpdateWaitForOld();                    // first thing: the copy that installed an update is still closing
void UpdateCheckNow();
void UpdatePump();                          // the game's thread
void UpdateMenu(bool open);                 // the title screen's main menu opened, or something was chosen in it
bool UpdateOpen();
bool UpdateMessage(HWND h, UINT m, WPARAM w, LPARAM l);
void UpdateDraw(float w, float h);          // render thread, inside an ImGui frame
const char* UpdateStatus();
void SplitJoinDraw(float w, float h);       // render thread, inside an ImGui frame
void SplitInputPump();                      // main thread
void SplitMenuPressed();                    // the game's menu item "Split screen"
bool SplitRunning();
bool GameLua(const char* code, char* out, size_t cap);   // run Lua text in the game (main thread)

// FOV maths, shared with the tests
float HorizontalToVertical(float h, float aspect);
float VerticalToHorizontal(float v, float aspect);

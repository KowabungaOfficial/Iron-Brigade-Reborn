#include "common.h"
#include <initializer_list>
#include <string.h>

#include "addr_sept.h"
#include "smooth.h"

uintptr_t g_delta = 0; int g_build = 0;
uintptr_t VA(uintptr_t a) {
    if (g_build == 9) { int lo = 0, hi = (int)(sizeof kSept / sizeof kSept[0]) - 1; while (lo <= hi) { int m = (lo + hi) / 2; if (kSept[m][0] == a) return kSept[m][1] + g_delta; if (kSept[m][0] < a) lo = m + 1; else hi = m - 1; }
        Log("internal: no address for %06x", (unsigned)a); }
    return a + g_delta;
}
bool  g_exeOk = false, g_simPatched = false, g_gfxPatched = false;
int   g_activeRate = 30;      // the game's updates per second right now (online: the host's)
int   g_ownRate = 30;         // this player's own frame rate, as set when the game started
char  g_status[256] = "";
volatile LONG g_requestSaveOptions = 0, g_optionsMenuOpen = 0;

// Values the patched game code reads instead of its hard-coded 30 Hz constants.
extern "C" {
    float g_rate = 30.0f, g_period = 1.0f / 30.0f;
    float g_flashStep = 1.0f / 30.0f;
    float g_groundTicks = 8.0f, g_fovBlend = 1.0f / 6.0f;
    float g_maxStep = 1.0f / 15.0f, g_maxVFov = 150.0f;
    unsigned g_k = 1;
    uintptr_t g_pWorldMgr, t_flash, t_frame;
    void __cdecl ApplyFrameOverrides(uint8_t* engine, uint8_t* frame);
    void __cdecl MainThreadPump();
}

// ---------------------------------------------------------------- helpers
static bool Poke(uintptr_t a, const void* p, size_t n) {
    DWORD old;
    if (!VirtualProtect((void*)a, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy((void*)a, p, n);
    VirtualProtect((void*)a, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)a, n);
    return true;
}
bool PokeBytes(uintptr_t at, const void* p, size_t n) { return Poke(at, p, n); }
bool PokePtr(uintptr_t at, void* v) { uint32_t x = (uint32_t)(uintptr_t)v; return Poke(at, &x, 4); }
static uint8_t **s_pProfile, **s_pEngine;
static uint8_t* RawProfile() { uint8_t* s = s_pProfile ? *s_pProfile : nullptr; return s ? *(uint8_t**)(s + 0x14) : nullptr; }
uint8_t* Profile() { uint8_t* p = RawProfile(); return p ? p + (g_build == 9 ? 12 : 0) : nullptr; }
uint8_t* Engine() { return s_pEngine ? *s_pEngine : nullptr; }
uint32_t WorldTicks() {
    uint8_t* m = g_pWorldMgr ? *(uint8_t**)g_pWorldMgr : nullptr;
    if (!m) return 0;
    uint8_t** list = *(uint8_t***)(m + 0x10);
    uint32_t count = *(uint32_t*)(m + 8) >> 6;
    if (!list || !count || !list[0]) return 0;
    return *(uint32_t*)(list[0] + 0xa3c);
}

// ---------------------------------------------------------------- patch tables
// F32: the 32-bit address operand at `at` points at the game's constant `was`; repoint it at `to`.
struct F32 { uintptr_t at, was; float* to; };
static const F32 kSimFloats[] = {
    // seconds -> ticks (was "seconds * 30")
#define R(a) { a, 0xbb1b90, &g_rate }
    R(0x412c7f), R(0x4131f5), R(0x413a5f), R(0x4166e8), R(0x42c61f), R(0x451cf8), R(0x48ca5c), R(0x492437),
    R(0x4a13e9), R(0x4aaa87), R(0x4ba1aa), R(0x4ce244), R(0x4ceb90), R(0x4cefbf), R(0x541d79), R(0x548f9c),
    R(0x548fcc), R(0x548ffc), R(0x54902c), R(0x550f89), R(0x551299), R(0x5514b3), R(0x553c2e), R(0x553d02),
    R(0x55cbe4), R(0x55cc81), R(0x564239), R(0x5642a2), R(0x564502), R(0x568aad), R(0x57434b), R(0x8bd680),
    // the simulation clock itself
    R(0x7c6cc5), R(0x7c8731),
#undef R
    { 0x7c6cb5, 0xd03378, &g_period }, { 0x7c8721, 0xd03378, &g_period },
    // ticks -> seconds
    { 0x48ca78, 0xbb0d70, &g_period }, { 0x548fb8, 0xbb0d70, &g_period }, { 0x548fe8, 0xbb0d70, &g_period },
    { 0x549018, 0xbb0d70, &g_period }, { 0x549048, 0xbb0d70, &g_period },
    // HUD / menu animation clock
    { 0x869ba9, 0xbb0d70, &g_flashStep }, { 0x869bd2, 0xbb0d70, &g_flashStep },
    { 0x869c3d, 0xbb0d70, &g_flashStep }, { 0x869e40, 0xbb0d70, &g_flashStep },
    // "airborne for 8 ticks" and the 6-tick FOV blend
    { 0x4eb9dd, 0xbb2030, &g_groundTicks }, { 0x487058, 0xbb398c, &g_fovBlend },
};
// Literal tick counts baked into instructions. at = address of the immediate.
struct I32 { uintptr_t at; uint32_t was; };
static const I32 kSimImm32[] = {
    { 0x40feca, 450 }, { 0x40ff79, 300 }, { 0x516abb, 300 }, { 0x49245b, 6 },  { 0x4ec5c5, 30 }, { 0x5184e4, 15 },
    { 0x518850, 30 },  { 0x565358, 15 },  { 0x5133e9, 15 },  { 0x5164a8, 15 }, { 0x5266df, 45 }, { 0x550eb2, 45 },
    { 0x55127b, 45 },  { 0x55cb43, 150 }, { 0x560c1e, 10 },  { 0x487062, 6 },
    // how many ticks one slow frame may catch up (kept at the same amount of real time)
    { 0x7c6d40, 2 },   { 0x7c8781, 2 },   { 0x7c8776, 8 },
};
struct I8 { uintptr_t at; uint8_t was; };
static const I8 kSimImm8[] = {
    { 0x4aa33f, 3 }, { 0x77a9fb, 16 }, { 0x811817, 15 }, { 0x846a17, 5 }, { 0x846ac5, 15 },
    { 0x84bdbc, 15 }, { 0x84c403, 15 }, { 0x84cf16, 15 },
};
// "chance per tick" dice of perching animals: random & 0x1fff < chance. A wider mask keeps the chance per second.
static const I32 kSimDice[] = { { 0x54f351, 0x1fff }, { 0x54fac0, 0x1fff } };
struct RAW { uintptr_t at; uint8_t n; uint8_t was[8]; };

// ---------------------------------------------------------------- code stubs
#define NAKED extern "C" __attribute__((naked)) void
// Replaces "movss xmm1,[1/30]" before the in-game HUD is advanced: eax = tick now, esi = tick before.
NAKED Stub_HudStep() { __asm__(
    "push eax\n sub eax, esi\n cvtsi2ss xmm1, eax\n pop eax\n"
    "mulss xmm1, dword ptr [_g_period]\n minss xmm1, dword ptr [_g_maxStep]\n maxss xmm1, dword ptr [_g_period]\n"
    "movss dword ptr [_g_flashStep], xmm1\n ret\n"); }
// Wraps the second per-update UI call (menus). Runs once per main-loop pass on the main thread.
NAKED Stub_UiAdvance() { __asm__(
    "cmp dword ptr [esp+8], 0\n jne 1f\n"
    "movaps xmm0, xmm1\n maxss xmm0, dword ptr [_g_period]\n minss xmm0, dword ptr [_g_maxStep]\n"
    "movss dword ptr [_g_flashStep], xmm0\n"
    "1: sub esp, 8\n movss dword ptr [esp], xmm1\n pushad\n call _MainThreadPump\n popad\n"
    "movss xmm1, dword ptr [esp]\n add esp, 8\n jmp dword ptr [_t_flash]\n"); }
// Wraps the function that fills in a frame's render settings: stdcall(engine, dt, frame).
NAKED Stub_FrameSettings() { __asm__(
    "push dword ptr [esp+12]\n push dword ptr [esp+12]\n push dword ptr [esp+12]\n call dword ptr [_t_frame]\n"
    "push dword ptr [esp+12]\n push dword ptr [esp+8]\n call _ApplyFrameOverrides\n add esp, 8\n ret 12\n"); }
// "inc [ebx+0xE0]" -> only every k-th tick, so the 90-tick settle window stays 3 seconds.
NAKED Stub_SlowCounter() { __asm__(
    "push eax\n push edx\n mov eax, dword ptr [_g_pWorldMgr]\n mov eax, [eax]\n mov eax, [eax+0x10]\n mov eax, [eax]\n"
    "mov eax, [eax+0xa3c]\n xor edx, edx\n div dword ptr [_g_k]\n test edx, edx\n jnz 1f\n inc dword ptr [ebx+0xe0]\n"
    "1: pop edx\n pop eax\n ret\n"); }
// The game draws a frame only when the world has updated since the last one (or no world runs). For smoothed frames
// (smooth.cpp) it draws on every pass of its loop instead; the frames are then held at the player's own rate.
extern "C" { uint8_t g_drawEveryPass; uintptr_t t_drawGo, t_drawSkip; }
NAKED Stub_DrawGate() { __asm__(
    "mov ecx, dword ptr [esi+0x118]\n cmp ecx, edi\n jne 1f\n mov edx, dword ptr [esi+0x11c]\n cmp edx, ebx\n jne 1f\n"
    "cmp byte ptr [_g_drawEveryPass], 0\n jne 1f\n jmp dword ptr [_t_drawSkip]\n"
    "1: jmp dword ptr [_t_drawGo]\n"); }
// "movss [ebp+8],xmm0" in the camera: same store, but never past 150 degrees vertical.
NAKED Stub_ClampFov() { __asm__(
    "minss xmm0, dword ptr [_g_maxVFov]\n movss dword ptr [ebp+8], xmm0\n ret\n"); }

// "Is the weapon ready for its next shot?" The game compares seconds, but only once per tick, so at 30 Hz every
// interval is rounded up to the next 1/30 s and weapons were balanced around that. Keep sustained fire on the same
// rhythm; a trigger pull after a pause still fires on the very next update.
extern "C" int __cdecl WeaponReady(uint8_t* w) {
    float mult = *(float*)(w + 0xcc), interval = *(float*)(w + 0x220), last = *(float*)(w + 0x528);
    if (!(mult > 0.0f) || interval == -1.0f) return 0;
    double now = *(double*)(*(uint8_t**)(*(uint8_t**)(w + 8) + 8) + 0xa40);
    const double tick30 = 1.0f / 30.0f; bool whole = g_activeRate % 30 == 0;
    if (!whole) {                                                                   // 144, 165: measure on a virtual 30 Hz clock
        now = floor(now / tick30 + 0.01) * tick30; last = (float)(floor(last / tick30 + 0.01) * tick30);
    }
    float due = interval / mult; due += *(float*)(w + 0x52c); due += last;
#ifdef BENCH
    { static uint8_t* W[8]; static float L[8]; static int C[8]; static double T0[8]; int i = 0; while (i < 7 && W[i] && W[i] != w) i++;
      if (W[i] != w) { W[i] = w; L[i] = last; C[i] = 0; }
      if (L[i] != last) { if (last - L[i] > .45f) { if (C[i]) Log("gun %d: %d shots in %.3f s (interval %.4f x%.2f, clip %d/%d)", i, C[i], L[i] - T0[i], interval, mult, *(int*)(w + 0x16c), *(int*)(w + 0x164)); C[i] = 0; T0[i] = last; } else C[i]++; L[i] = last; } }
#endif
    if (!((float)now >= due)) return 0;
    if (whole && g_k > 1 && now < due + tick30) {                                   // 60, 90, 120, 240: every k-th update since the last shot
        unsigned n = (unsigned)((now - last) * g_rate + 0.5);
        if (n % g_k) return 0;
    }
    return 1;
}
NAKED Stub_WeaponReady() { __asm__(                  // ecx = weapon, answer in al, everything else preserved
    "push ecx\n push edx\n sub esp, 128\n movups [esp], xmm0\n movups [esp+16], xmm1\n movups [esp+32], xmm2\n movups [esp+48], xmm3\n"
    "movups [esp+64], xmm4\n movups [esp+80], xmm5\n movups [esp+96], xmm6\n movups [esp+112], xmm7\n"
    "push ecx\n call _WeaponReady\n add esp, 4\n"
    "movups xmm0, [esp]\n movups xmm1, [esp+16]\n movups xmm2, [esp+32]\n movups xmm3, [esp+48]\n"
    "movups xmm4, [esp+64]\n movups xmm5, [esp+80]\n movups xmm6, [esp+96]\n movups xmm7, [esp+112]\n"
    "add esp, 128\n pop edx\n pop ecx\n ret\n"); }

// ---------------------------------------------------------------- scripted camera moves
// Scripted camera moves (the pan after picking a pilot, mission intros) play a recorded camera track. The game turns the
// time into a whole frame of that track (time x 30, rounded down) and poses the camera there. At 30 updates a second
// that was a new frame every update; at 120 four updates in a row land on the same frame, so the camera stands still
// for four frames and then jumps. The track itself can be posed at any time, so pose it at the exact time instead.
// September build only (addresses below are that build's; the May build is left as it was).
extern "C" { uintptr_t t_camEval; }
extern "C" float __cdecl CamTrackTime(uint8_t* wrapper, uint8_t* ctrl, int frame) {
    uint8_t* track = *(uint8_t**)(wrapper + 8);
    int n = ((int(__thiscall*)(void*))(*(void***)track)[8])(track);         // frames in the track
    if (n <= 1) return 0.0f;
    float exact = (float)frame;
    float f = *(float*)(ctrl + 0x1248) * 29.999998f + 0.005f;              // the game's own frame number, unrounded
    float frac = f - (float)(frame - *(int*)(ctrl + 0x1300));               // +1300: the frame the move starts at
    if (frac > 0.0f && frac < 1.0f && frame < n - 1) { exact += frac; if (exact > (float)(n - 1)) exact = (float)(n - 1); }
    return exact / (float)(n - 1) * *(float*)(track + 0xc);                 // +c: track length in seconds
}
// Replaces "call PoseAtFrame": eax = pose out, esi = track, ebx = camera controller, [esp+4] = whole frame.
NAKED Stub_CamTrack() { __asm__(
    "push edi\n mov edi, eax\n"
    "push dword ptr [esp+8]\n push ebx\n push esi\n call _CamTrackTime\n add esp, 12\n"
    "sub esp, 4\n fstp dword ptr [esp]\n push esi\n call dword ptr [_t_camEval]\n"
    "mov eax, dword ptr [esp+8]\n mov dword ptr [edi], eax\n pop edi\n ret 4\n"); }
static void PatchCameraTracks() {
    static bool done; if (g_build != 9 || done) return; done = true;
    uint8_t* at = (uint8_t*)(0x7bd0f5 + g_delta);
    static const uint8_t before[] = { 0x57, 0x8d, 0x44, 0x24, 0x44 }, rate[] = { 0xd8, 0x0d, 0x5c, 0xed, 0xc1, 0x00 };
    bool ok = !memcmp(at - 5, before, 5) && at[0] == 0xe8 && (uintptr_t)(at + 5) + *(int32_t*)(at + 1) == 0x7c0180 + g_delta &&
              !memcmp((uint8_t*)(0x7bd0a6 + g_delta), rate, 2) && *(uint32_t*)(0x7bd0a8 + g_delta) == 0xc1ed5c + g_delta &&
              *(uint32_t*)(0x7bd0dc + g_delta) == 0x1300 && *(uint32_t*)(0x7bd07f + g_delta) == 0x1248;
    if (!ok) { Log("Scripted camera moves left as they were (code does not match)"); return; }
    t_camEval = 0x7c0040 + g_delta;
    uint8_t b[5] = { 0xe8 }; *(int32_t*)(b + 1) = (int32_t)((uintptr_t)Stub_CamTrack - ((uintptr_t)at + 5)); Poke((uintptr_t)at, b, 5);
    Log("Scripted camera moves follow every update");
}

// ---------------------------------------------------------------- FOV
float HorizontalToVertical(float h, float a) { return (float)(2.0 * atan(tan(h * M_PI / 360.0) / a) * 180.0 / M_PI); }
float VerticalToHorizontal(float v, float a) { return (float)(2.0 * atan(tan(v * M_PI / 360.0) * a) * 180.0 / M_PI); }
static float Aspect() {
    static uint8_t** pd = (uint8_t**)VA(0xd470d4); uint8_t* dev = *pd;
    uint8_t* bb = dev ? *(uint8_t**)(dev + 0xdc) : nullptr;
    if (!bb) return 16.0f / 9.0f;
    float w = *(uint16_t*)(bb + 0x20), h = *(uint16_t*)(bb + 0x22);
    return (w > 0 && h > 0) ? w / h : 16.0f / 9.0f;
}
static float r_menuFov = 0;                                     // the FOV last picked in a menu this run
void FovChosen(float v) { if (v > 1 && v < 179) r_menuFov = v; }    // the F10 panel's slider (vertical degrees)
// The options screen reads the FOV and writes it straight back each time it sets up its slider. If the screen size changed
// in between (a display reset), the two conversions used different shapes and the setting shrank, from 120 to 105 across
// for example. A value that comes back unchanged (within a slider step) keeps the setting exactly as it was.
static float r_shownV = -1, r_shownH = -1;
extern "C" float __cdecl Fov_FromMenu(float h) {
    if (r_shownV > 0 && fabsf(h - r_shownH) < 0.75f) return r_menuFov = r_shownV;
    return r_menuFov = HorizontalToVertical(h < 30 ? 30 : h > 150 ? 150 : h, Aspect());
}
extern "C" float __cdecl Fov_ToMenu(float v) { r_shownH = VerticalToHorizontal(v < 10 ? 10 : v > 150 ? 150 : v, Aspect()); r_shownV = v; return r_shownH; }

// ---------------------------------------------------------------- reticle height (September build)
// The trench's reticle sits at a fixed spot on the screen (the "ReticleLocation" of its controller, 30% from the top), and
// the game aims through that spot: it turns the spot into a ray with the camera's own projection. With a wider FOV the
// same spot points further above the camera's view, so the reticle ends up high and the guns aim far away. Above the
// default FOV, move the spot down, halfway towards where the same aiming angle as at the default FOV would put it.
// The HUD places its reticle once, when its Flash movie starts (the movie only reads the position on its first update);
// the mod's addition to HUD.gfx (menu/hud.py) asks for the spot on every update after that (ReticleSpotNow), so the
// reticle moves as soon as the FOV changes.
// Every player's game works out every player's aim (co-op runs in lockstep), and each player's camera, FOV included,
// travels with their input. So the aim of each trench is moved with the FOV of that player's own camera, which every
// game has the same: players with different FOVs, or one changing it mid-mission, stay in step. The reticle on screen
// follows your FOV setting, which your own camera settles on (it eases there over about a second after a change).
extern "C" { uintptr_t t_setRetBack, t_showBack; }
static float r_baseY = -1;                                      // the game's own spot for the reticle (its ReticleLocation)
float SettingVFov() {                                           // the FOV setting: vertical degrees, as the menu stores it
    // A FOV picked in the main menu reaches the mission's player only after its HUD has started, so prefer the value
    // last picked in a menu (the game's own "set FOV" always goes through Fov_FromMenu).
    if (r_menuFov > 1 && r_menuFov < 179) return r_menuFov;
    uint8_t* g = *(uint8_t**)(0xd6214c + g_delta); uint8_t* s = g ? *(uint8_t**)(g + 0x14) : nullptr;
    float v = s ? *(float*)(s + 0x16c) : 0; return v > 1 && v < 179 ? v : 0;
}
static float AdjustReticleY(float y0, float v) {
    // The default FOV: 79 across on a 16:9 screen, whatever the screen's shape. The game aims through the reticle, and
    // every player's game works out every player's aim, so the spot must not depend on the shape of anyone's screen:
    // otherwise players whose pictures have different shapes (split screen, or a wide screen online) fall out of step.
    float def = HorizontalToVertical(79.0f, 16.0f / 9.0f);
    if (!(v > def + 0.05f) || !(y0 > 0.02f && y0 < 0.98f)) return y0;
    double ndc0 = (0.5 - y0) * 2, same = ndc0 * tan(def * M_PI / 360.0) / tan(v * M_PI / 360.0);
    return (float)(0.5 - (ndc0 + 0.55 * (same - ndc0)) / 2);
}
// SetReticlePos(hud, x, y): every time the HUD reticle gets placed.
extern "C" float __cdecl ReticleSet(uint8_t*, float, float y, uint32_t, uint8_t*) {
    float v = SettingVFov(); r_baseY = y;
    float a = AdjustReticleY(y, v);
    static float lastIn = -1, lastOut = -1;
    if (y != lastIn || a != lastOut) { lastIn = y; lastOut = a; Log("Reticle placed at %.3f of the screen height (FOV %.1f; the game's spot is %.3f)", a, v, y); }
    return a;
}
// Every HUD update (menu/hud.py through profile.GetFOV(51)): the spot for the FOV setting now. From here on the aim
// uses that FOV too.
float ReticleSpotNow() {
    if (!(r_baseY > 0)) return 0;
    static float shown = -1; float v = SettingVFov();
    if (v > 0 && fabsf(v - shown) > 0.5f) { if (shown > 0) Log("Reticle moved to %.3f of the screen height (FOV %.1f)", AdjustReticleY(r_baseY, v), v); shown = v; }
    return AdjustReticleY(r_baseY, v);
}
NAKED Stub_SetRet() { __asm__(
    "pushad\n push dword ptr [esp+8]\n push dword ptr [esp+36]\n push dword ptr [esp+52]\n push dword ptr [esp+52]\n push dword ptr [esp+52]\n"
    "call _ReticleSet\n add esp, 20\n fstp dword ptr [esp+44]\n popad\n"
    "push ecx\n push ebp\n mov ebp, dword ptr [esp+12]\n jmp dword ptr [_t_setRetBack]\n"); }
// ---------------------------------------------------------------- controller sensitivity (September build)
// The game has one camera turn speed: the "Mouse Sensitivity" setting, which the camera controller of the player keeps at
// +0x14 and applies to the mouse and the right stick alike. While the right stick is the last thing that turned the camera,
// the controller's own sensitivity is put there instead, and the game's value goes back as soon as the mouse moves.
extern "C" uintptr_t t_fnFind, t_fnHandle, t_fnComp, t_mgr, t_typeCam;
uintptr_t t_fnFind, t_fnHandle, t_fnComp, t_mgr, t_typeCam;
// The camera controller of a player, the way the game finds it (0x719c70): player entity -> its camera -> CoCameraController.
NAKED Stub_CamCtlOf() { __asm__(
    "push ebx\n push edi\n push esi\n push ebp\n"
    "mov edi, dword ptr [esp+20]\n cmp dword ptr [edi], -1\n je 1f\n"
    "call dword ptr [_t_fnHandle]\n test eax, eax\n jz 1f\n"
    "mov ecx, dword ptr [_t_mgr]\n mov ecx, dword ptr [ecx]\n test ecx, ecx\n jz 1f\n push eax\n push ecx\n call dword ptr [_t_fnFind]\n"
    "test eax, eax\n jz 1f\n cmp dword ptr [eax], -1\n je 1f\n"
    "mov edi, eax\n call dword ptr [_t_fnHandle]\n test eax, eax\n jz 1f\n"
    "mov edi, dword ptr [_t_typeCam]\n mov edi, dword ptr [edi]\n call dword ptr [_t_fnComp]\n jmp 2f\n"
    "1: xor eax, eax\n 2: pop ebp\n pop esi\n pop edi\n pop ebx\n ret\n"); }
static uint8_t* CamCtlOf(void* playerHandle) { return ((uint8_t*(__cdecl*)(void*))(void*)Stub_CamCtlOf)(playerHandle); }
static bool r_padSensOk = false;
static float MouseSensSetting() {
    uint8_t* g = *(uint8_t**)(0xd6214c + g_delta); uint8_t* st = g ? *(uint8_t**)(g + 0x14) : nullptr;
    float v = st ? *(float*)(st + 0x7c) : 0; return v > 0.1f && v < 100 ? v : 0;
}
static void PadSensFrame(uint8_t* player) {        // once per update of the player's controller
    if (!r_padSensOk) return;
    uint8_t* cc = CamCtlOf(player + 0x3e0); if (!cc) return;
    float* rot = (float*)(cc + 0x14), cur = *rot; if (!(cur > 0 && cur < 1000)) return;
    static uint8_t* lastCc; static float base = 0, baseMouse = 0, wrote = -1, lastPad = -1;
    // The game's own value: whatever it put there itself (normally the Mouse Sensitivity setting; a level could change it).
    // A new camera can inherit the value written here for the pad: that one is not the game's.
    bool took = false;
    if (cc != lastCc) { if (!(base > 0 && fabsf(cur - lastPad) < 1e-4f)) { base = cur; took = true; } lastCc = cc; }
    else if (cur != wrote) { base = cur; took = true; }
    if (took || !(baseMouse > 0)) baseMouse = MouseSensSetting();
    bool pad = (LONG)(g_padLookTick - g_mouseLookTick) > 0 && g_padLookTick;
    float want = base;      // the controller gets its own setting, scaled the way the game scaled the mouse's, if it did
    if (pad) want = lastPad = baseMouse > 0 ? base * cfg.padSens / baseMouse : cfg.padSens;
    if (want != cur) *rot = want;
    wrote = want;
    static int logged = -1, n = 0; if (pad != logged && n < 20) { logged = pad; n++; Log("Camera turn speed: %s (%.2f)", pad ? "controller" : "mouse", want); }
}
// The FOV (vertical degrees) of the camera the game aims a trench's guns through: found the way the aim itself finds it
// (0x719e60, from the controller's player), at +0x80 of the camera. 0 if there is none (the game then aims nothing).
static float AimCameraFov(uint8_t* comp) {
    void* ent = *(void**)(comp + 8); if (!ent) return 0;
    uint8_t* cam = ((uint8_t*(__stdcall*)(void*))(0x719e60 + g_delta))(ent);
    float v = cam ? *(float*)(cam + 0x80) : 0; return v > 1 && v < 179 ? v : 0;
}
// Replaces "mov edx,[ebx+0x138]" where the controller (ebx) turns the reticle spot into its aim ray, every update.
extern "C" float __cdecl ReticleAimY(uint8_t* comp) {
    PadSensFrame(comp);
    float v = AimCameraFov(comp);
#ifdef DIAG
    { static uint8_t* seen[4]; static float last[4]; int i = 0; while (i < 4 && seen[i] && seen[i] != comp) i++;
      if (i < 4 && (seen[i] != comp || fabsf(last[i] - v) > 0.5f)) { seen[i] = comp; last[i] = v; Log("Aim of trench %d: its camera's FOV is %.2f", i + 1, v); } }
#endif
    return AdjustReticleY(*(float*)(comp + 0x138), v);
}
NAKED Stub_AimY() { __asm__(
    "pushad\n sub esp, 128\n movups [esp], xmm0\n movups [esp+16], xmm1\n movups [esp+32], xmm2\n movups [esp+48], xmm3\n"
    "movups [esp+64], xmm4\n movups [esp+80], xmm5\n movups [esp+96], xmm6\n movups [esp+112], xmm7\n"
    "push ebx\n call _ReticleAimY\n add esp, 4\n fstp dword ptr [esp+148]\n"
    "movups xmm0, [esp]\n movups xmm1, [esp+16]\n movups xmm2, [esp+32]\n movups xmm3, [esp+48]\n"
    "movups xmm4, [esp+64]\n movups xmm5, [esp+80]\n movups xmm6, [esp+96]\n movups xmm7, [esp+112]\n add esp, 128\n popad\n ret\n"); }
// SetShowReticle(hud in eax, show): log when the reticle is hidden or shown again, by which code, and the HUD's own state
// (+24c: HUD shown, +e0[0]: the reticle switch that level scripts set with ShowComponent).
extern "C" void __cdecl ReticleShowLog(uint8_t* hud, uint32_t show, uint32_t ret) {
    static uint8_t* lastHud; static int last = -1; int s = (show & 0xff) != 0;
    if (hud != lastHud || s != last) {
        lastHud = hud; last = s; uint8_t* sw = hud ? *(uint8_t**)(hud + 0xe0) : nullptr;
        Log("Reticle %s (by %06x; HUD %s, script switch %s)", s ? "shown" : "hidden", (unsigned)(ret - g_delta),
            hud && hud[0x24c] ? "on" : "off", sw ? (sw[0] ? "on" : "off") : "?");
    }
}
NAKED Stub_ShowRet() { __asm__(
    "pushad\n push dword ptr [esp+32]\n push dword ptr [esp+40]\n push dword ptr [esp+36]\n call _ReticleShowLog\n add esp, 12\n popad\n"
    "push ebx\n mov ebx, dword ptr [esp+8]\n push esi\n jmp dword ptr [_t_showBack]\n"); }
// The tutorial's "look up" prompt turns Invert Camera Y on when the first look input it sees points down: it writes that
// into the settings (0x413648, "mov [settings+0x87],cl") and into the camera (bl, passed to 0x719c70). With a mouse that
// happens easily, and it overrides the player's own choice every time the tutorial runs. Keep the setting from Options:
// "mov bl,[settings+0x87]" in place of both.
static void KeepInvertSetting() {
    static const uint8_t st[] = { 0x88,0x88,0x87,0x00,0x00,0x00, 0x76,0x04, 0xb3,0x01, 0xeb,0x02, 0x32,0xdb };
    uint8_t* a = (uint8_t*)(0x413648 + g_delta);
    if (memcmp(a, st, sizeof st)) { Log("Tutorial invert check left as it was (code does not match)"); return; }
    static const uint8_t keep[] = { 0x8a,0x98,0x87,0x00,0x00,0x00, 0x0f,0x1f,0x80,0x00,0x00,0x00,0x00, 0x90 };
    Poke((uintptr_t)a, keep, sizeof keep);
    Log("Invert Camera Y stays as set in Options");
}
static void PatchReticle() {
    if (g_build != 9) return;
    KeepInvertSetting();
    static const uint8_t aim[] = { 0x8b,0x93,0x38,0x01,0x00,0x00 }, setp[] = { 0x51,0x55,0x8b,0x6c,0x24,0x0c }, showp[] = { 0x53,0x8b,0x5c,0x24,0x08,0x56 };
    uint8_t *a = (uint8_t*)(0x4103f7 + g_delta), *s = (uint8_t*)(0x46ce20 + g_delta), *h = (uint8_t*)(0x46cf40 + g_delta), *c = (uint8_t*)(0x418b60 + g_delta);
    if (memcmp(a, aim, 6) || memcmp(s, setp, 6) || memcmp(h, showp, 6) || c[0] != 0xe8 || (uintptr_t)(c + 5) + *(int32_t*)(c + 1) != (uintptr_t)s) {
        Log("Reticle height left as it was (code does not match)"); return; }
    t_setRetBack = (uintptr_t)s + 6; t_showBack = (uintptr_t)h + 6;
    uint8_t b[6] = { 0xe8, 0, 0, 0, 0, 0x90 };
    *(int32_t*)(b + 1) = (int32_t)((uintptr_t)Stub_AimY - ((uintptr_t)a + 5)); Poke((uintptr_t)a, b, 6);
    b[0] = 0xe9; *(int32_t*)(b + 1) = (int32_t)((uintptr_t)Stub_SetRet - ((uintptr_t)s + 5)); Poke((uintptr_t)s, b, 6);
    *(int32_t*)(b + 1) = (int32_t)((uintptr_t)Stub_ShowRet - ((uintptr_t)h + 5)); Poke((uintptr_t)h, b, 6);
    Log("Reticle follows the FOV");
    // Controller sensitivity runs in the same per-update hook. It finds the camera controller the way 0x719c70 does.
    auto callsTo = [](uintptr_t at, uintptr_t to) { uint8_t* p = (uint8_t*)(at + g_delta); return p[0] == 0xe8 && (uintptr_t)(p + 5) + *(int32_t*)(p + 1) == to + g_delta; };
    static const uint8_t handle[] = { 0x83,0xbe,0xe0,0x03,0x00,0x00,0xff };
    if (*(uint8_t*)(0x719c70 + g_delta) == 0xa1 && *(uint32_t*)(0x719c71 + g_delta) == 0xd62190 + g_delta && *(uint32_t*)(0x719c93 + g_delta) == 0xd6abbc + g_delta &&
        callsTo(0x719c77, 0x71a3b0) && callsTo(0x719c88, 0x422ef0) && callsTo(0x719c97, 0x71b6c0) && !memcmp((void*)(0x413656 + g_delta), handle, sizeof handle)) {
        t_fnFind = 0x71a3b0 + g_delta; t_fnHandle = 0x422ef0 + g_delta; t_fnComp = 0x71b6c0 + g_delta; t_mgr = 0xd62190 + g_delta; t_typeCam = 0xd6abbc + g_delta;
        r_padSensOk = true; Log("Controller sensitivity %.2f (the mouse keeps the game's own)", cfg.padSens);
    } else Log("Controller sensitivity unavailable (code does not match)");
}

// ---------------------------------------------------------------- native "Options" screen open/closed
static int (__cdecl* o_ShowOptions)(void*);
static int (__cdecl* o_ToBoolean)(void*, int);
static int __cdecl Hook_ShowOptions(void* L) {
    InterlockedExchange(&g_optionsMenuOpen, o_ToBoolean(L, 1) ? 1 : 0);
    return o_ShowOptions(L);
}

#ifdef BENCH
// Test builds only: commands from ibcmd.txt next to the game, so settings can be swept without clicking through menus.
//   v ID VALUE    the same call the menu makes (profile.SetFOV(VALUE, ID))
//   e OFF VALUE   float in the engine block (hex offset)   ei OFF VALUE  int     eb OFF VALUE  byte
//   f OFF VALUE   float in every frame block from now on (after the mod's own changes), fx OFF clears it
//   dump OFF N    log N floats of the last frame block from hex OFF      edump OFF N   same for the engine block
//   stats N       average draw calls and primitives over N frames
static uint8_t* b_frame; static int b_fo[16]; static float b_fv[16]; static int b_fn = 0; static int b_bo[16]; static uint8_t b_bv[16]; static int b_bn = 0;
void BenchSetValue(int id, float v);
void BenchStats(int n);
static void BenchFrame(uint8_t* f) { b_frame = f; for (int i = 0; i < b_fn; i++) *(float*)(f + b_fo[i]) = b_fv[i]; for (int i = 0; i < b_bn; i++) f[b_bo[i]] = b_bv[i]; }
bool BenchPadSeen(); bool UsePsIcons(); extern volatile LONG b_afReq;
static void BenchPump() {
    static DWORD last = 0; DWORD t = GetTickCount(); if (t - last < 200) return; last = t;
    char cmd[MAX_PATH]; snprintf(cmd, sizeof cmd, "%s\\ibcmd.txt", ModDir());
    FILE* fp = fopen(cmd, "rb"); if (!fp) return; char buf[4096]; size_t n = fread(buf, 1, sizeof buf - 1, fp); fclose(fp); buf[n] = 0; DeleteFileA(cmd);
    uint8_t* e = Engine();
    for (char* line = strtok(buf, "\r\n"); line; line = strtok(nullptr, "\r\n")) {
        char op[16]; unsigned off = 0; float v = 0; int k = sscanf(line, "%15s %x %f", op, &off, &v); if (k < 1) continue;
        if (!strcmp(op, "v")) { int id = 0; sscanf(line, "%*s %d %f", &id, &v); BenchSetValue(id, v); Log("cmd v %d %g", id, v); }
        else if (!strcmp(op, "e") && e) { *(float*)(e + off) = v; Log("cmd engine+%x = %g", off, v); }
        else if (!strcmp(op, "ei") && e) { *(int*)(e + off) = (int)v; Log("cmd engine+%x = %d", off, (int)v); }
        else if (!strcmp(op, "eb") && e) { e[off] = (uint8_t)v; Log("cmd engine+%x = %d", off, (int)v); }
        else if (!strcmp(op, "f") && b_fn < 16) { int i = 0; while (i < b_fn && b_fo[i] != (int)off) i++; b_fo[i] = off; b_fv[i] = v; if (i == b_fn) b_fn++; Log("cmd frame+%x = %g", off, v); }
        else if (!strcmp(op, "fx")) { b_fn = 0; b_bn = 0; Log("cmd frame overrides cleared"); }
        else if (!strcmp(op, "fb") && b_bn < 16) { int i = 0; while (i < b_bn && b_bo[i] != (int)off) i++; b_bo[i] = off; b_bv[i] = (uint8_t)v; if (i == b_bn) b_bn++; Log("cmd frame byte+%x = %d", off, (int)v); }
        else if (!strcmp(op, "bdump") && b_frame) { int c = (int)v; if (c < 1) c = 1; if (c > 64) c = 64; char s[400]; int o = snprintf(s, sizeof s, "bdump %x:", off); for (int i = 0; i < c; i++) o += snprintf(s + o, sizeof s - o, " %d", b_frame[off + i]); Log("%s", s); }
        else if (!strcmp(op, "state")) Log("state: rate %d fps %d dof %d vig %d grade %d fog %d bloom %g shadow %g draw %g lod %g grass %g af %d pads %d icons %d ssaa %d borderless %d | ps icons %d, game sees pad %d, ssaa live %d, borderless now %d",
            cfg.frameRate, cfg.showFps, cfg.dof, cfg.vignette, cfg.colorGrade, cfg.fog, cfg.bloomStrength, cfg.shadowDistance, cfg.drawDistance, cfg.lodDistance, cfg.grass, cfg.anisotropy, cfg.morePads, cfg.buttonIcons, cfg.ssaa, cfg.borderless, UsePsIcons(), BenchPadSeen(), DisplaySsaaLive(), DisplayBorderless());
        else if (!strcmp(op, "af")) InterlockedExchange(&b_afReq, 1);
        else if ((!strcmp(op, "dump") && b_frame) || (!strcmp(op, "edump") && e)) { uint8_t* b = op[0] == 'd' ? b_frame : e; int c = (int)v; if (c < 1) c = 1; if (c > 64) c = 64;
            char s[1200]; int o = snprintf(s, sizeof s, "%s %x:", op, off); for (int i = 0; i < c && o < (int)sizeof s - 20; i++) o += snprintf(s + o, sizeof s - o, " %g", *(float*)(b + off + 4 * i)); Log("%s", s); }
        else if (!strcmp(op, "n")) { uint8_t* pr = Profile(); if (pr) { pr[off] = (uint8_t)v; InterlockedExchange(&g_requestSaveOptions, 1); Log("cmd profile+%x = %d", off, (int)v); } }
        else if (!strcmp(op, "texdump")) { extern char b_dumpReq[1024]; extern volatile LONG b_dumpPending; strncpy(b_dumpReq, line + 8, 1023); InterlockedExchange(&b_dumpPending, 1); }
        else if (!strcmp(op, "tex")) { extern volatile LONG b_texLog; int c = 0; sscanf(line, "%*s %d", &c); b_texLog = c; }
        else if (!strcmp(op, "stats")) { int c = 30; sscanf(line, "%*s %d", &c); BenchStats(c); }
    }
}
#endif
#ifdef DIAG
// Diagnostic builds only: commands from ibcmd.txt next to the game.
//   fb OFF V   byte in every frame block from now on      f OFF V   float in every frame block      fx  clear both
//   bdump OFF N / dump OFF N   log N bytes / floats of the last frame block from hex OFF
static uint8_t* d_frame; static int d_fo[32]; static float d_fv[32]; static int d_fn; static int d_bo[32]; static uint8_t d_bv[32]; static int d_bn;
static void DiagFrame(uint8_t* f) { d_frame = f; for (int i = 0; i < d_fn; i++) *(float*)(f + d_fo[i]) = d_fv[i]; for (int i = 0; i < d_bn; i++) f[d_bo[i]] = d_bv[i]; }
static void DiagPump() {
    static DWORD last; DWORD t = GetTickCount(); if (t - last < 200) return; last = t;
    char cmd[MAX_PATH]; if (SplitGuest()) snprintf(cmd, sizeof cmd, "%s\\ibcmd%d.txt", ModDir(), g_player); else snprintf(cmd, sizeof cmd, "%s\\ibcmd.txt", ModDir());
    // "@N command" runs the command N seconds after the file was read
    static struct { DWORD at; char line[480]; } later[32]; static int nLater;
    char due[8][480]; int nDue = 0;
    for (int i = 0; i < nLater; ) if ((LONG)(t - later[i].at) >= 0) { if (nDue < 8) strcpy(due[nDue++], later[i].line); later[i] = later[--nLater]; } else i++;
    char buf[4096]; size_t n = 0;
    if (FILE* fp = fopen(cmd, "rb")) { n = fread(buf, 1, sizeof buf - 1, fp); fclose(fp); DeleteFileA(cmd); }
    buf[n] = 0;
    for (int i = 0; i < nDue; i++) { size_t l = strlen(due[i]); if (n + l + 2 < sizeof buf) { memcpy(buf + n, "\n", 1); memcpy(buf + n + 1, due[i], l); n += l + 1; buf[n] = 0; } }
    if (!n) return;
    for (char* line = strtok(buf, "\r\n"); line; line = strtok(nullptr, "\r\n")) {
        if (line[0] == '@') { float sec = (float)atof(line + 1); const char* rest = strchr(line, ' '); if (rest && nLater < 32) { later[nLater].at = t + (DWORD)(sec * 1000); strncpy(later[nLater].line, rest + 1, 479); later[nLater].line[479] = 0; nLater++; } continue; }
        char op[16]; unsigned off = 0; float v = 0; if (sscanf(line, "%15s %x %f", op, &off, &v) < 1) continue;
        if (!strcmp(op, "fb") && d_bn < 32) { int i = 0; while (i < d_bn && d_bo[i] != (int)off) i++; d_bo[i] = off; d_bv[i] = (uint8_t)v; if (i == d_bn) d_bn++; Log("cmd frame byte+%x = %d", off, (int)v); }
        else if (!strcmp(op, "f") && d_fn < 32) { int i = 0; while (i < d_fn && d_fo[i] != (int)off) i++; d_fo[i] = off; d_fv[i] = v; if (i == d_fn) d_fn++; Log("cmd frame+%x = %g", off, v); }
        else if (!strcmp(op, "fx")) { d_fn = d_bn = 0; Log("cmd overrides cleared"); }
        else if (!strcmp(op, "spawn")) { int pl = 2, w = 1280, h = 720; sscanf(line, "%*s %d %d %d", &pl, &w, &h); SplitStart(pl, w, h); }
        else if (!strcmp(op, "unspawn")) SplitStop();
        else if (!strcmp(op, "pad")) { extern void PadOverride(WORD, int, int, int, int, int, int, DWORD); unsigned b = 0; int lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0; unsigned ms = 200;
            sscanf(line, "%*s %x %u %d %d %d %d %d %d", &b, &ms, &lx, &ly, &rx, &ry, &lt, &rt); PadOverride((WORD)b, lx, ly, rx, ry, lt, rt, ms); }
        else if (!strcmp(op, "key")) { extern void SplitKey(int); int vk = 0; sscanf(line, "%*s %x", &vk); SplitKey(vk); Log("cmd key %02x", vk); }
        else if (!strcmp(op, "split")) { extern void SplitTestBegin(int, int); int n = 2, lay = 0, kb = 1; sscanf(line, "%*s %d %d %d", &n, &lay, &kb); cfg.splitLayout = lay; SplitTestBegin(n, kb); }
        else if (!strcmp(op, "vpad")) { extern void PadVirtual(int, unsigned, int, int, int, int, DWORD); int k = 1, lx = 0, ly = 0, rx = 0, ry = 0; unsigned b = 0, ms = 200;
            sscanf(line, "%*s %d %x %d %d %d %d %u", &k, &b, &lx, &ly, &rx, &ry, &ms); if (k == 0) for (int i = 1; i <= 4; i++) PadVirtual(i, b, lx, ly, rx, ry, ms); else PadVirtual(k, b, lx, ly, rx, ry, ms); }
        else if (!strcmp(op, "vgyro")) { extern void PadVirtualGyro(int, float, float, float, DWORD, float); int k = 1; float x = 0, y = 0, z = 0, d = 0; unsigned ms = 1000; sscanf(line, "%*s %d %f %f %f %u %f", &k, &x, &y, &z, &ms, &d); PadVirtualGyro(k, x, y, z, ms, d); }
        else if (!strcmp(op, "vtrig")) { extern void PadVirtualTriggers(int, int, int, DWORD); int k = 1, l = 0, r = 0; unsigned ms = 1000; sscanf(line, "%*s %d %d %d %u", &k, &l, &r, &ms); PadVirtualTriggers(k, l, r, ms); }
        else if (!strcmp(op, "vtilt")) { extern void PadVirtualTilt(int, float); int k = 1; float d = 0; sscanf(line, "%*s %d %f", &k, &d); PadVirtualTilt(k, d); }
        else if (!strcmp(op, "gyro")) { sscanf(line, "%*s %d %f %d", &cfg.gyroMode, &cfg.gyroSens, &cfg.gyroSpace); Log("cmd gyro: mode %d, sensitivity %.2f, space %d", cfg.gyroMode, cfg.gyroSens, cfg.gyroSpace); }
        else if (!strcmp(op, "gyrocal")) GyroCalibrate();
        else if (!strcmp(op, "mouse")) { extern volatile LONG g_testMx, g_testMy; int x = 0, y = 0; sscanf(line, "%*s %d %d", &x, &y); g_testMx = x; g_testMy = y; }
        else if (!strcmp(op, "vmodel")) { extern void PadVirtualModel(int, unsigned, unsigned); int k = 1; unsigned v = 0, p = 0; sscanf(line, "%*s %d %x %x", &k, &v, &p); PadVirtualModel(k, v, p); }
        else if (!strcmp(op, "splitv")) { extern void SplitTestVirtual(int); int n = 2; sscanf(line, "%*s %d", &n); SplitTestVirtual(n); }
        else if (!strcmp(op, "lag")) { extern void SplitNetTestLag(DWORD); unsigned ms = 0; sscanf(line, "%*s %u", &ms); SplitNetTestLag(ms); }
        else if (!strcmp(op, "keep")) { extern void SplitNetTestKeep(bool); int on = 1; sscanf(line, "%*s %d", &on); SplitNetTestKeep(on != 0); }
        else if (!strcmp(op, "offline")) { extern void SplitNetTestOffline(bool); int on = 1; sscanf(line, "%*s %d", &on); SplitNetTestOffline(on != 0); }
        else if (!strcmp(op, "cfg")) { char k[32] = ""; float v = 0; sscanf(line, "%*s %31s %f", k, &v); int i = (int)v;
            if (!strcmp(k, "grassreach")) cfg.grassReach = i; else if (!strcmp(k, "grass")) cfg.grass = v; else if (!strcmp(k, "bloom")) cfg.bloomStrength = v;
            else if (!strcmp(k, "fog")) cfg.fog = i; else if (!strcmp(k, "shadowres")) cfg.shadowRes = i; else if (!strcmp(k, "ssaa")) cfg.ssaa = i; else if (!strcmp(k, "taa")) cfg.taa = i;
            else if (!strcmp(k, "smoke")) cfg.smoke = i; else if (!strcmp(k, "grade")) cfg.colorGrade = i; else if (!strcmp(k, "dof")) cfg.dof = i;
            else if (!strcmp(k, "slowms")) { extern int g_diagSlowMs; g_diagSlowMs = i; }      // a slow PC: every main loop pass takes this much longer
            else if (!strcmp(k, "simrate")) { extern int g_diagRate; g_diagRate = i; }      // switch the game's updates a second as if online
            else if (!strcmp(k, "vignette")) cfg.vignette = i; else if (!strcmp(k, "aniso")) cfg.anisotropy = i; else if (!strcmp(k, "fps")) cfg.showFps = i;
            else if (!strcmp(k, "icons")) cfg.buttonIcons = i; else if (!strcmp(k, "grassbright")) cfg.grassBright = i; else if (!strcmp(k, "preset")) ApplyPreset(i);
            else if (!strcmp(k, "borderless")) DisplaySetBorderless(i != 0);
            else if (!strcmp(k, "uw")) { extern void DisplayDiagUltrawide(int, int); int w = 0, h = 0; sscanf(line, "%*s %*s %d %d", &w, &h); DisplayDiagUltrawide(w, h); Log("cmd ultrawide %dx%d", w, h); }
            else if (!strcmp(k, "fov")) { if (uint8_t* p = Profile()) { extern void FovChosen(float); float a = 16.f / 9; *(float*)(p + 0x160) = (float)(2.0 * atan(tan(v * M_PI / 360.0) / a) * 180.0 / M_PI); FovChosen(*(float*)(p + 0x160)); InterlockedExchange(&g_requestSaveOptions, 1); } }
            else if (!strcmp(k, "fxaa") || !strcmp(k, "ssao") || !strcmp(k, "shadows") || !strcmp(k, "gamebloom")) {   // the game's own options
                int off = k[0] == 'f' ? 0x15b : k[1] == 's' ? 0x15a : k[0] == 's' ? 0x159 : 0x15c; if (uint8_t* p = Profile()) { p[off] = (uint8_t)i; InterlockedExchange(&g_requestSaveOptions, 1); } }
            else if (!strcmp(k, "taasharp")) cfg.taaSharp = i; else if (!strcmp(k, "taadebug")) { extern int g_taaDebug; g_taaDebug = i; } else if (!strcmp(k, "rate")) cfg.frameRate = i;
            else if (!strcmp(k, "shadow")) cfg.shadowDistance = v; else if (!strcmp(k, "draw")) cfg.drawDistance = v; else if (!strcmp(k, "lod")) cfg.lodDistance = v;
            Log("cmd cfg %s = %g", k, v); }
        else if (!strcmp(op, "online")) { extern void OnlineTest(const char*); OnlineTest(line); }
        else if (!strcmp(op, "spawnloose")) { extern bool SplitSpawnLoose(int, int, int, int); int pl = 2, w = 1280, h = 720, rt = 0; sscanf(line, "%*s %d %d %d %d", &pl, &w, &h, &rt); SplitSpawnLoose(pl, w, h, rt); }
        else if (!strcmp(op, "frame")) { extern void OverlayTraceFrame(); OverlayTraceFrame(); }
        else if (!strcmp(op, "bench")) { extern void BenchStart(float, const char*); float sec = 20; char lab[48] = "run"; sscanf(line, "%*s %f %47s", &sec, lab); BenchStart(sec, lab); }
        else if (!strcmp(op, "vsync")) { int on = 1; sscanf(line, "%*s %d", &on); if (uint8_t* p = Profile()) { p[0x144] = (uint8_t)on; InterlockedExchange(&g_requestSaveOptions, 1); Log("cmd vsync %d", on); } }
        else if (!strcmp(op, "audio")) { extern void AudioSessionsLog(); AudioSessionsLog(); }
        else if (!strcmp(op, "grab")) { extern volatile LONG g_grabN; extern int g_grabX, g_grabY; int n = 16; sscanf(line, "%*s %d %d %d", &n, &g_grabX, &g_grabY); g_grabN = n; }
        else if (!strcmp(op, "updfail")) { extern int g_updFail; g_updFail = -1; sscanf(line, "%*s %d", &g_updFail); Log("cmd updfail %d", g_updFail); }
        else if (!strcmp(op, "sound")) { extern void SoundTest(const char*); SoundTest(line + 6); }
        else if (!strcmp(op, "grassdim")) { float k = 1; sscanf(line, "%*s %f", &k); cfg.grassBright = (int)(k * 100 + .5f); Log("cmd grass brightness %d%%", cfg.grassBright); }
        else if (!strcmp(op, "exit")) { Log("cmd exit"); TerminateProcess(GetCurrentProcess(), 0); }
        else if (!strcmp(op, "ren") || !strcmp(op, "del") || !strcmp(op, "rmdir")) {   // inside the game folder only (a loaded dll can be renamed, then deleted later)
            char a[96] = "", b[96] = "", pa[MAX_PATH], pb[MAX_PATH]; sscanf(line, "%*s %95s %95s", a, b);
            if (!a[0] || strstr(a, "..") || strstr(b, "..") || strpbrk(a, "/:") || strpbrk(b, "/:") || a[0] == '\\' || b[0] == '\\') Log("cmd %s: names inside the game folder only", op);
            else { snprintf(pa, sizeof pa, "%s\\%s", ModDir(), a); snprintf(pb, sizeof pb, "%s\\%s", ModDir(), b);
                BOOL ok = op[0] == 'd' ? DeleteFileA(pa) : op[0] == 'r' && op[1] == 'm' ? RemoveDirectoryA(pa) : MoveFileA(pa, pb);
                Log("cmd %s %s %s: %s (%lu)", op, a, b, ok ? "done" : "failed", ok ? 0 : GetLastError()); } }
        else if (!strcmp(op, "where")) { extern int GameWorld(); Log("cmd where: world %d", GameWorld()); }
        else if (!strcmp(op, "testpad")) { extern void SplitTestPad(int, WORD, DWORD); int id = 7; unsigned b = 0x1000, ms = 200; sscanf(line, "%*s %d %x %u", &id, &b, &ms); SplitTestPad(-id, (WORD)b, ms); Log("cmd test pad %d buttons %04x", id, b); }
        else if (!strcmp(op, "hostnet")) { extern bool SplitHostLink(); SplitHostLink(); }
        else if (!strcmp(op, "join")) { extern uint64_t SplitNetHostLobby(); extern void SplitNetAskToJoin(uint64_t); uint64_t l = SplitNetHostLobby(); Log("cmd join: host lobby %llx", (unsigned long long)l); if (l) SplitNetAskToJoin(l); }
        else if (!strcmp(op, "lua")) { static char r[32768]; bool ok = GameLua(line + 4, r, sizeof r); Log("lua %.200s -> %s", line + 4, ok ? "" : "ERROR ");
            for (size_t i = 0, n = strlen(r); i < n; i += 900) Log("  %.900s", r + i); }
        else if ((!strcmp(op, "eb") && Engine()) || (!strcmp(op, "pb") && RawProfile())) { uint8_t* b = op[0] == 'e' ? Engine() : RawProfile(); b[off] = (uint8_t)v; Log("cmd %s+%x = %d", op, off, (int)v); }
        else if ((!strcmp(op, "ei") && Engine()) || (!strcmp(op, "pi") && RawProfile())) { uint8_t* b = op[0] == 'e' ? Engine() : RawProfile(); *(int*)(b + off) = (int)v; Log("cmd %s+%x = %d", op, off, (int)v); }
        else if ((!strcmp(op, "edump") && Engine()) || (!strcmp(op, "pdump") && RawProfile())) { uint8_t* b = op[0] == 'e' ? Engine() : RawProfile(); int c = (int)v; if (c < 1) c = 1; if (c > 512) c = 512;
            for (int k0 = 0; k0 < c; k0 += 64) { char o[1400]; int k = snprintf(o, sizeof o, "%s %x:", op, off + k0); for (int i = k0; i < c && i < k0 + 64; i++) k += snprintf(o + k, sizeof o - k, " %d", b[off + i]); Log("%s", o); } }
        else if (!strcmp(op, "bdump") && d_frame) { int c = (int)v; if (c < 1) c = 1; if (c > 256) c = 256; char o[1400]; int k = snprintf(o, sizeof o, "bdump %x:", off); for (int i = 0; i < c; i++) k += snprintf(o + k, sizeof o - k, " %d", d_frame[off + i]); Log("%s", o); }
        else if (!strcmp(op, "dump") && d_frame) { int c = (int)v; if (c < 1) c = 1; if (c > 256) c = 256;
            for (int b = 0; b < c; b += 32) { char o[1400]; int k = snprintf(o, sizeof o, "dump %x:", off + 4 * b); for (int i = b; i < c && i < b + 32; i++) k += snprintf(o + k, sizeof o - k, " %g", *(float*)(d_frame + off + 4 * i)); Log("%s", o); } }
    }
}
#endif
// ---------------------------------------------------------------- bigger grass grid (September build)
// The ground's grass is baked for every 32-unit tile of a level, but the game only keeps an 11 x 11 grid of those tiles
// around the camera (a manager object of 0x4f78 bytes: 121 slots of 0xa4 at +0xc, a 121-entry slot map at +0x4d90, a
// flag at +0x4f74, plus a 121-entry scratch array at 0xd7ee90). That grid is what stops grass at 176 units. Every use of
// its size is rewritten here for a kGrid x kGrid grid, so grass can reach (kGrid / 2) tiles + 16 units. Sites whose
// instruction would grow go through small jumps out to code written at start-up.
static const int kGrid = 31;
static float r_grassEdgeUnits = 176.0f;
static uint8_t* r_tramp; static size_t r_trampUsed;
static uint8_t* TrampAlloc(size_t n) { if (!r_tramp) r_tramp = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!r_tramp || r_trampUsed + n > 4096) return nullptr; uint8_t* p = r_tramp + r_trampUsed; r_trampUsed += n; return p; }
static void Rel32(uint8_t* at, uintptr_t to) { *(int32_t*)at = (int32_t)(to - ((uintptr_t)at + 4)); }
struct GridSite { uint32_t at; uint8_t n; uint8_t b[8]; };
static const GridSite kGridSites[] = {
    { 0x62598b, 5, { 0x68,0x78,0x4f,0x00,0x00 } },            // push 0x4f78 (manager size)
    { 0x6259b3, 6, { 0x8d,0x8e,0x90,0x4d,0x00,0x00 } },       // lea ecx,[esi+0x4d90]
    { 0x6259c6, 5, { 0x83,0xf8,0x79,0x72,0xf5 } },            // cmp eax,121 / jb
    { 0x6259f2, 7, { 0x6a,0x79,0x68,0xa4,0x00,0x00,0x00 } },  // push 121 / push 0xa4
    { 0x625a16, 7, { 0xc6,0x86,0x74,0x4f,0x00,0x00,0x00 } },
    { 0x64fd88, 6, { 0x81,0xc7,0x90,0x4d,0x00,0x00 } },
    { 0x64fd8e, 5, { 0xbd,0x78,0x00,0x00,0x00 } },            // mov ebp,120
    { 0x64fde2, 6, { 0x88,0x88,0x74,0x4f,0x00,0x00 } },
    { 0x64fde8, 8, { 0x05,0x84,0x00,0x00,0x00,0x8d,0x51,0x79 } },  // add eax,0x84 / lea edx,[ecx+121]
    { 0x64fe25, 5, { 0xbe,0x79,0x00,0x00,0x00 } },
    { 0x64fe5f, 6, { 0x88,0x9f,0x74,0x4f,0x00,0x00 } },
    { 0x64fe6b, 6, { 0x8d,0x4e,0x79,0x8d,0x56,0xf0 } },       // lea ecx,[esi+121] / lea edx,[esi-0x10]
    { 0x64fe91, 6, { 0x8d,0x8f,0x90,0x4d,0x00,0x00 } },
    { 0x64fe9e, 5, { 0x83,0xf8,0x79,0x72,0xf5 } },
    { 0x64fec1, 7, { 0x80,0xbf,0x74,0x4f,0x00,0x00,0x00 } },
    { 0x64fed4, 6, { 0x8b,0x87,0x80,0x4e,0x00,0x00 } },       // the centre slot
    { 0x650004, 6, { 0x8d,0x8f,0x90,0x4d,0x00,0x00 } },
    { 0x650016, 5, { 0x83,0xf8,0x79,0x72,0xf5 } },
    { 0x650049, 7, { 0xc6,0x87,0x74,0x4f,0x00,0x00,0x01 } },
    { 0x6500e6, 5, { 0xbb,0x79,0x00,0x00,0x00 } },
    { 0x650343, 5, { 0xbe,0x79,0x00,0x00,0x00 } },
    { 0x650557, 6, { 0x8d,0xbd,0x90,0x4d,0x00,0x00 } },
    { 0x650563, 3, { 0x83,0xc0,0xfb } },  { 0x6505ad, 3, { 0x8d,0x4e,0xfb } },
    { 0x650796, 3, { 0x83,0xfe,0x0b } },  { 0x6507a8, 3, { 0x83,0xf8,0x0b } },
    { 0x6508cb, 3, { 0x83,0xc0,0xfb } },  { 0x6508eb, 3, { 0x83,0xc1,0xfb } },
    { 0x650b33, 3, { 0x6b,0xc0,0xf5 } },  { 0x650b3a, 6, { 0x8d,0x81,0x90,0x4d,0x00,0x00 } },
    { 0x650b40, 5, { 0xba,0x0b,0x00,0x00,0x00 } },
    { 0x650b88, 3, { 0x83,0xfd,0x0a } },  { 0x650b8d, 3, { 0x83,0xfb,0x0a } },
    { 0x650b98, 7, { 0x89,0x04,0x95,0x90,0xee,0xd7,0x00 } },
    { 0x650bf9, 5, { 0xb8,0xa3,0x8b,0x2e,0xba } }, { 0x650c02, 3, { 0xc1,0xef,0x03 } }, { 0x650c06, 3, { 0x6b,0xff,0x0b } },
    { 0x650c14, 5, { 0xb8,0xa3,0x8b,0x2e,0xba } }, { 0x650c1d, 3, { 0xc1,0xe9,0x03 } }, { 0x650c21, 3, { 0x6b,0xc9,0x0b } },
    { 0x650c26, 5, { 0xb8,0xa3,0x8b,0x2e,0xba } }, { 0x650c2d, 3, { 0xc1,0xea,0x03 } }, { 0x650c30, 3, { 0x6b,0xd2,0xf5 } },
    { 0x650c35, 5, { 0xb8,0xa3,0x8b,0x2e,0xba } }, { 0x650c3c, 3, { 0xc1,0xea,0x03 } }, { 0x650c43, 3, { 0x6b,0xd2,0xf5 } },
    { 0x650c50, 3, { 0x6b,0xd2,0x0b } },
    { 0x650c55, 7, { 0x89,0x04,0x95,0x90,0xee,0xd7,0x00 } },
    { 0x650c8f, 5, { 0xba,0x0b,0x00,0x00,0x00 } },
    { 0x650cb0, 6, { 0x8b,0x90,0x90,0xee,0xd7,0x00 } },
    { 0x650cbe, 5, { 0x3d,0xe4,0x01,0x00,0x00 } },
};
static void PatchGrassGrid() {
    if (g_build != 9) return;
    for (const GridSite& g : kGridSites) {
        uint8_t want[8]; memcpy(want, g.b, g.n);
        if (g.n >= 6 && *(uint32_t*)(want + g.n - 4) == 0xd7ee90) *(uint32_t*)(want + g.n - 4) += (uint32_t)g_delta;   // absolute address: relocated
        if (memcmp((void*)(g.at + g_delta), want, g.n)) { Log("Grass grid left at 11 x 11 (code at %06x does not match)", g.at); return; } }
    const int N = kGrid, N2 = N * N, H = N / 2;
    const uint32_t idx = 0xc + N2 * 0xa4, flag = idx + N2 * 4, size = (flag + 4 + 15) & ~15u, centre = idx + (H * N + H) * 4;
    int s = 0; while ((2 << s) <= N) s++;                          // shift so the reciprocal fits in 32 bits
    const uint32_t magic = (uint32_t)(((1ull << (32 + s)) + N - 1) / N);
    static uint32_t* arr = (uint32_t*)VirtualAlloc(nullptr, N2 * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    uint8_t* tr = TrampAlloc(128); if (!arr || !tr) { Log("Grass grid left at 11 x 11 (no memory)"); return; }
    auto at = [](uint32_t a) { return (uintptr_t)(a + g_delta); };
    auto put = [&](uint32_t a, std::initializer_list<uint8_t> l) { uint8_t b[16]; int i = 0; for (uint8_t x : l) b[i++] = x; Poke(at(a), b, i); };
    auto put32 = [&](uint32_t a, int off, uint32_t v) { Poke(at(a) + off, &v, 4); };
    auto jmpTo = [&](uint32_t a, uint8_t* to, int len) { uint8_t b[16]; memset(b, 0x90, sizeof b); b[0] = 0xe9; *(int32_t*)(b + 1) = (int32_t)((uintptr_t)to - (at(a) + 5)); Poke(at(a), b, len); };
    // "cmp eax,121 / jb back" with a bigger count: cmp eax,imm32 / jb back / jmp on
    auto cmpJb = [&](uint32_t a, uint32_t back) { uint8_t* p = tr; *p++ = 0x3d; *(uint32_t*)p = N2; p += 4; *p++ = 0x0f; *p++ = 0x82; Rel32(p, at(back)); p += 4;
        *p++ = 0xe9; Rel32(p, at(a + 5)); p += 4; jmpTo(a, tr, 5); tr = p; };
    put32(0x62598b, 1, size); put32(0x6259b3, 2, idx); cmpJb(0x6259c6, 0x6259c0);
    { uint8_t* p = tr; *p++ = 0x68; *(uint32_t*)p = N2; p += 4; *p++ = 0x68; *(uint32_t*)p = 0xa4; p += 4; *p++ = 0xe9; Rel32(p, at(0x6259f9)); p += 4; jmpTo(0x6259f2, tr, 7); tr = p; }
    put32(0x625a16, 2, flag); put32(0x64fd88, 2, idx); put32(0x64fd8e, 1, N2 - 1); put32(0x64fde2, 2, flag);
    { uint8_t* p = tr; *p++ = 0x05; *(uint32_t*)p = 0x84; p += 4; *p++ = 0x8d; *p++ = 0x91; *(uint32_t*)p = N2; p += 4; *p++ = 0xe9; Rel32(p, at(0x64fdf0)); p += 4; jmpTo(0x64fde8, tr, 8); tr = p; }
    put32(0x64fe25, 1, N2); put32(0x64fe5f, 2, flag);
    { uint8_t* p = tr; *p++ = 0x8d; *p++ = 0x8e; *(uint32_t*)p = N2; p += 4; *p++ = 0x8d; *p++ = 0x56; *p++ = 0xf0; *p++ = 0xe9; Rel32(p, at(0x64fe71)); p += 4; jmpTo(0x64fe6b, tr, 6); tr = p; }
    put32(0x64fe91, 2, idx); cmpJb(0x64fe9e, 0x64fe98); put32(0x64fec1, 2, flag); put32(0x64fed4, 2, centre);
    put32(0x650004, 2, idx); cmpJb(0x650016, 0x650010); put32(0x650049, 2, flag);
    put32(0x6500e6, 1, N2); put32(0x650343, 1, N2); put32(0x650557, 2, idx);
    const uint8_t mh = (uint8_t)-H, mn = (uint8_t)-N;
    put(0x650563, { 0x83,0xc0,mh }); put(0x6505ad, { 0x8d,0x4e,mh }); put(0x650796, { 0x83,0xfe,(uint8_t)N }); put(0x6507a8, { 0x83,0xf8,(uint8_t)N });
    put(0x6508cb, { 0x83,0xc0,mh }); put(0x6508eb, { 0x83,0xc1,mh });
    put(0x650b33, { 0x6b,0xc0,mn }); put32(0x650b3a, 2, idx); put32(0x650b40, 1, N);
    put(0x650b88, { 0x83,0xfd,(uint8_t)(N - 1) }); put(0x650b8d, { 0x83,0xfb,(uint8_t)(N - 1) }); put32(0x650b98, 3, (uint32_t)(uintptr_t)arr);
    for (uint32_t a : { 0x650bf9u, 0x650c14u, 0x650c26u, 0x650c35u }) put32(a, 1, magic);
    for (uint32_t a : { 0x650c02u, 0x650c1du, 0x650c2du, 0x650c3cu }) { uint8_t v = (uint8_t)s; Poke(at(a) + 2, &v, 1); }
    put(0x650c06, { 0x6b,0xff,(uint8_t)N }); put(0x650c21, { 0x6b,0xc9,(uint8_t)N }); put(0x650c30, { 0x6b,0xd2,mn }); put(0x650c43, { 0x6b,0xd2,mn });
    put(0x650c50, { 0x6b,0xd2,(uint8_t)N }); put32(0x650c55, 3, (uint32_t)(uintptr_t)arr); put32(0x650c8f, 1, N); put32(0x650cb0, 2, (uint32_t)(uintptr_t)arr);
    put32(0x650cbe, 1, N2 * 4);
    r_grassEdgeUnits = H * 32.0f + 16.0f;
    Log("Grass grid %d x %d tiles: grass can reach %.0f units", N, N, r_grassEdgeUnits);
}

// ---------------------------------------------------------------- grass reach (September build)
// Grass lives in an 11 x 11 grid of ground tiles that follows the camera, and the renderer draws none of it past 176
// units (0xc1efa8). Inside that, each kind of grass has its own, much shorter fade distance (23, 50 and 75 units in the
// first level): a tile only gets a kind of grass while the camera is within that distance plus a short fade band
// (0x686380), and the grass passes fade it out there (0x6abb60, 0x6ac130). Grass Distance moves every kind's distance
// out to 176, 336 or 496 units (the last two need the bigger grid above).
extern "C" { float g_grassT = 0, g_grassEdge = 176.0f, g_grassZero = 0; }
static bool r_capSet = false;
#define GRASS_REACH(reg, scratch, src) \
    "movss " reg ", dword ptr " src "\n sub esp, 16\n movups [esp], " scratch "\n movss " scratch ", dword ptr [_g_grassEdge]\n" \
    "subss " scratch ", " reg "\n maxss " scratch ", dword ptr [_g_grassZero]\n mulss " scratch ", dword ptr [_g_grassT]\n" \
    "addss " reg ", " scratch "\n movups " scratch ", [esp]\n add esp, 16\n ret\n"
NAKED Stub_GrassTile() { __asm__(GRASS_REACH("xmm1", "xmm2", "[eax+ebp+4]")); }   // which tiles get each kind of grass
NAKED Stub_GrassDraw() { __asm__(GRASS_REACH("xmm4", "xmm0", "[edx+4]")); }       // where the grass passes fade it out
static bool r_grassOk = false;
static void PatchGrass() {
    if (g_build != 9) return;
    static const uint8_t draw[] = { 0xf3,0x0f,0x10,0x62,0x04 }, tile[] = { 0xf3,0x0f,0x10,0x4c,0x28,0x04 };
    uint8_t *d1 = (uint8_t*)(0x6abd75 + g_delta), *d2 = (uint8_t*)(0x6ac345 + g_delta), *t = (uint8_t*)(0x68658a + g_delta);
    if (memcmp(d1, draw, 5) || memcmp(d2, draw, 5) || memcmp(t, tile, 6) || *(float*)(0xc1efa8 + g_delta) != 176.0f) {
        Log("Grass reach unavailable (code does not match)"); return; }
    uint8_t b[6] = { 0xe8, 0, 0, 0, 0, 0x90 };
    *(int32_t*)(b + 1) = (int32_t)((uintptr_t)Stub_GrassDraw - ((uintptr_t)d1 + 5)); Poke((uintptr_t)d1, b, 5);
    *(int32_t*)(b + 1) = (int32_t)((uintptr_t)Stub_GrassDraw - ((uintptr_t)d2 + 5)); Poke((uintptr_t)d2, b, 5);
    *(int32_t*)(b + 1) = (int32_t)((uintptr_t)Stub_GrassTile - ((uintptr_t)t + 5)); Poke((uintptr_t)t, b, 6);
    r_grassOk = true;
}
static void GrassReach() {
    if (!r_grassOk) return;
    if (!r_capSet) { r_capSet = true; if (r_grassEdgeUnits != 176.0f) Poke(0xc1efa8 + g_delta, &r_grassEdgeUnits, 4); }
    static const float kReach[4] = { 0, 176, 336, 496 };          // Original, Far, Very far, Maximum
    int lvl = cfg.grassReach < 0 ? 0 : cfg.grassReach > 3 ? 3 : cfg.grassReach;
    float edge = kReach[lvl] < r_grassEdgeUnits ? kReach[lvl] : r_grassEdgeUnits, t = lvl ? 1.0f : 0.0f;
    if (!lvl) edge = r_grassEdgeUnits;
    static int logged = -1; static DWORD since = 0;
    if (t != g_grassT || edge != g_grassEdge) { g_grassT = t; g_grassEdge = edge; since = GetTickCount(); }
    if (since && GetTickCount() - since > 1500 && logged != lvl) {      // once the setting has settled
        logged = lvl; since = 0; if (lvl) Log("Grass drawn out to %.0f units", edge); else Log("Grass at its original distances"); }
}

// ---------------------------------------------------------------- shadow map resolution (September build)
// The sun's two shadow cascades share one R32F texture of 1216 x 2432 (one 1216 square above the other), made once when
// the game starts (0x6215a0). Its size is written into the code that makes it, the viewport and scissor of each cascade
// (0x64e3b7...), the snapping of the cascades to whole texels (608 and 2/1216 at 0xc1ed64/0xc1ed60), the scale from
// atlas to cascade (1/1216 at 0xc1edbc), and the shaders that read it (1216, 2432 and half-texel steps in their
// constants). All of them are changed together for a finer map. Shaders are made once, so a change needs a restart.
// The finer map mostly shows in the far cascade, which Shadow Distance stretches.
static unsigned r_shadowN = 1216;
struct ShadowSite { uint32_t at; uint8_t n, imm; uint8_t b[11]; uint32_t mul; };   // imm: offset of the 32-bit size; mul: x1 or x2
static const ShadowSite kShadowSites[] = {
    { 0x6215b8, 5, 1, { 0x68,0xc0,0x04,0x00,0x00 }, 1 },                            // push 1216 (texture width)
    { 0x6215c3, 5, 1, { 0xb9,0x80,0x09,0x00,0x00 }, 2 },                            // mov ecx, 2432 (texture height)
    { 0x6215d3, 5, 1, { 0x68,0x80,0x09,0x00,0x00 }, 2 },                            // push 2432 (depth buffer height)
    { 0x6215e1, 5, 1, { 0x68,0xc0,0x04,0x00,0x00 }, 1 },                            // push 1216 (depth buffer width)
    { 0x64e3b7, 5, 1, { 0xbe,0xc0,0x04,0x00,0x00 }, 1 },                            // mov esi, 1216 (cascade top)
    { 0x64e3c0, 6, 2, { 0x8d,0xbe,0xc0,0x04,0x00,0x00 }, 1 },                       // lea edi, [esi+1216] (cascade bottom)
    { 0x64e405, 11, 7, { 0xc7,0x84,0x24,0xc0,0x01,0x00,0x00,0xc0,0x04,0x00,0x00 }, 1 },   // viewport width
    { 0x64e450, 11, 7, { 0xc7,0x84,0x24,0x98,0x00,0x00,0x00,0xc0,0x04,0x00,0x00 }, 1 },   // scissor right
    { 0x64e9f5, 8, 4, { 0x81,0x44,0x24,0x14,0xc0,0x04,0x00,0x00 }, 1 },             // next cascade, 1216 further
};
void ShadowResChoose(unsigned maxW, unsigned maxH) {
    static bool done; if (done || g_build != 9) return; done = true;
    // Twice as fine at most: the game is a 32-bit program without the large-address flag, and three or four times (100
    // to 190 MB more for the map and its depth buffer) ran it out of address space at 4K with 4x supersampling.
    int k = cfg.shadowRes > 0 ? 2 : 1;
    while (k > 1 && (1216u * k > maxW || 2432u * k > maxH)) k--;          // the graphics card's largest texture
    if (k == 1) { Log("Shadow maps 1216 x 1216 per cascade (the game's own)"); return; }
    for (const ShadowSite& x : kShadowSites) if (memcmp((void*)(x.at + g_delta), x.b, x.n)) { Log("Shadow maps left at 1216 (code at %06x does not match)", x.at); return; }
    static const uint32_t kConst[3][2] = { { 0xc1ed64, 0x44180000 }, { 0xc1ed60, 0x3ad79436 }, { 0xc1edbc, 0x3a579436 } };   // 608, 2/1216, 1/1216
    for (auto& c : kConst) if (*(uint32_t*)(c[0] + g_delta) != c[1]) { Log("Shadow maps left at 1216 (value at %06x does not match)", c[0]); return; }
    unsigned N = 1216u * k;
    for (const ShadowSite& x : kShadowSites) { uint32_t v = N * x.mul; Poke((x.at + g_delta) + x.imm, &v, 4); }
    float half = N / 2.0f, two = 2.0f / N, inv = 1.0f / N;
    Poke((0xc1ed64 + g_delta), &half, 4); Poke((0xc1ed60 + g_delta), &two, 4); Poke((0xc1edbc + g_delta), &inv, 4);
    r_shadowN = N; Log("Shadow maps %u x %u per cascade (%dx the game's)", N, N, k);
}
// Shader constants (def instructions) that describe the 1216 x 2432 atlas: its size, and half a texel across and down.
const void* ShadowResShader(const void* code, void*& tmp) {
    tmp = nullptr; if (r_shadowN == 1216 || !code) return code;
    const uint32_t* t = (const uint32_t*)code; if ((t[0] & 0xff00) < 0x0200) return code;   // shader model 2 or later only
    size_t n = 1; while (n < (1u << 20) && t[n] != 0x0000ffff) { uint32_t op = t[n] & 0xffff;
        n += op == 0xfffe ? 1 + ((t[n] >> 16) & 0x7fff) : 1 + ((t[n] >> 24) & 0xf); }
    if (n >= (1u << 20)) return code;
    const float N = (float)r_shadowN; int hits = 0; uint32_t* c = nullptr;
    for (size_t i = 1; i < n; ) { uint32_t op = t[i] & 0xffff; size_t len = op == 0xfffe ? 1 + ((t[i] >> 16) & 0x7fff) : 1 + ((t[i] >> 24) & 0xf);
        if (op == 0x51 && len == 6) for (int k = 2; k < 6; k++) {
            uint32_t v = t[i + k]; float to; bool hit = true;
            switch (v & 0x7fffffff) { case 0x44980000: to = N; break; case 0x45180000: to = 2 * N; break;   // 1216, 2432
                case 0x39d79436: to = .5f / N; break; case 0x39579436: to = .25f / N; break;               // 1/2432, 0.5/2432
                default: hit = false; }
            if (!hit) continue;
            if (!c) { c = (uint32_t*)malloc((n + 1) * 4); if (!c) return code; memcpy(c, t, (n + 1) * 4); }
            if (v & 0x80000000) to = -to; memcpy(&c[i + k], &to, 4); hits++; }
        i += len; }
    if (!c) return code;
    static int shaders; if (++shaders <= 3 || shaders % 50 == 0) Log("Shadow map size changed in shader %d (%d values)", shaders, hits);
    tmp = c; return c;
}

// ---------------------------------------------------------------- per-frame effect switches
static float* s_pCascadeEnd; static float s_cascadeEnd = 0;
static inline float Min3(float a, float b, float c) { float m = a < b ? a : b; return m < c ? m : c; }
#define FL(o) (*(float*)(f + (o)))
// Models have simpler versions for the distance, and the engine has a switch for each of its 15 kinds of object that
// turns that on (engine + 0xcc, one byte each; levels can set them with game.SetMeshLODForType). Even at four times the
// distance, larger pieces such as walls and bridges still switch to their simpler version within sight. With Object detail
// at its maximum, the switches are held off, so every model is drawn in full; lowering it gives back what the game had.
static void FullDetailModels(bool on) {
    static uint8_t saved[15]; static bool held[15];
    uint8_t* e = Engine(); if (!e) return;
    for (int i = 0; i < 15; i++) {
        uint8_t& b = e[0xcc + i];
        if (on) { if (b) { saved[i] = b; held[i] = true; b = 0; } }
        else if (held[i]) { if (!b) b = saved[i]; held[i] = false; }
    }
}
extern "C" void __cdecl ApplyFrameOverrides(uint8_t*, uint8_t* f) {
    uint8_t* fl = f + 0x41c;                       // per-frame feature flags
#ifdef BENCH
    BenchFrame(f);
    if (GetAsyncKeyState(VK_F9) & 1) Log("frame: dof %d edge %d grade %d fog %d grain %g vignTex %x vign %g bloom %g draw %g lod %g shadow %g %g %g grass %g %g %g", fl[0x7b], fl[0x7c], fl[0x7f], fl[0x0d], FL(0x3d8), *(uint32_t*)(f + 0x3c8), FL(0x3bc), FL(0x358), FL(0x134), FL(0x138), FL(0x13c), FL(0x150), FL(0x3e4), FL(0x140), FL(0x154), FL(0x3e8));
#endif
    if (!cfg.dof)        fl[0x7b] = 0;
    if (!cfg.colorGrade) fl[0x7f] = 0;
    if (!cfg.fog)        fl[0x0d] = 0;
    if (!cfg.vignette) { *(uint32_t*)(f + 0x3c8) = 0x2e; FL(0x3bc) = FL(0x3c0) = FL(0x3c4) = 1.0f; }
    if (cfg.bloomStrength != 1.0f) FL(0x358) *= cfg.bloomStrength;
    // The game's own quality scales (detailCullingScale, shaderLODScale, meshLODBias, ambmeshDensityScale in
    // Data/Config/BuddhaDefault.cfg). Each comes three times (settings file, level, current scene) and the game goes by
    // the smallest of the three, so the smallest is what gets multiplied, and all three are set to the result. A level or
    // scene that lowers one (many missions ask for 0.8 detail culling) still does, just from a higher starting point.
    if (cfg.drawDistance != 1.0f) {      // an object stays while (its size on screen x this) is big enough
        float c = Min3(FL(0x134), FL(0x148), FL(0x3dc)) * cfg.drawDistance; FL(0x134) = FL(0x148) = FL(0x3dc) = c;
    }
    if (cfg.lodDistance != 1.0f) {
        float h = Min3(FL(0x138), FL(0x14c), FL(0x3e0)) * cfg.lodDistance; FL(0x138) = FL(0x14c) = FL(0x3e0) = h;   // full materials: same rule
        float m = Min3(FL(0x144), FL(0x158), FL(0x3ec)) * cfg.lodDistance; FL(0x144) = FL(0x158) = FL(0x3ec) = m;   // model detail: distance is divided by the smallest
    }
    FullDetailModels(cfg.lodDistance > 3.99f);
    if (cfg.grass < 1.0f) {                                          // grass uses the smallest of three
        float g = Min3(FL(0x140), FL(0x154), FL(0x3e8)) * cfg.grass;
        FL(0x140) = FL(0x154) = FL(0x3e8) = g;
    }
    GrassReach();
    // Sun shadows come in two cascades: near (to 60.8 units) and far (to 228). Only the far end moves, so shadows reach
    // further while the cascade around the player keeps its full sharpness.
    if (s_cascadeEnd) { float end = s_cascadeEnd * cfg.shadowDistance; if (*s_pCascadeEnd != end) *s_pCascadeEnd = end; }
#ifdef DIAG
    DiagFrame(f);
#endif
}
// ---------------------------------------------------------------- one game update in every frame
// The world runs several clocks off the same frame time. The game clock (list[0]) stops while the game is paused or
// loading; a second one (list[2]) never stops, so the pause screen keeps moving. A frame is drawn whenever either of
// them has ticked. Both start out in step, so each frame carries exactly one game update. But a pause or a load lets
// the second clock run on alone, and from then on the two tick at different moments: the game also draws a frame for
// each of the second clock's ticks, with nothing new in the world, and moving things stutter (120 updates spread over
// 140 to 240 frames a second, unevenly). While the game clock runs at the same speed as the second one, keep the second
// one's next tick where the game clock's is. Only its timing moves, never the game's.
static inline uint32_t& U32(uint8_t* p, int o) { return *(uint32_t*)(p + o); }
static void KeepClocksInStep() {
    static uint8_t* lastC0; static uint32_t lastAcc, lastTicks, fixes; static DWORD lastLog;
    uint8_t* m = g_pWorldMgr ? *(uint8_t**)g_pWorldMgr : nullptr;
    uint8_t** list = m && U32(m, 0x54) == 1 && U32(m, 8) >> 6 >= 3 ? *(uint8_t***)(m + 0x10) : nullptr;
    uint8_t *c0 = list ? list[0] : nullptr, *c2 = list ? list[2] : nullptr;
    if (!c0 || !c2 || c0 == c2) { lastC0 = nullptr; return; }
    static bool told; if (!told) { told = true;
        Log("World clocks: game %06x %.5f s x%.2f, steady %06x %.5f s x%.2f", (unsigned)(*(uintptr_t*)c0 - g_delta), *(float*)(c0 + 0xa50), *(float*)(c0 + 0xa58),
            (unsigned)(*(uintptr_t*)c2 - g_delta), *(float*)(c2 + 0xa50), *(float*)(c2 + 0xa58)); }
    if (g_build == 9) {                                      // both must be one of the game's two clock types
        uintptr_t a = 0xbf4ba4 + g_delta, b = 0xc0ed04 + g_delta, v0 = *(uintptr_t*)c0, v2 = *(uintptr_t*)c2;
        if ((v0 != a && v0 != b) || (v2 != a && v2 != b)) { lastC0 = nullptr; return; }
    }
    uint32_t acc = U32(c0, 0xa5c), ticks = U32(c0, 0xa3c);   // +a5c time owed to the next tick, +a3c ticks so far
    bool running = c0 == lastC0 && (acc != lastAcc || ticks != lastTicks);
    lastC0 = c0; lastAcc = acc; lastTicks = ticks;
    if (!running) return;                                    // paused: the second clock keeps the pause screen going
    if (U32(c2, 0xa50) != U32(c0, 0xa50) || U32(c2, 0xa58) != U32(c0, 0xa58)) return;   // +a50 period, +a58 speed
    if (U32(c2, 0xa5c) == acc) return;
    U32(c2, 0xa5c) = acc; fixes++;
    DWORD now = GetTickCount();
    if (!lastLog || now - lastLog > 10000) { lastLog = now; Log("Clocks put back in step after a pause or load: one game update per frame again (%u so far)", fixes); }
}
#ifdef DIAG
int g_diagSlowMs, g_diagRate;
#endif
extern "C" void __cdecl MainThreadPump() {
#ifdef DIAG
    if (g_diagSlowMs > 0 && g_diagSlowMs < 1000) Sleep(g_diagSlowMs);
#endif
    SimRateSync(); KeepClocksInStep(); OverlayKeepHooks(); PadPump(); DisplayPump(); SplitPump(); WideUpdate();
#ifdef BENCH
    BenchPump();
#endif
#ifdef DIAG
    DiagPump();
#endif
    if (g_requestSaveOptions && InterlockedExchange(&g_requestSaveOptions, 0)) {
        uint8_t *p = RawProfile(), *q = p;
        uintptr_t fn = VA(0x6fe280);               // the game's own "apply and save options" (May: eax = profile, September: esi)
        if (p) __asm__ volatile("call %2" : "+a"(p), "+S"(q) : "b"(fn) : "ecx", "edx", "cc", "memory", "st", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7");
    }
}

// ---------------------------------------------------------------- verify, then write
static char g_why[160];
static bool Bad(const char* what, uintptr_t a) { snprintf(g_why, sizeof g_why, "%s at %06x does not match", what, (unsigned)a); Log("  %s", g_why); return false; }
static bool Same(const RAW& r) { return memcmp((void*)VA(r.at), r.was, r.n) == 0 ? true : Bad("code", r.at); }
static bool SameCall(uintptr_t at, uintptr_t target) {
    uint8_t* p = (uint8_t*)VA(at);
    return (p[0] == 0xe8 && (uintptr_t)(p + 5) + *(int32_t*)(p + 1) == VA(target)) ? true : Bad("call", at);
}
static void PutCall(uintptr_t at, void* to, int len) {
    uint8_t b[16]; memset(b, 0x90, sizeof b); b[0] = 0xe8; *(int32_t*)(b + 1) = (int32_t)((uintptr_t)to - (VA(at) + 5));
    Poke(VA(at), b, len);
}
static void PutJmp(uintptr_t at, void* to) {
    uint8_t b[5] = { 0xe9 }; *(int32_t*)(b + 1) = (int32_t)((uintptr_t)to - (VA(at) + 5)); Poke(VA(at), b, 5);
}
static const RAW kSlow   = { 0x77cd16, 6, { 0xff,0x83,0xe0,0,0,0 } };
static const RAW kStag   = { 0x513fb2, 3, { 0xf6,0xc2,0x01 } };
static const RAW kEarly  = { 0x6ec899, 2, { 0x74,0x16 } };
static const RAW kReady  = { 0x4abce0, 8, { 0xf3,0x0f,0x10,0x89,0xcc,0,0,0 } };
static const RAW kDirect = { 0x62532c, 6, { 0x0f,0x85,0xcf,0,0,0 } };     // jne +0xcf
static const RAW kFovSt  = { 0x486f5e, 5, { 0xf3,0x0f,0x11,0x45,0x08 } };

// The parts of the frame rate that are numbers: what the patched code reads, and tick counts written into instructions.
// Written from the original values every time, so the rate can change while the game runs (online: to the host's).
static void SimValues(int rate) {
    const float k = rate / 30.0f;
    g_rate = (float)rate; g_period = 1.0f / rate; g_flashStep = g_period;
    g_groundTicks = 8.0f * k; g_k = (unsigned)(k + 0.5f); if (!g_k) g_k = 1;
    for (auto& p : kSimImm32)  { uint32_t v = (uint32_t)(p.was * k + 0.5f); Poke(VA(p.at), &v, 4); if (p.at == 0x487062) g_fovBlend = 1.0f / v; }
    for (auto& p : kSimImm8)   { int v = (int)(p.was * k + 0.5f); uint8_t b = (uint8_t)(v > 127 ? 127 : v); Poke(VA(p.at), &b, 1); }
    unsigned wide = 0x2000; for (float r = k; r >= 1.5f; r /= 2) wide <<= 1;
    for (auto& p : kSimDice)   { uint32_t v = wide - 1; Poke(VA(p.at), &v, 4); }
    unsigned every = 1; while (every < 2 * k) every <<= 1;          // AI line-of-sight stagger: every 2 ticks at 30 Hz
    uint8_t mask = (uint8_t)(every - 1); Poke(VA(0x513fb4), &mask, 1);
}
static bool PatchSim(int rate) {
    bool ok = true;
    for (auto& p : kSimFloats) if (MEM<uint32_t>(p.at) != VA(p.was)) ok = Bad("constant", p.at);
    for (auto& p : kSimImm32)  if (MEM<uint32_t>(p.at) != p.was)     ok = Bad("timer", p.at);
    for (auto& p : kSimImm8)   if (MEM<uint8_t>(p.at) != p.was)      ok = Bad("timer", p.at);
    for (auto& p : kSimDice)   if (MEM<uint32_t>(p.at) != p.was)     ok = Bad("dice", p.at);
    if (!Same(kSlow) || !Same(kStag) || !Same(kEarly) || !Same(kReady)) ok = false;
    if (MEM<uint32_t>(0x6dc11f) != 0x0d100ff3 || MEM<uint32_t>(0x6dc123) != VA(0xbb0d70)) ok = Bad("code", 0x6dc11f);
    if (!ok) return false;                         // all or nothing: never run half-converted

    SimValues(rate);
    for (auto& p : kSimFloats) { uint32_t v = (uint32_t)(uintptr_t)p.to; Poke(VA(p.at), &v, 4); }
    uint8_t jmp = 0xeb; Poke(VA(0x6ec899), &jmp, 1);                // always finish the catch-up ticks before drawing
    PutJmp(0x4abce0, (void*)Stub_WeaponReady);
    PutCall(0x77cd16, (void*)Stub_SlowCounter, 6);
    PutCall(0x6dc11f, (void*)Stub_HudStep, 8);
    return true;
}

// ---------------------------------------------------------------- changing the rate while the game runs
// Online, every player's game must update at the same rate, tick for tick, so a player who joins someone's game
// switches to the host's rate for as long as they are in it (each player still draws at most their own frame rate: see
// PaceFrames). The world's clocks keep their tick length from when they were made, so they are given the new one too.
bool SimSetRate(int rate) {
    if (rate < 30 || rate > 240) return false;
    if (rate == g_activeRate) return true;
    float before = g_period;
    if (!g_simPatched) { if (!g_gfxPatched || !PatchSim(rate)) return false; g_simPatched = true; PatchCameraTracks(); }
    else SimValues(rate);
    int clocks = 0;
    if (uint8_t* m = g_pWorldMgr ? *(uint8_t**)g_pWorldMgr : nullptr) {
        uint8_t** list = *(uint8_t***)(m + 0x10); uint32_t n = *(uint32_t*)(m + 8) >> 6;
        for (uint32_t i = 0; list && i < n && i < 16; i++) { uint8_t* c = list[i]; if (!c) continue;
            if (g_build == 9) { uintptr_t v = *(uintptr_t*)c; if (v != 0xbf4ba4 + g_delta && v != 0xc0ed04 + g_delta) continue; }   // the game's two clock types
            float speed = *(float*)(c + 0xa58), per = *(float*)(c + 0xa50);      // +a50 tick length, +a54 ticks a second, +a58 speed
            if (!(speed > 0) || fabsf(per - speed * before) > before * speed * .01f) continue;   // a clock the game set some other way
            *(float*)(c + 0xa50) = speed * g_period; *(float*)(c + 0xa54) = g_rate / speed; clocks++; }
    }
    Log("Game updates: %d a second from now (%s; %d clocks moved)", rate, rate == g_ownRate ? "this player's own frame rate" : "the shared rate for online games", clocks);
    g_activeRate = rate;
    return true;
}
// Called on the game's thread: whenever the rate this game should run at differs from the one it runs at. Things in a
// level take their speeds and timings from the rate when they are made, so the rate changes while no world runs (a
// load), unless the change can't wait (joining someone's game, which loads their ship next).
static bool WorldPresent() { uint8_t* m = g_pWorldMgr ? *(uint8_t**)g_pWorldMgr : nullptr; return m && *(uint32_t*)(m + 0x54) != 0; }
void SimRateSync() {
    static int failed; static bool wasBetween;
    bool now = false; int want = OnlineTargetRate(&now);
#ifdef DIAG
    { extern int g_diagRate; if (g_diagRate >= 30 && g_diagRate <= 240) { want = g_diagRate; now = true; } }
#endif
    if (want < 30 || want > 240) want = g_ownRate;
    bool between = !WorldPresent();
    if (between != wasBetween) { wasBetween = between; Log(between ? "World: none (a load or the menus)" : "World: running"); }
    OnlineWorldSeen(between);
    if (want != g_activeRate && want != failed && (now || between)) {
        if (SimSetRate(want)) OnlineRateChanged(want);
        else { failed = want; Log("Game updates: could not switch to %d a second", want); }
    }
    g_drawEveryPass = t_drawGo && SmoothWanted();
}

bool ApplyPatches(HMODULE exe) {
    auto* dos = (IMAGE_DOS_HEADER*)exe; auto* nt = (IMAGE_NT_HEADERS*)((uint8_t*)exe + dos->e_lfanew);
    g_delta = (uintptr_t)exe - 0x400000;
    Log("IronBrigade.exe at %p, build stamp %lu", (void*)exe, (unsigned long)nt->FileHeader.TimeDateStamp);
    g_build = nt->FileHeader.TimeDateStamp == 1443173528 ? 9 : nt->FileHeader.TimeDateStamp == 1432243345 ? 5 : 0;
    if (!g_build) {
        snprintf(g_status, sizeof g_status, "This is a different build of the game, so nothing was changed.");
        Log("%s", g_status); return false;
    }
    g_exeOk = true;
    s_pProfile = (uint8_t**)VA(0xd470e8); s_pEngine = (uint8_t**)VA(0xd47094); g_pWorldMgr = VA(0xd47110); t_flash = VA(0x869b20); t_frame = VA(0x61da50);

    // effects, FOV and menu hooks
    if (SameCall(0x61bf33, 0x61da50) && SameCall(0x6dc13d, 0x869b20) && Same(kFovSt) && Same(kDirect) &&
        MEM<uint32_t>(0xb3d066) == VA(0x44e2e0) && MEM<uint8_t>(0x6ff290) == 0x51 && MEM<uint8_t>(0x6ff340) == 0x51) {
        PutCall(0x61bf33, (void*)Stub_FrameSettings, 5);
        PutCall(0x6dc13d, (void*)Stub_UiAdvance, 5);
        PutCall(0x486f5e, (void*)Stub_ClampFov, 5);
        // With depth of field and FXAA both off the game draws straight to the screen and skips its brightness and
        // vignette step, so the picture turns dark. Always take the normal route instead.
        const uint8_t always[6] = { 0xe9,0xd0,0,0,0,0x90 }; Poke(VA(0x62532c), always, 6);
        PutJmp(0x6ff290, (void*)Fov_FromMenu);
        PutJmp(0x6ff340, (void*)Fov_ToMenu);
        o_ShowOptions = (decltype(o_ShowOptions))VA(0x44e2e0); o_ToBoolean = (decltype(o_ToBoolean))VA(0x8e20a0);
        uint32_t h = (uint32_t)(uintptr_t)Hook_ShowOptions; Poke(VA(0xb3d066), &h, 4);
        s_pCascadeEnd = (float*)VA(0xd040a4); if (*s_pCascadeEnd == 228.0f) s_cascadeEnd = 228.0f; else Log("Shadow distance unavailable");
        g_gfxPatched = true; Log("Effects, FOV and menu hooks installed");
        PatchReticle(); InstallGyro();
#ifdef DIAG
        { char fl[MAX_PATH], buf[256] = ""; snprintf(fl, sizeof fl, "%s\\ibflags.txt", ModDir()); if (FILE* f = fopen(fl, "rb")) { fread(buf, 1, sizeof buf - 1, f); fclose(f); }
          if (!strstr(buf, "nograss")) PatchGrass(); else Log("test: grass reach not patched");
          if (!strstr(buf, "nogrid")) PatchGrassGrid(); else Log("test: grass grid not patched"); }
#else
        PatchGrass();
        PatchGrassGrid();
#endif
    } else snprintf(g_status, sizeof g_status, "Effect controls unavailable: %s", g_why);

    // frame rate
#ifdef BENCH
    if (cfg.frameRate == 30) PutJmp(0x4abce0, (void*)Stub_WeaponReady);
#endif
    if (cfg.frameRate == 30) Log("Frame rate left at the original 30");
    else if (g_gfxPatched && PatchSim(cfg.frameRate)) { g_simPatched = true; g_activeRate = g_ownRate = cfg.frameRate; Log("Simulation and rendering set to %d Hz", g_activeRate); PatchCameraTracks(); }
    if (g_build == 9 && g_gfxPatched) {
        static const uint8_t gate[20] = { 0x8b,0x8e,0x18,0x01,0,0, 0x3b,0xcf, 0x75,0x0a, 0x8b,0x96,0x1c,0x01,0,0, 0x3b,0xd3, 0x74,0x23 };
        uint8_t* at = (uint8_t*)(0x6e2997 + g_delta);
        if (!memcmp(at, gate, sizeof gate) && InstallSmooth()) { t_drawGo = 0x6e29ab + g_delta; t_drawSkip = 0x6e29ce + g_delta;
            uint8_t b[20]; memset(b, 0x90, sizeof b); b[0] = 0xe9; *(int32_t*)(b + 1) = (int32_t)((uintptr_t)Stub_DrawGate - ((uintptr_t)at + 5)); Poke((uintptr_t)at, b, sizeof b); }
        else Log("Smoothed frames unavailable (code does not match)");
    }
    else if (!g_status[0]) snprintf(g_status, sizeof g_status, "Frame rate left at 30: %s", g_why);
    return g_gfxPatched;
}

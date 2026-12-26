// Gyro aiming. A controller with a gyro (DualSense, DualShock 4, Switch Pro, Joy-Cons, Steam Deck and others SDL 3 reads
// one from) turns the camera directly, like a mouse: by the angle the controller turned, times the sensitivity. It is
// not a fake stick, so small and fast turns are exact, and both sticks go on working alongside.
//
// The controller's side (pad.cpp's thread): GamepadMotionHelpers (Jibb Smart, MIT) learns the gyro's drift whenever the
// controller rests and keeps track of where down is; from that comes the turn to the right and up, in the chosen space.
// It is added to totals that only grow, one pair for each player of a split screen.
//
// The game's side (its own thread, once per update): the camera controller (CoGameCameraController) keeps the mouse's
// turn speed at +0x16a4 (to the right) and +0x16a8 (down), in degrees per second, and takes it times the update's length
// off the camera's azimuth (+0x15e0) and altitude (+0x15e4), limits included. The gyro's turn since the last update is
// added there, after the game has averaged the mouse over five updates: no smoothing, no mouse sensitivity, no Invert
// Camera Y. The camera of each player is part of what they send in co-op, as with a mouse, so everyone stays in step.
#include "common.h"
#include <string.h>
#include <math.h>
#include <SDL3/SDL.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include "GamepadMotion.hpp"
#define NAKED extern "C" __attribute__((naked)) void

// ------------------------------------------------------------ the controller's side (pad.cpp's thread)
static const int kPads = 16;
static const double kUnit = 8192;                       // totals count in 1/8192 degree
struct Gyro {
    GamepadMotion* m; SDL_Gamepad* gc; SDL_SensorType g, a; bool has, hasAccel, on, accel;
    float acc[3], nominal; Uint64 ts;                   // the last accelerometer report; seconds between gyro reports as the controller says; the last one's time
    double right, up; int n;                            // degrees turned since the last pass, and from how many reports
    Uint64 batch; float every;                          // when reports last came in, and the usual time between that
    Uint64 wAt; double wSum; int wN, wBad; bool wGap, wOnce; float fix;   // the controller's own clock, checked against Windows'
    int cal; Uint64 calAt, calFrom; int calN; float lo[3], hi[3], old[3];   // Calibrate Now
    char name[80];
};
static Gyro s_g[kPads];
static volatile LONG s_cal = 0, s_calReq = 0; static volatile LONG s_calDone = 0;   // kCal*, asked for, when it ended (tick)
static double s_restX[5], s_restY[5];                   // parts of a unit not passed on yet
static volatile LONG s_x, s_y, s_t, s_zoom;             // player 1's: totals to the right and up, microseconds between reports, the view is zoomed in
static volatile LONG s_present = 0;                     // controllers with a gyro

void GyroClose(int i) {
    if (i < 0 || i >= kPads) return; Gyro& s = s_g[i]; if (s.has) InterlockedDecrement(&s_present);
    delete s.m; memset((void*)&s, 0, sizeof s);
}
void GyroOpen(int i, SDL_Gamepad* gc, const char* name) {
    GyroClose(i); if (i < 0 || i >= kPads || !gc) return; Gyro& s = s_g[i];
    // A pair of Joy-Cons has two gyros: the right hand's aims.
    static const SDL_SensorType g[3] = { SDL_SENSOR_GYRO, SDL_SENSOR_GYRO_R, SDL_SENSOR_GYRO_L }, a[3] = { SDL_SENSOR_ACCEL, SDL_SENSOR_ACCEL_R, SDL_SENSOR_ACCEL_L };
    for (int k = 0; k < 3 && !s.has; k++) if (SDL_GamepadHasSensor(gc, g[k])) { s.has = true; s.g = g[k]; s.a = a[k]; s.hasAccel = SDL_GamepadHasSensor(gc, a[k]); }
    if (!s.has) return;
    s.gc = gc; strncpy(s.name, name, sizeof s.name - 1); InterlockedIncrement(&s_present);
    s.m = new GamepadMotion();                           // a new one: it also learns how quiet this controller is when it rests
    s.m->SetCalibrationMode(GamepadMotionHelpers::Stillness | GamepadMotionHelpers::SensorFusion);
    Log("Gyro: %s has one (gyro aiming is %s)", s.name, cfg.gyroMode == 1 ? "on" : cfg.gyroMode ? "on while aiming" : "off");
}
static void CalStart(Gyro& s, Uint64 now) { s.m->ResetContinuousCalibration(); s.calFrom = now; s.calN = 0; }
static void CalEnd(Gyro& s, bool good) {
    s.m->PauseContinuousCalibration(); if (!good) s.m->SetCalibrationOffset(s.old[0], s.old[1], s.old[2], 1); s.cal = good ? 2 : 3;
    float x, y, z; s.m->GetCalibrationOffset(x, y, z);
    Log(good ? "Gyro: %s calibrated, it drifts by %.2f %.2f %.2f degrees per second" : "Gyro: %s was not left still, drift stays at %.2f %.2f %.2f degrees per second", s.name, x, y, z);
}
// One gyro report. SDL's axes: x to the right, y up, z towards the player; radians per second, metres per second squared.
void GyroReport(int i, const SDL_GamepadSensorEvent& e) {
    if (i < 0 || i >= kPads) return; Gyro& s = s_g[i]; if (!s.on) return;
    if (s.hasAccel && e.sensor == s.a) { memcpy(s.acc, e.data, sizeof s.acc); s.accel = true; return; }
    if (e.sensor != s.g || (s.hasAccel && !s.accel)) return;
    Uint64 was = s.ts, now = SDL_GetTicksNS(); s.ts = e.sensor_timestamp ? e.sensor_timestamp : 1; if (!was) { s.wAt = 0; return; }
    // How long the controller turned at this speed: by its own clock, unless that has run away from the real time (some
    // copies of PlayStation controllers count wrong): then the reports are taken as evenly spaced.
    double d = s.ts > was ? (s.ts - was) * 1e-9 : 0; bool gap = d >= .1; float dt = d > 0 && !gap ? (float)d : s.nominal;
    if (!s.wAt) { s.wAt = now; s.wSum = 0; s.wN = 0; s.wGap = false; } else { s.wSum += dt; s.wN++; s.wGap |= gap; }
    if (now - s.wAt > 1000000000ull) {
        double real = (now - s.wAt) * 1e-9;
        if (!s.wGap && real < 1.3 && s.wN > 20) {
            bool ok = fabs(s.wSum / real - 1) < .15; s.wBad = ok ? 0 : s.wBad + 1; if (ok && s.fix > 0) { s.fix = 0; Log("Gyro: %s keeps time again", s.name); }
            if (s.wBad >= 2 || (s.wBad && !s.wOnce)) { if (!(s.fix > 0)) Log("Gyro: the clock of %s is off (%.2f s in %.2f s), its reports are taken as evenly spaced", s.name, s.wSum, real); s.fix = (float)(real / s.wN); }
            s.wOnce = true; }
        s.wAt = 0; }
    if (s.fix > 0) dt = s.fix;
    float r[3]; for (int k = 0; k < 3; k++) r[k] = e.data[k] * (float)(180 / M_PI);
    float a[3] = { 0, 1, 0 }; if (s.hasAccel) for (int k = 0; k < 3; k++) a[k] = s.acc[k] / SDL_STANDARD_GRAVITY;
    s.m->ProcessMotion(r[0], r[1], r[2], a[0], a[1], a[2], dt);
    if (s.cal == 1) {       // Calibrate Now: the average of two seconds without movement
        bool moved = false; for (int k = 0; k < 3; k++) { if (!s.calN || r[k] < s.lo[k]) s.lo[k] = r[k]; if (!s.calN || r[k] > s.hi[k]) s.hi[k] = r[k]; moved |= s.hi[k] - s.lo[k] > 4; }
        if (moved) CalStart(s, now); else s.calN++;       // from the start, without this report
        if (s.calN >= 40 && now - s.calFrom >= 2000000000ull) CalEnd(s, true); else if (now - s.calAt > 20000000000ull) CalEnd(s, false);
        return;
    }
    // The turn, in degrees per second: up around the controller's own left-right axis, left by the chosen space.
    float up = 0, left = 0, gx, gy, gz;
    switch (cfg.gyroSpace) {
    case 1: s.m->GetWorldSpaceGyro(up, left); break;                                  // up and down, left and right as the room has them
    case 2: s.m->GetCalibratedGyro(gx, gy, gz); up = gx; left = gy; break;            // local yaw: turning the controller
    case 3: s.m->GetCalibratedGyro(gx, gy, gz); up = gx; left = gz; break;            // local roll: tilting it sideways, like a steering wheel
    default: s.m->GetPlayerSpaceGyro(up, left); break;                                // player space: around where up is, however it is held
    }
    s.right -= left * dt; s.up += up * dt; s.n++;
}
static void Pass(int player, double right, double up, float every) {     // to the camera of that player
    if (player < 1 || player > 4) player = 1;
    double x = right * kUnit + s_restX[player], y = up * kUnit + s_restY[player], xi = floor(x + .5), yi = floor(y + .5); s_restX[player] = x - xi; s_restY[player] = y - yi;
    volatile LONG *px = &s_x, *py = &s_y, *pt = &s_t;
    if (player > 1) { SplitIn* in = SplitNetInput(player); if (!in) return; px = &in->gx; py = &in->gy; pt = &in->gt; }
    InterlockedExchange(pt, (LONG)(every * 1e6f)); InterlockedExchangeAdd(px, (LONG)xi); InterlockedExchangeAdd(py, (LONG)yi);
}
// Every pass of the thread, for every controller, after its reports: `player` whose it is, `use` it is the one played
// with, `aim` the left trigger is held.
void GyroPass(int i, int player, bool use, bool aim) {
    if (i < 0 || i >= kPads) return; Gyro& s = s_g[i]; if (!s.has) return;
    bool want = cfg.gyroMode != 0 || s_cal == kCalRunning;
    if (want != s.on) {      // read only while it is used: the gyro's reports cost a wireless controller's battery
        SDL_SetGamepadSensorEnabled(s.gc, s.g, want); if (s.hasAccel) SDL_SetGamepadSensorEnabled(s.gc, s.a, want);
        s.on = want; s.accel = false; s.ts = 0; s.batch = 0; s.n = 0; s.right = s.up = 0; s.wAt = 0; s.wBad = 0; s.m->ResetMotion();
        float hz = SDL_GetGamepadSensorDataRate(s.gc, s.g); s.nominal = hz >= 20 && hz <= 2000 ? 1 / hz : .004f; if (want && !(s.every > 0)) s.every = s.nominal;
    }
    if (!s.on || !s.n) return;
    Uint64 now = SDL_GetTicksNS(); if (s.batch) { float d = (now - s.batch) * 1e-9f; if (d < .05f) s.every += (d - s.every) * .05f; } s.batch = now;
    if (player > 1) { if (SplitIn* in = SplitNetInput(player)) aim |= in->zoom != 0; } else aim |= s_zoom != 0;       // looking through a scope is aiming too
    if (use && s.cal != 1 && (cfg.gyroMode == 1 || (cfg.gyroMode == 2 && aim))) Pass(player, s.right * cfg.gyroSens, s.up * cfg.gyroSens, s.every);
    s.right = s.up = 0; s.n = 0;
}
void GyroThread() {          // once per pass, after the controllers: Calibrate Now, from its start to its end
    if (InterlockedExchange(&s_calReq, 0)) {
        int n = 0; Uint64 now = SDL_GetTicksNS();
        for (auto& s : s_g) if (s.has) { n++; if (s.cal != 1) s.m->GetCalibrationOffset(s.old[0], s.old[1], s.old[2]); s.cal = 1; s.calAt = now; CalStart(s, now); s.m->StartContinuousCalibration(); }
        InterlockedExchange(&s_cal, n ? kCalRunning : kCalNoGyro); s_calDone = (LONG)GetTickCount(); if (n) Log("Gyro: calibrating (%d controller%s)", n, n > 1 ? "s" : "");
    }
    if (s_cal != kCalRunning) return;
    int run = 0, bad = 0, good = 0; Uint64 now = SDL_GetTicksNS();
    for (auto& s : s_g) if (s.has) { if (s.cal == 1 && now - s.calAt > 22000000000ull) CalEnd(s, false); run += s.cal == 1; good += s.cal == 2; bad += s.cal == 3; }      // (also one that sends nothing)
    if (!run) { for (auto& s : s_g) s.cal = 0; s_calDone = (LONG)GetTickCount(); InterlockedExchange(&s_cal, !good && !bad ? kCalNoGyro : bad ? kCalMoved : kCalDone); }
}
void GyroCalibrate() { if (!PadsBySdl()) { InterlockedExchange(&s_cal, kCalNoGyro); s_calDone = (LONG)GetTickCount(); return; } if (s_cal != kCalRunning) { s_calDone = (LONG)GetTickCount(); InterlockedExchange(&s_calReq, 1); } }
int  GyroCalState() { if (s_calReq) return kCalRunning; LONG c = s_cal; if (c != kCalRunning && c != kCalNone && GetTickCount() - (DWORD)s_calDone > 5000) return kCalNone; return c; }
int  GyroCount() { return s_present; }
bool GyroOf(int i) { return i >= 0 && i < kPads && s_g[i].has; }

// ------------------------------------------------------------ the game's side
extern "C" uintptr_t t_gyMouse, t_gyAzimuth, t_gyComp, t_gyCamType;
uintptr_t t_gyMouse, t_gyAzimuth, t_gyComp, t_gyCamType;
static uint8_t* s_fed;                                  // the camera controller that got the player's input since its last update
#ifdef DIAG
volatile LONG g_testMx, g_testMy; static float s_lookYaw, s_lookPitch;
#endif
// `in`: the player's input for this update. Its byte +0x23 says that it counts: the game clears it while a menu is open.
extern "C" void __cdecl GyroFed(uint8_t* cc, const uint8_t* in, float* mouse) {
    s_fed = in[0x23] ? cc : nullptr;
#ifdef DIAG
    static uint8_t* seen[8]; static int n; bool k = false; for (int i = 0; i < n; i++) k |= seen[i] == cc; if (!k && n < 8) { seen[n++] = cc; Log("Gyro: input %p reaches camera controller %p of entity %p", in, cc, *(void**)(cc + 8)); }
    static int was = -1; if (in[0x23] != was) { was = in[0x23]; Log("Gyro: input %s", was ? "counts" : "is off (a menu)"); }
    if (LONG v = InterlockedExchange(&g_testMx, 0)) { mouse[0] += v; Log("test mouse x %ld at azimuth %.2f", v, *(float*)(cc + 0x15e0)); }
    if (LONG v = InterlockedExchange(&g_testMy, 0)) { mouse[1] += v; Log("test mouse y %ld at altitude %.2f", v, *(float*)(cc + 0x15e4)); }
#else
    (void)mouse;
#endif
}
#ifdef DIAG
// where the camera really looks: it is placed at `pos` and looks at `to`
extern "C" void __cdecl GyroLook(uint8_t* cc, float* pos, float* to) {
    float x = to[0] - pos[0], y = to[1] - pos[1], z = to[2] - pos[2]; s_lookYaw = atan2f(x, z) * 57.29578f; s_lookPitch = atan2f(y, sqrtf(x * x + z * z)) * 57.29578f; (void)cc;
}
extern "C" uintptr_t t_gyPlace; uintptr_t t_gyPlace;
#endif
// A component of an entity, the way the camera's update finds its camera (0x49a917: entity in eax, type in edi).
NAKED Stub_GyComp() { __asm__("push edi\n push esi\n push ebx\n mov eax, dword ptr [esp+16]\n mov edi, dword ptr [_t_gyCamType]\n mov edi, dword ptr [edi]\n call dword ptr [_t_gyComp]\n pop ebx\n pop esi\n pop edi\n ret\n"); }
static float ViewOf(uint8_t* cc) {                      // the camera's vertical FOV in degrees, 0 if there is none
    void* ent = *(void**)(cc + 8); if (!ent) return 0; uint8_t* cam = ((uint8_t*(__cdecl*)(void*))(void*)Stub_GyComp)(ent);
    float v = cam ? *(float*)(cam + 0x80) : 0; return v > 1 && v < 179 ? v : 0;
}
extern "C" void __cdecl GyroTurn(uint8_t* cc, float dt) {       // before the camera's update, `dt` seconds long
    if (s_fed != cc) return; s_fed = nullptr; if (!(dt > 0)) return;     // another player's camera, or no input: a cutscene, a menu, the pause
    static LONG lastX, lastY; static DWORD at; static float pendX, pendY, left;
    volatile LONG *px = &s_x, *py = &s_y, *pt = &s_t, *pz = &s_zoom;
    if (SplitGuest()) { SplitIn* in = SplitNetInput(g_player); if (!in) return; px = &in->gx; py = &in->gy; pt = &in->gt; pz = &in->zoom; }
    LONG x = *px, y = *py; float dx = (float)((LONG)(x - lastX) / kUnit), dy = (float)((LONG)(y - lastY) / kUnit); lastX = x; lastY = y;
    DWORD now = GetTickCount(); bool stale = now - at > 250; at = now;
    // Aiming in: the narrower the view, the slower, so that the picture moves with the hand as before.
    float v = ViewOf(cc), base = SettingVFov(), k = 1; if (v > 0 && base > 1 && v < base) k = tanf(v * (float)(M_PI / 360)) / tanf(base * (float)(M_PI / 360));
    LONG zoom = k < .9f; if (*pz != zoom) InterlockedExchange(pz, zoom);
    if (stale || InputBlocked()) { pendX = pendY = 0; return; }
    // A controller that reports less often than the camera moves (Switch controllers: every 15 ms) has each report spread
    // over the updates until the next one; otherwise the turn is passed on whole, at once.
    float every = *pt * 1.25e-6f; if (every > .05f) every = .05f; if (dx || dy) { pendX += dx; pendY += dy; left = every; }
    float part = left > dt ? dt / left : 1; left -= dt; float ox = pendX * part, oy = pendY * part; pendX -= ox; pendY -= oy; if (!ox && !oy) return;
    uint8_t* set = cc + *(int*)(cc + 0x633c) * 0x17c; if (*(float*)(set + 0x2ae4) == 0) return;       // a camera the game lets nobody turn
    *(float*)(cc + 0x16a4) += ox * k / dt; *(float*)(cc + 0x16a8) -= oy * k / dt;
#ifdef DIAG
    static float sx, sy; static DWORD told; sx += ox * k; sy += oy * k; if (now - told > 1000) { told = now; Log("Gyro: turned the camera %.2f right, %.2f up so far (azimuth %.2f, altitude %.2f; looks %.2f %.2f; view %.2f of %.2f, zoom %.3f)", sx, sy, *(float*)(cc + 0x15e0), *(float*)(cc + 0x15e4), s_lookYaw, s_lookPitch, v, base, k); }
#endif
}
#define SAVE_XMM "sub esp, 128\n movups [esp], xmm0\n movups [esp+16], xmm1\n movups [esp+32], xmm2\n movups [esp+48], xmm3\n movups [esp+64], xmm4\n movups [esp+80], xmm5\n movups [esp+96], xmm6\n movups [esp+112], xmm7\n"
#define LOAD_XMM "movups xmm0, [esp]\n movups xmm1, [esp+16]\n movups xmm2, [esp+32]\n movups xmm3, [esp+48]\n movups xmm4, [esp+64]\n movups xmm5, [esp+80]\n movups xmm6, [esp+96]\n movups xmm7, [esp+112]\n add esp, 128\n"
NAKED Stub_GyMouse() { __asm__("pushad\n" SAVE_XMM "lea eax, [esp+164]\n push eax\n push edi\n push ecx\n call _GyroFed\n add esp, 12\n" LOAD_XMM "popad\n jmp dword ptr [_t_gyMouse]\n"); }
NAKED Stub_GyAzimuth() { __asm__("pushad\n" SAVE_XMM "push dword ptr [esp+164]\n push eax\n call _GyroTurn\n add esp, 8\n" LOAD_XMM "popad\n jmp dword ptr [_t_gyAzimuth]\n"); }
#ifdef DIAG
NAKED Stub_GyPlace() { __asm__("pushad\n" SAVE_XMM "lea eax, [esp+180]\n push eax\n lea eax, [esp+172]\n push eax\n push dword ptr [esp+172]\n call _GyroLook\n add esp, 12\n" LOAD_XMM "popad\n jmp dword ptr [_t_gyPlace]\n"); }
#endif
void InstallGyro() {
    if (g_build != 9) return;
    auto callsTo = [](uintptr_t at, uintptr_t to) { uint8_t* p = (uint8_t*)(at + g_delta); return p[0] == 0xe8 && (uintptr_t)(p + 5) + *(int32_t*)(p + 1) == to + g_delta; };
    // the camera controller's input (0x4997a0) hands on the mouse; its update (0x49a710) works out the azimuth, then the altitude
    static const uint8_t mouse[] = { 0x8b, 0x87, 0x90, 0, 0, 0, 0x8b, 0x8f, 0x8c, 0, 0, 0, 0x50, 0x51, 0x8b, 0xce }, sub[] = { 0xf3, 0x0f, 0x10, 0x83, 0xa8, 0x16, 0x00, 0x00 };
    if (!callsTo(0x499936, 0x4991b0) || memcmp((void*)(0x499926 + g_delta), mouse, sizeof mouse) || !callsTo(0x49aa31, 0x4965e0) || !callsTo(0x49aa41, 0x496cc0) ||
        memcmp((void*)(0x4971ce + g_delta), sub, sizeof sub) || !callsTo(0x49a92a, 0x71b6c0) || *(uint32_t*)(0x49a926 + g_delta) != 0xd6c3f4 + g_delta) { Log("Gyro aiming unavailable (code does not match)"); return; }
    t_gyMouse = 0x4991b0 + g_delta; t_gyAzimuth = 0x4965e0 + g_delta; t_gyComp = 0x71b6c0 + g_delta; t_gyCamType = 0xd6c3f4 + g_delta;
    int32_t r = (int32_t)((uintptr_t)Stub_GyMouse - (0x49993b + g_delta)); PokeBytes(0x499937 + g_delta, &r, 4);
    r = (int32_t)((uintptr_t)Stub_GyAzimuth - (0x49aa36 + g_delta)); PokeBytes(0x49aa32 + g_delta, &r, 4);
#ifdef DIAG
    if (callsTo(0x49ada9, 0x495630)) { t_gyPlace = 0x495630 + g_delta; r = (int32_t)((uintptr_t)Stub_GyPlace - (0x49adae + g_delta)); PokeBytes(0x49adaa + g_delta, &r, 4); }
#endif
    Log("Gyro aiming ready (%s)", cfg.gyroMode == 1 ? "always on" : cfg.gyroMode ? "while aiming" : "off");
}

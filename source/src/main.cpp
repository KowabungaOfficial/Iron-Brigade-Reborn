#include "common.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>

Settings cfg;
static char s_dir[MAX_PATH], s_ini[MAX_PATH], s_log[MAX_PATH];

void Log(const char* fmt, ...) {
    FILE* f = fopen(s_log, "a"); if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t); fprintf(f, "%02d:%02d:%02d  ", t.wHour, t.wMinute, t.wSecond);
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a); fputc('\n', f); fclose(f);
}
static const char* SEC = "Graphics";
static float ReadF(const char* k, float d, float lo, float hi) { char b[32], s[32]; snprintf(s, sizeof s, "%g", d); GetPrivateProfileStringA(SEC, k, s, b, sizeof b, s_ini); float v = (float)atof(b); return v < lo ? lo : v > hi ? hi : v; }
static int ReadI(const char* k, int d, int lo, int hi) { int v = (int)GetPrivateProfileIntA(SEC, k, d, s_ini); return v < lo ? lo : v > hi ? hi : v; }
static void WriteF(const char* k, float v) { char b[32]; snprintf(b, sizeof b, "%g", v); WritePrivateProfileStringA(SEC, k, b, s_ini); }
#define FIELDS(I, F) \
    I(FrameRate, frameRate, 30, 240) I(DepthOfField, dof, 0, 1) I(Vignette, vignette, 0, 1) I(ColorGrading, colorGrade, 0, 1) \
    I(Fog, fog, 0, 1) F(BloomStrength, bloomStrength, 0, 2) F(ShadowDistance, shadowDistance, .5f, 3) F(DrawDistance, drawDistance, .5f, 4) \
    F(DetailDistance, lodDistance, .5f, 4) F(GrassDensity, grass, 0, 4) I(AnisotropicFiltering, anisotropy, 0, 16) I(ShowFrameRate, showFps, 0, 1) I(MorePads, morePads, 0, 1) I(ButtonIcons, buttonIcons, 0, 2) I(Supersampling, ssaa, 1, 4) I(BorderlessWindow, borderless, 0, 1) I(MenuKey, menuKey, 1, 254) F(ControllerSensitivity, padSens, 3, 12) I(GrassDistance, grassReach, 0, 3) I(ShadowQuality, shadowRes, 0, 1) I(SmokeAndDust, smoke, 0, 1)
static const int kSettingsVersion = 3;
const char* ModDir() { return s_dir; }
void LoadSettings() {
    if (GetPrivateProfileIntA(SEC, "PlayStationPad", 1, s_ini) == 0 && GetPrivateProfileIntA(SEC, "MorePads", -1, s_ini) == -1) WriteF("MorePads", 0);   // 2.0/3.0 setting
    WritePrivateProfileStringA(SEC, "PlayStationPad", nullptr, s_ini);
    WritePrivateProfileStringA(SEC, "FilmGrain", nullptr, s_ini);          // until 3.3: the game never draws film grain
#define I(n, f, lo, hi) cfg.f = ReadI(#n, cfg.f, lo, hi);
#define F(n, f, lo, hi) cfg.f = ReadF(#n, cfg.f, lo, hi);
    FIELDS(I, F)
#undef I
#undef F
    if (cfg.ssaa == 3) cfg.ssaa = 2;
    if (cfg.grass > 1) { if (GetPrivateProfileIntA(SEC, "GrassDistance", -1, s_ini) == -1) cfg.grassReach = 1; cfg.grass = 1; }   // 3.3.5: Grass above 100 meant reach
    // Before 3.0 the draw and detail distances worked backwards, so values saved then mean the opposite now.
    if (ReadI("SettingsVersion", 0, 0, 1000) < kSettingsVersion && GetFileAttributesA(s_ini) != INVALID_FILE_ATTRIBUTES) {
        cfg.drawDistance = cfg.lodDistance = cfg.shadowDistance = 1.0f; WritePrivateProfileStringA(SEC, "EdgeBlendAA", nullptr, s_ini); SaveSettings();
        Log("Distance settings reset to 100%% (they work the right way round from version 3.0 on)");
    }
}
void SaveSettings() {
    WriteF("SettingsVersion", (float)kSettingsVersion);
#define I(n, f, lo, hi) WriteF(#n, (float)cfg.f);
#define F(n, f, lo, hi) WriteF(#n, cfg.f);
    FIELDS(I, F)
#undef I
#undef F
}

// ------------------------------------------------------------ DirectInput: pass-through, muted while the panel is open
typedef HRESULT (WINAPI *DI8C)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
typedef HRESULT (WINAPI *CreateDev_t)(void*, REFGUID, void**, LPUNKNOWN);
typedef HRESULT (WINAPI *GetState_t)(void*, DWORD, void*);
typedef HRESULT (WINAPI *GetData_t)(void*, DWORD, DIDEVICEOBJECTDATA*, DWORD*, DWORD);
static CreateDev_t o_CreateDev; static GetState_t o_GetState; static GetData_t o_GetData;
static void *s_mouse, *s_kb;
static const GUID kMouse = { 0x6F1D2B60,0xD5A0,0x11CF,{0xBF,0xC7,0x44,0x45,0x53,0x54,0,0} }, kKeyb = { 0x6F1D2B61,0xD5A0,0x11CF,{0xBF,0xC7,0x44,0x45,0x53,0x54,0,0} };
static HRESULT WINAPI Hook_GetState(void* d, DWORD n, void* p) {
    HRESULT h = o_GetState(d, n, p);
    if (SUCCEEDED(h) && p && d == s_mouse && n >= 8 && (((LONG*)p)[0] || ((LONG*)p)[1])) g_mouseLookTick = (LONG)GetTickCount();
    if (SUCCEEDED(h) && p && OverlayOpen() && (d == s_mouse || d == s_kb)) memset(p, 0, n); return h;
}
static HRESULT WINAPI Hook_GetData(void* d, DWORD sz, DIDEVICEOBJECTDATA* r, DWORD* n, DWORD fl) {
    HRESULT h = o_GetData(d, sz, r, n, fl);
    if (SUCCEEDED(h) && r && n && d == s_mouse) for (DWORD i = 0; i < *n; i++) { auto* e = (DIDEVICEOBJECTDATA*)((char*)r + i * sz); if (e->dwOfs < 8 && e->dwData) { g_mouseLookTick = (LONG)GetTickCount(); break; } }
    if (SUCCEEDED(h) && r && n && OverlayOpen() && (d == s_mouse || d == s_kb)) {      // keep only releases so nothing sticks
        DWORD k = 0; for (DWORD i = 0; i < *n; i++) { auto* e = (DIDEVICEOBJECTDATA*)((char*)r + i * sz); bool axis = d == s_mouse && e->dwOfs < 12;
            if (!axis && !(e->dwData & 0x80)) { if (k != i) memmove((char*)r + k * sz, e, sz); k++; } } *n = k; }
    return h;
}
static HRESULT WINAPI Hook_CreateDev(void* o, REFGUID g, void** out, LPUNKNOWN u) {
    HRESULT h = o_CreateDev(o, g, out, u); if (FAILED(h) || !out || !*out) return h;
    bool m = !memcmp(&g, &kMouse, sizeof g), k = !memcmp(&g, &kKeyb, sizeof g); if (m) s_mouse = *out; if (k) s_kb = *out;
    if (m || k) { void** v = *(void***)*out;
        if (v[9]  != (void*)Hook_GetState) { o_GetState = (GetState_t)v[9]; WritePtr(&v[9], (void*)Hook_GetState); }
        if (v[10] != (void*)Hook_GetData)  { o_GetData = (GetData_t)v[10];  WritePtr(&v[10], (void*)Hook_GetData); } }
    return h;
}
// The controller library reads every pad and shows it to the game as an Xbox pad, so the game's own DirectInput list of
// pads stays empty; otherwise a pad would count twice. Only the game's own DirectInput is filtered, not the library's.
typedef HRESULT (WINAPI *Enum_t)(void*, DWORD, LPDIENUMDEVICESCALLBACKA, LPVOID, DWORD); static Enum_t o_Enum; static void* s_gameDI;
static HRESULT WINAPI Hook_Enum(void* o, DWORD type, LPDIENUMDEVICESCALLBACKA cb, LPVOID ref, DWORD fl) {
    if (o == s_gameDI && (type == DI8DEVCLASS_GAMECTRL || type == DI8DEVCLASS_ALL) && PadsHideDirectInput()) {
        if (type == DI8DEVCLASS_GAMECTRL) { Log("Game's DirectInput pad list left empty (the controller library reads them)"); return DI_OK; }
    }
    return o_Enum(o, type, cb, ref, fl);
}
static bool GameCaller(void* ret) { HMODULE m = nullptr; return GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)ret, &m) && m == GetModuleHandleA(nullptr); }
extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE i, DWORD ver, REFIID iid, LPVOID* out, LPUNKNOWN u) {
    static DI8C real = nullptr;
    if (!real) { char p[MAX_PATH]; GetSystemDirectoryA(p, sizeof p); strcat(p, "\\dinput8.dll"); HMODULE m = LoadLibraryA(p); real = m ? (DI8C)GetProcAddress(m, "DirectInput8Create") : nullptr; }
    if (!real) { Log("The system dinput8.dll could not be loaded"); return E_FAIL; }
    HRESULT h = real(i, ver, iid, out, u);
    if (SUCCEEDED(h) && out && *out) { if (!s_gameDI && GameCaller(__builtin_return_address(0))) s_gameDI = *out; void** v = *(void***)*out; if (v[3] != (void*)Hook_CreateDev) { o_CreateDev = (CreateDev_t)v[3]; WritePtr(&v[3], (void*)Hook_CreateDev); }
        if (v[4] != (void*)Hook_Enum) { o_Enum = (Enum_t)v[4]; WritePtr(&v[4], (void*)Hook_Enum); } }
    return h;
}

// ------------------------------------------------------------ start-up
bool HookImport(HMODULE exe, const char* dll, const char* fn, void* to, void** was) {
    auto* b = (uint8_t*)exe; auto* nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT]; if (!dir.VirtualAddress) return false;
    for (auto* d = (IMAGE_IMPORT_DESCRIPTOR*)(b + dir.VirtualAddress); d->Name; d++) {
        if (_stricmp((char*)(b + d->Name), dll)) continue;
        auto* n = (IMAGE_THUNK_DATA*)(b + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk)); auto* t = (IMAGE_THUNK_DATA*)(b + d->FirstThunk);
        for (; n->u1.AddressOfData; n++, t++) { if (n->u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
            if (!strcmp((char*)((IMAGE_IMPORT_BY_NAME*)(b + n->u1.AddressOfData))->Name, fn)) { if (was) *was = (void*)t->u1.Function; return WritePtr((void**)&t->u1.Function, to); } } }
    return false;
}
bool HookOrdinal(HMODULE exe, const char* dll, int ord, void* to, void** was) {
    auto* b = (uint8_t*)exe; auto* nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT]; if (!dir.VirtualAddress) return false;
    for (auto* d = (IMAGE_IMPORT_DESCRIPTOR*)(b + dir.VirtualAddress); d->Name; d++) {
        if (_stricmp((char*)(b + d->Name), dll) || !d->OriginalFirstThunk) continue;
        auto* n = (IMAGE_THUNK_DATA*)(b + d->OriginalFirstThunk); auto* t = (IMAGE_THUNK_DATA*)(b + d->FirstThunk);
        for (; n->u1.AddressOfData; n++, t++) if ((n->u1.Ordinal & IMAGE_ORDINAL_FLAG) && IMAGE_ORDINAL(n->u1.Ordinal) == (unsigned)ord) { *was = (void*)t->u1.Function; return WritePtr((void**)&t->u1.Function, to); } }
    return false;
}
BOOL WINAPI DllMain(HINSTANCE self, DWORD why, LPVOID) {
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(self);
    GetModuleFileNameA(self, s_dir, sizeof s_dir); if (char* s = strrchr(s_dir, '\\')) *s = 0;
    snprintf(s_ini, sizeof s_ini, "%s\\IronBrigadeReborn.ini", s_dir); snprintf(s_log, sizeof s_log, "%s\\IronBrigadeReborn.log", s_dir);
    {   // the mod was called Graphics+ before 3.2: keep its settings, drop its old log
        char old[MAX_PATH]; snprintf(old, sizeof old, "%s\\GraphicsPlus.ini", s_dir); MoveFileA(old, s_ini);
        snprintf(old, sizeof old, "%s\\GraphicsPlus.log", s_dir); DeleteFileA(old);
    }
    DeleteFileA(s_log); Log("Iron Brigade Reborn 3.3.7"); LoadSettings();
    if (GetFileAttributesA(s_ini) == INVALID_FILE_ATTRIBUTES) SaveSettings();
    if (HMODULE u = GetModuleHandleA("user32.dll")) if (auto f = (BOOL(WINAPI*)())GetProcAddress(u, "SetProcessDPIAware")) f();   // otherwise Windows stretches a 4K window
    HMODULE exe = GetModuleHandleA(nullptr); if (ApplyPatches(exe) && g_build == 9) { InstallMenu(exe); InstallIcons(exe); }
    InstallDisplay(exe);
    InstallPads(exe);
    if (!HookImport(exe, "d3d9.dll", "Direct3DCreate9", (void*)Hook_Direct3DCreate9)) Log("Could not hook Direct3D: the settings panel will not appear");
    return TRUE;
}

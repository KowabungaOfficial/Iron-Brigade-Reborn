// Split screen: what is on the screen.
// Player 1's copy covers the screen with a view window of its own, always on top but never taking the focus or the
// mouse, that shows every copy's picture in its part of the screen. Windows itself draws them there (DWM thumbnails),
// straight from each copy's window, so no picture is copied by the mod. The other copies' windows stay behind player
// 1's, the size of their part of the screen. Videos and cutscenes are shown full screen: the view shows player 1's
// picture alone, and the other copies are muted meanwhile.
#include "common.h"
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <propsys.h>
#include <string.h>
#include <stdio.h>

HWND SplitNetWindow(int p); bool SplitNetAlive(int p); void SplitNetSetMode(LONG m); LONG SplitNetMode(); int SplitNetPlayerCount();
HWND SplitGameWindow();

// ------------------------------------------------------------ the parts of the screen
// 2 players: one above the other (layout 0) or side by side (layout 1). 3 or 4 players: quarters.
void SplitTiles(int players, int layout, int w, int h, RECT* t /* [5] */) {
    memset(t, 0, sizeof(RECT) * 5);
    if (players <= 1) { t[1] = { 0, 0, w, h }; return; }
    if (players == 2) {
        if (layout == 1) { t[1] = { 0, 0, w / 2, h }; t[2] = { w / 2, 0, w, h }; }
        else { t[1] = { 0, 0, w, h / 2 }; t[2] = { 0, h / 2, w, h }; }
        return;
    }
    t[1] = { 0, 0, w / 2, h / 2 }; t[2] = { w / 2, 0, w, h / 2 }; t[3] = { 0, h / 2, w / 2, h }; t[4] = { w / 2, h / 2, w, h };
}

// ------------------------------------------------------------ DWM thumbnails, loaded at run time
typedef HANDLE HTHUMB;
struct ThumbProps { DWORD flags; RECT dest, src; BYTE opacity; BOOL visible, clientOnly; };
enum { TNP_DEST = 1, TNP_SRC = 2, TNP_OPACITY = 4, TNP_VISIBLE = 8, TNP_CLIENTONLY = 16 };
typedef HRESULT (WINAPI* Reg_t)(HWND, HWND, HTHUMB*); typedef HRESULT (WINAPI* Unreg_t)(HTHUMB); typedef HRESULT (WINAPI* Upd_t)(HTHUMB, const ThumbProps*);
typedef HRESULT (WINAPI* SrcSize_t)(HTHUMB, SIZE*);
static Reg_t d_reg; static Unreg_t d_unreg; static Upd_t d_upd; static SrcSize_t d_size;

static HWND s_view; static volatile LONG s_viewOn, s_layout, s_players; static HTHUMB s_th[5]; static HWND s_thSrc[5];
static RECT s_screen;
static volatile LONG s_vidW, s_vidH;      // the full-screen video playing now
static void Fit(RECT box, int w, int h, RECT* out) {          // the largest w:h rectangle centred in box
    int bw = box.right - box.left, bh = box.bottom - box.top; if (w <= 0 || h <= 0) { *out = box; return; }
    int fw = bw, fh = (int)((double)bw * h / w + .5); if (fh > bh) { fh = bh; fw = (int)((double)bh * w / h + .5); }
    out->left = box.left + (bw - fw) / 2; out->top = box.top + (bh - fh) / 2; out->right = out->left + fw; out->bottom = out->top + fh;
}
static void UpdateThumbs() {
    HWND host = SplitGameWindow(); if (!host || !s_view) return;
    int players = s_players; LONG mode = SplitNetMode();
    RECT tiles[5]; int w = s_screen.right - s_screen.left, h = s_screen.bottom - s_screen.top; SplitTiles(players, s_layout, w, h, tiles);
    for (int p = 1; p <= 4; p++) {
        HWND src = p == 1 ? host : SplitNetWindow(p);
        if (p > players || (src && !IsWindow(src))) src = nullptr;
        if (src != s_thSrc[p]) { if (s_th[p]) d_unreg(s_th[p]); s_th[p] = nullptr; s_thSrc[p] = src; if (src && FAILED(d_reg(s_view, src, &s_th[p]))) s_th[p] = nullptr; }
        if (!s_th[p]) continue;
        ThumbProps tp = {}; tp.flags = TNP_DEST | TNP_SRC | TNP_VISIBLE | TNP_OPACITY | TNP_CLIENTONLY; tp.opacity = 255; tp.clientOnly = TRUE; tp.visible = TRUE;
        RECT cr = { 0, 0, 0, 0 }; GetClientRect(src, &cr); tp.src = cr;      // the whole picture, unless a video says otherwise
        RECT whole = { 0, 0, w, h };
        if (mode == 1 && p == 1 && s_vidW > 0 && s_vidH > 0) {
            // A video: the game draws it at its own shape, as large as fits, in the middle of player 1's picture, which
            // is still the size of player 1's part (it cannot change while a video plays). Only the video is shown, as
            // large as it fits on the screen.
            double a = (double)s_vidW / s_vidH, wt = tiles[1].right - tiles[1].left, ht = tiles[1].bottom - tiles[1].top, vw, vh;
            if (wt / ht > a) { vh = ht; vw = ht * a; } else { vw = wt; vh = wt / a; }
            double sx = cr.right / wt, sy = cr.bottom / ht, vx = (wt - vw) / 2, vy = (ht - vh) / 2;
            tp.src = { (LONG)(vx * sx + .5), (LONG)(vy * sy + .5), (LONG)((vx + vw) * sx + .5), (LONG)((vy + vh) * sy + .5) };
            Fit(whole, s_vidW, s_vidH, &tp.dest);
        } else if (mode && p == 1) tp.dest = whole;   // a cutscene: player 1's picture, drawn at the screen's full size
        else if (mode) tp.visible = FALSE;
        else tp.dest = tiles[p];
        d_upd(s_th[p], &tp);
    }
}
static LRESULT CALLBACK ViewProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_ERASEBKGND: { RECT r; GetClientRect(h, &r); FillRect((HDC)w, &r, (HBRUSH)GetStockObject(BLACK_BRUSH)); return 1; }
    case WM_TIMER: {
        HWND host = SplitGameWindow(); HWND fg = GetForegroundWindow(); bool ours = fg == host || fg == h;
        for (int p = 2; p <= 4 && !ours; p++) if (fg && fg == SplitNetWindow(p)) ours = true;
        bool show = s_viewOn && host && ours && !IsIconic(host);
        if (show) { MONITORINFO mi = { sizeof mi }; if (GetMonitorInfoA(MonitorFromWindow(host, MONITOR_DEFAULTTONEAREST), &mi) && memcmp(&mi.rcMonitor, &s_screen, sizeof s_screen)) {
                s_screen = mi.rcMonitor; SetWindowPos(h, HWND_TOPMOST, s_screen.left, s_screen.top, s_screen.right - s_screen.left, s_screen.bottom - s_screen.top, SWP_NOACTIVATE); } }
        if (show != (IsWindowVisible(h) != 0)) { ShowWindow(h, show ? SW_SHOWNOACTIVATE : SW_HIDE); if (show) SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }
        if (show) UpdateThumbs();
        return 0; }
    }
    return DefWindowProcA(h, m, w, l);
}
static DWORD WINAPI ViewThread(void*) {
    WNDCLASSA wc = {}; wc.lpfnWndProc = ViewProc; wc.hInstance = GetModuleHandleA(nullptr); wc.lpszClassName = "IronBrigadeRebornSplitView"; wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassA(&wc);
    s_view = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, wc.lpszClassName, "Iron Brigade split screen",
                             WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr);
    if (!s_view) { Log("Split screen view could not be made (error %lu)", GetLastError()); return 0; }
    SetLayeredWindowAttributes(s_view, 0, 255, LWA_ALPHA);
    SetTimer(s_view, 1, 15, nullptr);
    MSG m; while (GetMessageA(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageA(&m); }
    return 0;
}
bool SplitViewStart(int players, int layout) {
    if (!d_reg) { HMODULE dwm = LoadLibraryA("dwmapi.dll"); if (dwm) { d_reg = (Reg_t)GetProcAddress(dwm, "DwmRegisterThumbnail"); d_unreg = (Unreg_t)GetProcAddress(dwm, "DwmUnregisterThumbnail");
        d_upd = (Upd_t)GetProcAddress(dwm, "DwmUpdateThumbnailProperties"); d_size = (SrcSize_t)GetProcAddress(dwm, "DwmQueryThumbnailSourceSize"); } }
    if (!d_reg || !d_unreg || !d_upd) { Log("Split screen needs the Windows desktop compositor (dwmapi)"); return false; }
    InterlockedExchange(&s_players, players); InterlockedExchange(&s_layout, layout); InterlockedExchange(&s_viewOn, 1);
    if (!s_view) CloseHandle(CreateThread(nullptr, 0, ViewThread, nullptr, 0, nullptr));
    Log("Split screen view: %d players, %s", players, players == 2 ? (layout ? "side by side" : "one above the other") : "quarters");
    return true;
}
void SplitViewStop() { InterlockedExchange(&s_viewOn, 0); }
bool SplitViewOn() { return s_viewOn != 0; }
// Player 1's picture size while the split is shown (the size of its part of the screen).
bool SplitViewHostSize(unsigned* w, unsigned* h) {
    if (!s_viewOn || SplitGuest() || SplitNetMode() == 2) return false;    // a cutscene: the whole screen
    HWND host = SplitGameWindow(); MONITORINFO mi = { sizeof mi }; if (!host || !GetMonitorInfoA(MonitorFromWindow(host, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    RECT t[5]; SplitTiles(s_players, s_layout, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, t);
    *w = t[1].right - t[1].left; *h = t[1].bottom - t[1].top; return *w > 0 && *h > 0;
}

// ------------------------------------------------------------ cameras that missed a change of the window's size
// The game gives a camera the size of the window it draws in when the camera is made, and works out the picture's shape
// from it. A camera made while the window had another size (before the display mode changed, or before a borderless
// window was put at the screen's size) kept that size, and its picture came out stretched to the window's new shape:
// people looked wide on an ultrawide screen. A camera the size the game's window had earlier is given its size now.
static volatile LONG s_winW, s_winH;                                 // the game window's size now
static LONG s_seenW[16], s_seenH[16]; static int s_nSeen;            // sizes it had before (from its own size messages)
void WindowSizeSeen(int w, int h) {      // the game window's thread (its size messages), and when the device is made
    if (w <= 0 || h <= 0 || (w == s_winW && h == s_winH)) return;
    if (s_winW > 0) { int i = 0; while (i < s_nSeen && !(s_seenW[i] == s_winW && s_seenH[i] == s_winH)) i++;
        if (i == s_nSeen) { int k = s_nSeen < 16 ? s_nSeen++ : 15; s_seenW[k] = s_winW; s_seenH[k] = s_winH; } }
    InterlockedExchange(&s_winH, h); InterlockedExchange(&s_winW, w);
}
static bool FixStaleCamera(uint32_t* wh, uint8_t* cam) {
    LONG w = s_winW, h = s_winH; if (w <= 0 || h <= 0 || (wh[0] == (uint32_t)w && wh[1] == (uint32_t)h)) return false;
    for (int i = 0; i < s_nSeen; i++) if (wh[0] == (uint32_t)s_seenW[i] && wh[1] == (uint32_t)s_seenH[i]) {
        static int told; if (told++ < 8) Log("A camera still had the window's earlier size %ux%u: now %ldx%ld", wh[0], wh[1], w, h);
        wh[0] = w; wh[1] = h; *(int32_t*)(cam + 0x510) = -1; *(int32_t*)(cam + 0x514) = -1; return true; }
    return false;
}

// ------------------------------------------------------------ player 1's cameras (September build)
// The game gives its cameras the size of the window they draw in and works out the picture's shape from that. Player
// 1's window stays the size of the whole screen while split screen shows player 1 in a part of it, so player 1's
// picture came out stretched (twice as wide with two players one above the other). While the split is on, a camera
// the size of the whole screen is given the size of player 1's part, and the whole screen again while a cutscene
// fills the screen.
static volatile LONG s_tileW, s_tileH, s_fullW, s_fullH;     // player 1's part, and the whole screen (the pump sets them)
extern "C" void __cdecl FixCameraSize(uint8_t* cam) {
    if (!cam) return;
    uint32_t* wh = (uint32_t*)(cam + 0x84);
#ifdef DIAG
    { static uint8_t* sc[48]; static uint32_t sw[48], sh[48]; static int n; int i = 0;
      for (; i < n; i++) if (sc[i] == cam && sw[i] == wh[0] && sh[i] == wh[1]) break;
      if (i == n && n < 48) { sc[n] = cam; sw[n] = wh[0]; sh[n] = wh[1]; n++; Log("Camera %p: %ux%u", cam, wh[0], wh[1]); } }
#endif
    if (!s_viewOn) { FixStaleCamera(wh, cam); return; }
    uint32_t fw = (uint32_t)s_fullW, fh = (uint32_t)s_fullH, tw = (uint32_t)s_tileW, th = (uint32_t)s_tileH;
    if (!fw || !fh || !tw || !th || (fw == tw && fh == th)) return;    // (when the split ends the game resizes them itself)
    bool split = SplitNetMode() != 2;
    uint32_t fromW = split ? fw : tw, fromH = split ? fh : th;
    if (wh[0] != fromW || wh[1] != fromH) return;
    wh[0] = split ? tw : fw; wh[1] = split ? th : fh; *(int32_t*)(cam + 0x510) = -1; *(int32_t*)(cam + 0x514) = -1;
#ifdef DIAG
    static int c; if (c++ < 20) Log("Camera %p: %ux%u -> %ux%u", cam, fromW, fromH, wh[0], wh[1]);
#endif
}
// "mov esi,[ebx+510h]" in the camera update, just before it checks whether the camera changed: ebx = the camera.
extern "C" __attribute__((naked)) void Stub_CameraUpdate() { __asm__(
    "pushad\n push ebx\n call _FixCameraSize\n add esp, 4\n popad\n mov esi, dword ptr [ebx+0x510]\n ret\n"); }
static void UpdateCameraSizes() {        // main thread, player 1's copy, while split screen is on
    HWND host = SplitGameWindow(); MONITORINFO mi = { sizeof mi }; RECT c;
    if (!host || !GetMonitorInfoA(MonitorFromWindow(host, MONITOR_DEFAULTTONEAREST), &mi) || !GetClientRect(host, &c)) return;
    int w = mi.rcMonitor.right - mi.rcMonitor.left, h = mi.rcMonitor.bottom - mi.rcMonitor.top; RECT t[5]; SplitTiles(s_players, s_layout, w, h, t);
    InterlockedExchange(&s_fullW, c.right - c.left); InterlockedExchange(&s_fullH, c.bottom - c.top);       // the window's size, which the cameras get
    InterlockedExchange(&s_tileW, t[1].right - t[1].left); InterlockedExchange(&s_tileH, t[1].bottom - t[1].top);
}

// ------------------------------------------------------------ videos and cutscenes (player 1's copy)
static volatile LONG s_video;            // full-screen videos open
typedef void* (WINAPI* BinkOpen_t)(const char*, unsigned); typedef void (WINAPI* BinkClose_t)(void*);
static BinkOpen_t o_BinkOpen; static BinkClose_t o_BinkClose; static void* s_videos[8];
// Full-screen videos (the story videos, the credits) all start through one routine of the game's video player; the
// small videos on the ship's screens do not. That routine is given the file's name; the video file itself is then
// opened through the game's own file reading, so Bink never sees the name. The next video opened after it starts is
// the full-screen one, and it is full screen until Bink closes it.
static volatile LONG s_fsWanted; static DWORD s_fsUntil; static char s_fsName[64];
typedef int(__fastcall* PlayFull_t)(const char*, void*, void*, int, int, int, int);
static int __fastcall Hook_PlayFull(const char* file, void* edx, void* player, int a, int b, int c, int d) {
    const char* base = file && !IsBadStringPtrA(file, 260) ? file : "?"; for (const char* q = base; *q; q++) if (*q == '/' || *q == '\\') base = q + 1;
    strncpy(s_fsName, base, sizeof s_fsName - 1); s_fsUntil = GetTickCount() + 5000; InterlockedExchange(&s_fsWanted, 1);
    int r = ((PlayFull_t)(0x5c58d0 + g_delta))(file, edx, player, a, b, c, d);
    return r;
}
static void* WINAPI Hook_BinkOpen(const char* name, unsigned fl) {
    void* b = o_BinkOpen(name, fl);
    const uint32_t* dim = (const uint32_t*)b;               // a Bink starts with its width and height
#ifdef DIAG
    Log("Video opened: %ux%u, flags %08x%s", dim ? dim[0] : 0, dim ? dim[1] : 0, fl, s_fsWanted ? " (the full-screen one)" : "");
#endif
    if (b && s_fsWanted && (LONG)(GetTickCount() - s_fsUntil) < 0) {
        InterlockedExchange(&s_fsWanted, 0);
        for (auto& v : s_videos) if (!v) { v = b; InterlockedIncrement(&s_video); break; }
        if (dim) { InterlockedExchange(&s_vidW, (LONG)dim[0]); InterlockedExchange(&s_vidH, (LONG)dim[1]); }
        if (s_viewOn && SplitNetMode() != 1) { SplitNetSetMode(1); Log("Split screen: video full screen"); }   // now: no per-frame work during videos
        Log("Video %s: full screen", s_fsName);
    }
    return b;
}
static void WINAPI Hook_BinkClose(void* b) {
    for (auto& v : s_videos) if (v && v == b) { v = nullptr; if (InterlockedDecrement(&s_video) == 0 && SplitNetMode() == 1) { SplitNetSetMode(0); Log("Split screen: back to the split"); } }
    o_BinkClose(b);
}
static bool CutscenePlaying() {          // the game's own "is a cutscene playing" (September build)
    if (g_build != 9 || !*(void**)(0xd621e0 + g_delta)) return false;
    return ((bool(__cdecl*)())(0x74f850 + g_delta))();
}
int GameWorld();
static bool InMission() { return GameWorld() == 2; }   // the ship plays cutscenes too, behind its menus: those stay split
#ifdef DIAG
static void CutsceneDiag() {             // logs every change in the game's list of cutscenes
    if (g_build != 9) return; uint8_t* o = *(uint8_t**)(0xd621e0 + g_delta); if (!o) return;
    unsigned n = *(unsigned*)(o + 0x10) >> 6; uint32_t* a = *(uint32_t**)(o + 0x18); static char last[600]; char cur[600]; int k = 0;
    k += snprintf(cur + k, sizeof cur - k, "%u:", n);
    for (unsigned i = 0; i < n && i < 24 && a; i++) { uint8_t* e = (uint8_t*)a[i * 2]; uint8_t* d = e ? *(uint8_t**)(e + 8) : nullptr;
        k += snprintf(cur + k, sizeof cur - k, " [%u s%u f%d %p]", i, a[i * 2 + 1], d ? d[0xe0] : -1, (void*)d); if (k > 560) break; }
    if (strcmp(cur, last)) { strcpy(last, cur); Log("cutscenes %s", cur); }
}
#endif
void SplitViewPump() {                   // main thread, player 1's copy
#ifdef DIAG
    if (!SplitGuest()) CutsceneDiag();
#endif
    if (SplitGuest() || !s_viewOn) return;
    UpdateCameraSizes();
    LONG want = s_video > 0 ? 1 : CutscenePlaying() && InMission() ? 2 : 0;
    LONG was = SplitNetMode();
    // A cutscene is drawn at the screen's full size. (This used to break the co-op game, "game state authentication
    // failure": the reticle, which every player's game aims through, moved with the shape of the picture. It no longer
    // does; see AdjustReticleY in patches.cpp.)
    if (want != was) { SplitNetSetMode(want); Log(want == 1 ? "Split screen: video full screen" : want == 2 ? "Split screen: cutscene full screen" : "Split screen: back to the split");
        if ((want == 2) != (was == 2)) DisplayRequestRebuild(); }
}

// ------------------------------------------------------------ the other copies stay quiet: player 1's copy plays the sound for everyone
// (two or more copies playing the same music and explosions from different places only sound like an echo). Their
// own volume settings go to nothing (their saves are their own). Muting their sound outright instead (the game's
// sound.Mute, or the Windows mixer) kept missions from loading: the game waits for its sound to get going.
bool GameLua(const char* code, char* out, size_t cap);
void SplitGuestPump() {                  // main thread, the other copies
    static DWORD next; DWORD t = GetTickCount(); if ((LONG)(t - next) < 0) return; next = t + 3000;
    static bool said; char r[16];
    if (GameLua("if profile.GetFXVolume() > 0 or profile.GetMusicVolume() > 0 or profile.GetVoiceVolume() > 0 then profile.SetFXVolume(0) profile.SetMusicVolume(0) profile.SetVoiceVolume(0) end return 'ok'", r, sizeof r) && !said) {
        said = true; Log("Split screen: this copy's volume is off (player 1's copy plays the sound)"); }
}

// ------------------------------------------------------------ player 1's sound (any copy started on its own)
// Windows remembers each program's own volume (the Volume Mixer), and every copy of the game is the same program. A
// test build of split screen once turned the other copies down there, which Windows then kept for the game itself, so
// the game could start silent. Player 1's copy looks once: if Windows has the game at nothing or muted, it is turned
// back up (the game's own volume settings are left as they are). The game's volumes are logged on the ship.
static void DeviceName(IMMDevice* dev, wchar_t* out, int cap) {     // "Speakers (Realtek Audio)" and the like
    IPropertyStore* ps = nullptr; if (FAILED(dev->OpenPropertyStore(STGM_READ, &ps))) return;
    static const PROPERTYKEY kName = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };   // PKEY_Device_FriendlyName
    PROPVARIANT v; PropVariantInit(&v);
    if (SUCCEEDED(ps->GetValue(kName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) { wcsncpy(out, v.pwszVal, cap - 1); out[cap - 1] = 0; }
    PropVariantClear(&v); ps->Release();
}
static wchar_t s_devName[128] = L"?"; static float s_devVol = -1; static BOOL s_devMute;
static bool MixerVolume(float* level, BOOL* muted, bool restore) {
    HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED); bool ok = false;
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioSessionManager* sm = nullptr; ISimpleAudioVolume* v = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && (DeviceName(dev, s_devName, 128), true) &&
        SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager), CLSCTX_ALL, nullptr, (void**)&sm)) &&
        SUCCEEDED(sm->GetSimpleAudioVolume(nullptr, FALSE, &v)) && SUCCEEDED(v->GetMasterVolume(level)) && SUCCEEDED(v->GetMute(muted))) {
        ok = true;
        if (restore && (*muted || *level < 0.01f)) { v->SetMute(FALSE, nullptr); v->SetMasterVolume(1.0f, nullptr); }
    }
    if (v) v->Release(); if (sm) sm->Release(); if (dev) dev->Release(); if (en) en->Release();
    if (SUCCEEDED(ci)) CoUninitialize();
    return ok;
}
#ifdef DIAG
#include <endpointvolume.h>
struct IMeter : IUnknown { virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* peak) = 0; };       // IAudioMeterInformation
static const GUID kIidMeter = { 0xC02216F6, 0x8C67, 0x4B5B, { 0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64 } };
void AudioSessionsLog() {                // test builds: every program playing on the default device, with its level now
    HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioSessionManager2* sm = nullptr; IAudioSessionEnumerator* se = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) {
        IAudioEndpointVolume* ev = nullptr; float mv = -1; BOOL mm = FALSE;
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&ev))) { ev->GetMasterVolumeLevelScalar(&mv); ev->GetMute(&mm); ev->Release(); }
        wchar_t name[128] = L"?"; DeviceName(dev, name, 128); Log("audio: default device %ls, volume %d%%%s", name, (int)(mv * 100), mm ? " MUTED" : "");
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&sm)) && SUCCEEDED(sm->GetSessionEnumerator(&se))) {
            int n = 0; se->GetCount(&n);
            for (int i = 0; i < n; i++) { IAudioSessionControl* c = nullptr; if (FAILED(se->GetSession(i, &c))) continue;
                IAudioSessionControl2* c2 = nullptr; ISimpleAudioVolume* v = nullptr; IMeter* m = nullptr; DWORD pid = 0; AudioSessionState st = AudioSessionStateInactive; float lv = -1, pk = -1; BOOL mu = FALSE;
                c->GetState(&st);
                if (SUCCEEDED(c->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&c2))) { c2->GetProcessId(&pid); c2->Release(); }
                if (SUCCEEDED(c->QueryInterface(__uuidof(ISimpleAudioVolume), (void**)&v))) { v->GetMasterVolume(&lv); v->GetMute(&mu); v->Release(); }
                if (SUCCEEDED(c->QueryInterface(kIidMeter, (void**)&m))) { m->GetPeakValue(&pk); m->Release(); }
                Log("audio: session pid %lu%s state %d volume %d%%%s peak %.3f", pid, pid == GetCurrentProcessId() ? " (this copy)" : "", (int)st, (int)(lv * 100), mu ? " MUTED" : "", pk);
                c->Release(); }
        }
    }
    if (se) se->Release(); if (sm) sm->Release(); if (dev) dev->Release(); if (en) en->Release();
    if (SUCCEEDED(ci)) CoUninitialize();
}
#endif
void SoundEngineReport(int step);         // sound.cpp
void SoundChannels(bool restore, bool always);
void SoundCheck() {                      // main thread, player 1's copy
    if (SplitGuest()) return;
    static DWORD start = GetTickCount(); static bool mixer, game; static int engine, ship; static DWORD shipAt;
    if (engine < 2 && GetTickCount() - start > 7000u + 1000u * engine) { SoundEngineReport(engine); engine++; }
    if (ship == 1 || (ship == 2 && (LONG)(GetTickCount() - shipAt) >= 0)) { SoundEngineReport(ship - 1); ship++; shipAt = GetTickCount() + 1000; }   // again on the ship
    if (!mixer && GetTickCount() - start > 8000) {
        mixer = true; float lv = 1; BOOL mu = FALSE;
        if (MixerVolume(&lv, &mu, true)) {
            if (mu || lv < 0.01f) Log("Sound: Windows had this game %s in its Volume Mixer; turned back up", mu ? "muted" : "at zero");
            else Log("Sound: Windows Volume Mixer has this game at %d%%", (int)(lv * 100 + 0.5f));
            Log("Sound: playing on %ls", s_devName);
        } else Log("Sound: no sound device to check");
        SoundChannels(true, true);
    }
    if (!game && GameWorld() == 1) {
        game = true; char r[64] = "";
        if (GameLua("return string.format('effects %d, music %d, voices %d', profile.GetFXVolume() * 100, profile.GetMusicVolume() * 100, profile.GetVoiceVolume() * 100)", r, sizeof r))
            Log("Sound: the game's volumes are %s (of 100)", r);
        ship = 1;
    }
}

// ------------------------------------------------------------ menus and HUD fit inside each player's part of the screen
// The game shows its Flash menus "no border": at a wide part such as 3840x1080 they are scaled to the width and cut off
// at the top and bottom. In split screen they are shown whole ("show all"), centred, with the game world at the sides.
// The same on any screen wider than 16:9 (an ultrawide screen; wide.cpp moves the HUD's side elements to its edges).
typedef void(__fastcall* SetViewport_t)(void*, void*, const void*); static SetViewport_t o_SetViewport;
typedef void(__fastcall* SetScale_t)(void*, void*, int); static SetScale_t o_SetScale;
bool SplitFitMenus() { return SplitGuest() || s_viewOn; }
bool WideShape(int w, int h);
static struct Movie { void* m; int w, h; bool fitted; } s_mv[128]; static int s_nMv, s_nextMv;
static CRITICAL_SECTION s_mvLock;        // (the loading screen's movie is set up on the loading thread)
struct MvLock { MvLock() { EnterCriticalSection(&s_mvLock); } ~MvLock() { LeaveCriticalSection(&s_mvLock); } };
static Movie* FindMovie(void* m, bool add) {
    for (int i = 0; i < s_nMv; i++) if (s_mv[i].m == m) return &s_mv[i];
    if (!add) return nullptr;
    Movie* v = s_nMv < 128 ? &s_mv[s_nMv++] : &s_mv[s_nextMv++ % 128];   // (a movie that is gone leaves its place)
    v->m = m; v->w = v->h = 0; v->fitted = false; return v;
}
static bool FitWhole(const Movie* v) { return SplitFitMenus() || (v && WideShape(v->w, v->h)); }
static void FixScale(void* m) {
    int* mode = (int*)((uint8_t*)m + 0x80); Movie* v = FindMovie(m, true);
    if (FitWhole(v) && *mode == 3) { *mode = 1; v->fitted = true; }
    else if (!FitWhole(v) && v->fitted) { if (*mode == 1) *mode = 3; v->fitted = false; }
}
static void __fastcall Hook_SetViewport(void* m, void* edx, const void* vp) {
    const int* v = (const int*)vp;
#ifdef DIAG
    static int n; if (n++ < 40) Log("Flash viewport %p: buffer %dx%d at %d,%d size %dx%d, mode %d", m, v[0], v[1], v[2], v[3], v[4], v[5], *(int*)((uint8_t*)m + 0x80));
#endif
    { MvLock l; if (Movie* mv = FindMovie(m, true)) { mv->w = v[4]; mv->h = v[5]; } FixScale(m); }
    o_SetViewport(m, edx, vp);
}
static void __fastcall Hook_SetScale(void* m, void* edx, int mode) {
    bool whole;
    { MvLock l; Movie* v = FindMovie(m, false); whole = mode == 3 && FitWhole(v); if (v && !whole) v->fitted = false; }
    if (whole) { o_SetScale(m, edx, 1); MvLock l; FixScale(m); return; }
    o_SetScale(m, edx, mode);
}
static void HookMenus() {
    if (g_build != 9) return;
    InitializeCriticalSection(&s_mvLock);
    void** vt = (void**)(0xb97b24 + g_delta);                      // the Flash movie's table (September build)
    if (vt[20] != (void*)(0x921d30 + g_delta) || vt[22] != (void*)(0x91b6d0 + g_delta)) { Log("Split screen: menu fitting not found"); return; }
    o_SetViewport = (SetViewport_t)vt[20]; o_SetScale = (SetScale_t)vt[22];
    WritePtr(&vt[20], (void*)Hook_SetViewport); WritePtr(&vt[22], (void*)Hook_SetScale);
}

void InstallSplitView(HMODULE exe) {
    HookMenus();
    if (SplitGuest()) return;
    HookImport(exe, "binkw32.dll", "_BinkOpen@8", (void*)Hook_BinkOpen, (void**)&o_BinkOpen);
    HookImport(exe, "binkw32.dll", "_BinkClose@4", (void*)Hook_BinkClose, (void**)&o_BinkClose);
    if (g_build != 9) return;
    { uint8_t* p = (uint8_t*)(0x734da1 + g_delta); static const uint8_t was[] = { 0x8b, 0xb3, 0x10, 0x05, 0x00, 0x00 };
      uint8_t code[6] = { 0xe8, 0, 0, 0, 0, 0x90 }; *(int32_t*)(code + 1) = (int32_t)((uintptr_t)Stub_CameraUpdate - (uintptr_t)(p + 5));
      if (memcmp(p, was, 6) || !PokeBytes((uintptr_t)p, code, 6)) Log("Split screen: player 1's camera shape could not be fixed (code does not match)"); }
    // the five places the September build starts a full-screen video
    static const uintptr_t kCalls[] = { 0x40314f, 0x4031b4, 0x40321e, 0x5c637d, 0x84d25e }; int n = 0;
    for (uintptr_t c : kCalls) { uint8_t* p = (uint8_t*)(c + g_delta);
        if (p[0] != 0xe8 || (uintptr_t)(p + 5 + *(int32_t*)(p + 1)) != 0x5c58d0 + g_delta) continue;
        uint8_t code[5] = { 0xe8 }; *(int32_t*)(code + 1) = (int32_t)((uintptr_t)Hook_PlayFull - (uintptr_t)(p + 5)); if (PokeBytes((uintptr_t)p, code, 5)) n++; }
    if (n != 5) Log("Split screen: %d of the 5 full-screen video starts found", n);
}

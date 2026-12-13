// Split screen: what is on the screen.
// Player 1's copy covers the screen with a view window of its own, always on top but never taking the focus or the
// mouse, that shows every copy's picture in its part of the screen. Windows itself draws them there (DWM thumbnails),
// straight from each copy's window, so no picture is copied by the mod. The other copies' windows stay behind player
// 1's, the size of their part of the screen. Videos and cutscenes are shown full screen: the view shows player 1's
// picture alone, and the other copies are muted meanwhile.
#include "common.h"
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
        ThumbProps tp = {}; tp.flags = TNP_DEST | TNP_VISIBLE | TNP_OPACITY | TNP_CLIENTONLY; tp.opacity = 255; tp.clientOnly = TRUE; tp.visible = TRUE;
        if (mode && p == 1) {
            RECT whole = { 0, 0, w, h }, t = tiles[1];
            if (mode == 1) tp.dest = whole;                   // a video: it was squeezed into player 1's part; this undoes it
            else Fit(whole, t.right - t.left, t.bottom - t.top, &tp.dest);   // a cutscene: player 1's picture as large as it fits
        } else if (mode) tp.visible = FALSE;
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
    if (!s_viewOn || SplitGuest()) return false;
    HWND host = SplitGameWindow(); MONITORINFO mi = { sizeof mi }; if (!host || !GetMonitorInfoA(MonitorFromWindow(host, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    RECT t[5]; SplitTiles(s_players, s_layout, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, t);
    *w = t[1].right - t[1].left; *h = t[1].bottom - t[1].top; return *w > 0 && *h > 0;
}

// ------------------------------------------------------------ videos and cutscenes (player 1's copy)
static volatile LONG s_video;            // full-screen videos open
static bool FullScreenVideo(const char* name) {
    static const char* const kNames[] = { "Cutscene", "Story", "story_intro", "Final", "Mars_Intro", "Mars_Outro", "Credits", "Upsell" };
    for (const char* k : kNames) if (name && strstr(name, k)) return true;
    return false;
}
typedef void* (WINAPI* BinkOpen_t)(const char*, unsigned); typedef void (WINAPI* BinkClose_t)(void*);
static BinkOpen_t o_BinkOpen; static BinkClose_t o_BinkClose; static void* s_videos[8];
static void* WINAPI Hook_BinkOpen(const char* name, unsigned fl) {
    void* b = o_BinkOpen(name, fl);
    if (b && FullScreenVideo(name)) { for (auto& v : s_videos) if (!v) { v = b; InterlockedIncrement(&s_video); break; } Log("Video %s: full screen", name); }
    return b;
}
static void WINAPI Hook_BinkClose(void* b) {
    for (auto& v : s_videos) if (v && v == b) { v = nullptr; InterlockedDecrement(&s_video); }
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
    LONG want = s_video > 0 ? 1 : CutscenePlaying() && InMission() ? 2 : 0;
    LONG was = SplitNetMode();
    // (Player 1's picture keeps its size: drawing it again at the screen's size mid-mission broke the co-op game,
    // "game state authentication failure".)
    if (want != was) { SplitNetSetMode(want); Log(want == 1 ? "Split screen: video full screen" : want == 2 ? "Split screen: cutscene full screen" : "Split screen: back to the split"); }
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

// ------------------------------------------------------------ menus and HUD fit inside each player's part of the screen
// The game shows its Flash menus "no border": at a wide part such as 3840x1080 they are scaled to the width and cut off
// at the top and bottom. In split screen they are shown whole ("show all"), centred, with the game world at the sides.
static void* s_movies[64]; static int s_nMovies;
typedef void(__fastcall* SetViewport_t)(void*, void*, const void*); static SetViewport_t o_SetViewport;
typedef void(__fastcall* SetScale_t)(void*, void*, int); static SetScale_t o_SetScale;
static bool FitMenus() { return SplitGuest() || s_viewOn; }
static void FixScale(void* m) {
    int* mode = (int*)((uint8_t*)m + 0x80); int i = 0; while (i < s_nMovies && s_movies[i] != m) i++;
    if (FitMenus() && *mode == 3) { *mode = 1; if (i == s_nMovies && s_nMovies < 64) s_movies[s_nMovies++] = m; }
    else if (!FitMenus() && i < s_nMovies) { if (*mode == 1) *mode = 3; s_movies[i] = s_movies[--s_nMovies]; }
}
static void __fastcall Hook_SetViewport(void* m, void* edx, const void* vp) {
#ifdef DIAG
    static int n; const int* v = (const int*)vp; if (n++ < 40) Log("Flash viewport %p: buffer %dx%d at %d,%d size %dx%d, mode %d", m, v[0], v[1], v[2], v[3], v[4], v[5], *(int*)((uint8_t*)m + 0x80));
#endif
    FixScale(m); o_SetViewport(m, edx, vp);
}
static void __fastcall Hook_SetScale(void* m, void* edx, int mode) {
    if (mode == 3 && FitMenus()) { o_SetScale(m, edx, 1); FixScale(m); return; }
    int i = 0; while (i < s_nMovies && s_movies[i] != m) i++; if (i < s_nMovies) s_movies[i] = s_movies[--s_nMovies];
    o_SetScale(m, edx, mode);
}
static void HookMenus() {
    if (g_build != 9) return;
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
}

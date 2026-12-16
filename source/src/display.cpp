// Supersampling and borderless windowed mode. Both go through the game's own code: supersampling is the engine's
// -ssaa2x / -ssaa4x path, and a borderless window is the game's own windowed mode with its frame taken off.
#include "common.h"
#include <d3d9.h>

// Addresses are for the May 2015 build; VA() translates them.
//  0x623a0c  renderer set-up: picks the supersampling factor from the -ssaa2x / -ssaa4x launch options
//  0xd4709c  the renderer; +0xdc supersampling factor: 1, 2 (twice as wide) or 4 (twice as wide and twice as high)
//  0xd470d4  the display: +0xbc flags (4 = fullscreen), +8 the window, +0x1b9 "switch between fullscreen and window"
//            the window: +4 handle, +0x69c number of display modes, +0x6a0 the modes, +0x6a4 mode to apply (-1 none),
//            +0x6a8 mode in use, +0x6ac default mode
//  0x6aa570  the game's own switch between fullscreen and window (Alt+Enter, Fullscreen in the menu); it also stores
//            the choice for the next start
static const uint8_t kSsaaSite[29] = { 0x84,0xc0, 0x79,0x0c, 0xc7,0x87,0xdc,0,0,0,2,0,0,0, 0xeb,0x0d, 0xa9,0,1,0,0, 0x74,0x06, 0x89,0x8f,0xdc,0,0,0 };
static bool s_ssaaOk, s_on;
static int  s_cmdSsaa = 1;              // what the launch options asked for
static int  s_ssaaLive = 1;             // factor the game's buffers were last built with
static UINT s_maxW = 4096, s_maxH = 4096, s_bbW, s_bbH;
static volatile LONG s_wantBorderless = -1;

static uint8_t* Device() { return *(uint8_t**)VA(0xd470d4); }
static uint8_t* Window() { uint8_t* d = Device(); return d ? *(uint8_t**)(d + 8) : nullptr; }
static uint8_t* Renderer() { return s_ssaaOk ? *(uint8_t**)VA(0xd4709c) : nullptr; }
static HWND GameWindow() { uint8_t* w = Window(); return w ? *(HWND*)(w + 4) : nullptr; }
static bool Fullscreen() { uint8_t* d = Device(); return d && (*(uint32_t*)(d + 0xbc) & 4); }
#ifdef DIAG
static volatile LONG s_uwW, s_uwH;      // test builds: the game in a window of this size, at the mode of this size
void DisplayDiagUltrawide(int w, int h) { InterlockedExchange(&s_uwH, h); InterlockedExchange(&s_uwW, w); }
#define UW_OFF (!s_uwW)
#else
#define UW_OFF true
#endif
bool DisplayBorderless() { return s_on && cfg.borderless && Device() && !Fullscreen() && UW_OFF; }

// Largest factor up to `want` whose buffers the graphics card can hold at this size.
static int Fit(int want, UINT w, UINT h) {
    for (; want > 1; want = want == 4 ? 2 : 1) { UINT fh = want == 4 ? 2 : 1; if (!w || !h || (w * 2 <= s_maxW && h * fh <= s_maxH)) break; }
    return want;
}
static int Wanted() { return cfg.ssaa > 1 ? cfg.ssaa : s_cmdSsaa; }
int DisplaySsaaLive() { return s_ssaaLive; }

// Called by the renderer set-up in place of its own choice. eax = launch-option flags, edi = renderer.
extern "C" int __cdecl SsaaPick(uint32_t flags) {
    s_cmdSsaa = (flags & 0x80) ? 2 : (flags & 0x100) ? 4 : 1;
    s_ssaaLive = Fit(Wanted(), s_bbW, s_bbH);
    if (s_ssaaLive > 1) Log("Supersampling %dx", s_ssaaLive);
    return s_ssaaLive;
}
#define NAKED extern "C" __attribute__((naked)) void
NAKED Stub_Ssaa() { __asm__(
    "pushad\n push eax\n call _SsaaPick\n add esp, 4\n mov dword ptr [edi+0xdc], eax\n popad\n ret\n"); }

static bool MonitorRect(HWND h, RECT* r) {
    MONITORINFO mi = { sizeof mi }; HMONITOR m = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
    if (!m || !GetMonitorInfoA(m, &mi)) return false; *r = mi.rcMonitor; return true;
}
static const LONG kFrame = WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;

// ------------------------------------------------------------ the game's window calls
typedef LONG (WINAPI *SetWindowLongA_t)(HWND, int, LONG); static SetWindowLongA_t o_SetWindowLongA;
typedef BOOL (WINAPI *SetWindowPos_t)(HWND, HWND, int, int, int, int, UINT); static SetWindowPos_t o_SetWindowPos;
bool SplitGuestRect(RECT* r);
static LONG WINAPI Hook_SetWindowLongA(HWND h, int i, LONG v) {
    RECT gr; if (h && h == GameWindow() && SplitGuestRect(&gr)) { if (i == GWL_STYLE) v = WS_POPUP | (v & WS_VISIBLE); if (i == GWL_EXSTYLE) v |= WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW; }
    if (i == GWL_STYLE && h && h == GameWindow() && DisplayBorderless()) v = (v & ~kFrame) | WS_POPUP;
#ifdef BENCH
    if (i == GWL_STYLE && h == GameWindow()) Log("game SetWindowLong style %08lx (borderless %d)", (unsigned long)v, DisplayBorderless());
#endif
    return o_SetWindowLongA(h, i, v);
}
static BOOL WINAPI Hook_SetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT f) {
    RECT r; if (h && h == GameWindow() && SplitGuestRect(&r)) {     // another player's copy: its part of the screen, behind player 1's
        return o_SetWindowPos(h, HWND_BOTTOM, r.left, r.top, r.right - r.left, r.bottom - r.top, (f & ~(SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW)) | SWP_NOACTIVATE); }
    if (h && h == GameWindow() && DisplayBorderless() && MonitorRect(h, &r)) {
        x = r.left; y = r.top; cx = r.right - r.left; cy = r.bottom - r.top; f &= ~(SWP_NOMOVE | SWP_NOSIZE); }
#ifdef BENCH
    if (h == GameWindow()) Log("game SetWindowPos %d,%d %dx%d flags %x (borderless %d)", x, y, cx, cy, f, DisplayBorderless());
#endif
    return o_SetWindowPos(h, after, x, y, cx, cy, f);
}

// ------------------------------------------------------------ called by the Direct3D hooks
void DisplayDeviceCaps(UINT maxW, UINT maxH) { if (maxW) s_maxW = maxW; if (maxH) s_maxH = maxH; }
static bool s_vsyncLive;
// Refresh rate the game's own mode list gives this resolution (the game asks for "any" after a change made in a window).
static UINT ModeRefresh(UINT w, UINT h) {
    uint8_t* win = Window(); if (!win) return 0; int n = *(int*)(win + 0x69c); uint8_t* list = *(uint8_t**)(win + 0x6a0); UINT best = 0;
    for (int i = 0; list && i < n && i < 512; i++) { uint32_t* m = *(uint32_t**)(list + i * 28 + 0xc); if (m && m[0] == w && m[1] == h && m[2] > best && m[2] < 1000) best = m[2]; }
    return best;
}
static void StayWindowed(D3DPRESENT_PARAMETERS* p, HWND devWin, const char* when);
void DisplayBeforeReset(void* pp, HWND devWin) {
    auto* p = (D3DPRESENT_PARAMETERS*)pp; HWND h = p->hDeviceWindow ? p->hDeviceWindow : devWin; RECT r;
    StayWindowed(p, devWin, "the display stays");
#ifdef DIAG
    if (s_uwW) { p->Windowed = TRUE; p->FullScreen_RefreshRateInHz = 0; p->BackBufferWidth = s_uwW; p->BackBufferHeight = s_uwH;
        p->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE; if (uint8_t* d = Device()) *(uint32_t*)(d + 0xbc) &= ~4u;
        s_bbW = s_uwW; s_bbH = s_uwH;
        if (uint8_t* d = Device()) { Log("Test: ultrawide window %ldx%ld (the game's mode was %ux%u)", s_uwW, s_uwH, *(UINT*)(d + 0x108), *(UINT*)(d + 0x10c)); *(UINT*)(d + 0x108) = s_uwW; *(UINT*)(d + 0x10c) = s_uwH; }
        return; }
#endif
    { unsigned gw, gh; if (SplitWindowed(&gw, &gh)) { p->Windowed = TRUE; p->FullScreen_RefreshRateInHz = 0; p->BackBufferWidth = gw; p->BackBufferHeight = gh;
        p->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE; if (uint8_t* d = Device()) *(uint32_t*)(d + 0xbc) &= ~4u; } }
    if (s_on && p->Windowed && cfg.borderless && h && MonitorRect(h, &r)) {
        // Draw at the game's own resolution (its menus are laid out for it) and let the window scale it to the screen.
        uint8_t* g = Device(); UINT gw = g ? *(UINT*)(g + 0x108) : 0, gh = g ? *(UINT*)(g + 0x10c) : 0;
        bool ok = gw >= 320 && gh >= 200 && gw <= 16384 && gh <= 16384;
        p->BackBufferWidth = ok ? gw : r.right - r.left; p->BackBufferHeight = ok ? gh : r.bottom - r.top;
        unsigned sw, sh; if (SplitViewHostSize(&sw, &sh)) { p->BackBufferWidth = sw; p->BackBufferHeight = sh; }   // split screen: player 1's part
        uint8_t* d = Device(); s_vsyncLive = d && (*(uint32_t*)(d + 0xbc) & 1);       // the game's VSync setting, which it only uses in fullscreen
        p->PresentationInterval = s_vsyncLive ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
    }
    if (s_on && !p->Windowed && !p->FullScreen_RefreshRateInHz) if (UINT hz = ModeRefresh(p->BackBufferWidth, p->BackBufferHeight)) p->FullScreen_RefreshRateInHz = hz;
    UINT w = p->BackBufferWidth, hh = p->BackBufferHeight; RECT c;
    if ((!w || !hh) && h && GetClientRect(h, &c)) { w = c.right - c.left; hh = c.bottom - c.top; }
    s_bbW = w; s_bbH = hh;
    // The game lets go of its buffers before a reset and builds them again after it, at the size this sets.
    if (uint8_t* ren = Renderer()) { int f = Fit(Wanted(), w, hh); if (*(int*)(ren + 0xdc) != f) { *(int*)(ren + 0xdc) = f; Log(f > 1 ? "Supersampling %dx" : "Supersampling off", f); } s_ssaaLive = f; }
}

// The device is made in a window from the start when the window will be borderless anyway: the game would otherwise
// take the screen for itself first, and while one copy of the game has taken the screen no other copy can draw.
// The same when the game later asks for fullscreen (a save's own video setting, applied after it loads).
static void StayWindowed(D3DPRESENT_PARAMETERS* p, HWND devWin, const char* when) {
    HWND h = p->hDeviceWindow ? p->hDeviceWindow : devWin; RECT r;
    if (s_on && cfg.borderless && !p->Windowed && !SplitGuest() && h && MonitorRect(h, &r)) {
        p->Windowed = TRUE; p->FullScreen_RefreshRateInHz = 0;
        if (uint8_t* d = Device()) *(uint32_t*)(d + 0xbc) &= ~4u;
        Log("Borderless window: %s in a window, not fullscreen", when);
    }
}
void DisplayBeforeCreate(void* pp, HWND devWin) { StayWindowed((D3DPRESENT_PARAMETERS*)pp, devWin, "the device starts"); DisplayBeforeReset(pp, devWin); }

// ------------------------------------------------------------ requests from the menus, carried out on the game's thread
void DisplaySetBorderless(bool on) { InterlockedExchange(&s_wantBorderless, on ? 1 : 0); }
static volatile LONG s_wantRebuild;
void DisplayRequestRebuild() { InterlockedExchange(&s_wantRebuild, 1); }     // draw again at the size split screen wants
static int ModeIndex(uint8_t* w) {
    int n = *(int*)(w + 0x69c), i = *(int*)(w + 0x6a8); if (i < 0 || i >= n) i = *(int*)(w + 0x6ac);
    return i >= 0 && i < n ? i : -1;
}
// The game's own display mode that matches the screen the window is on (highest refresh rate), or -1.
static int ScreenMode(uint8_t* w) {
    HWND h = GameWindow(); RECT r; if (!h || !MonitorRect(h, &r)) return -1;
    int n = *(int*)(w + 0x69c), best = -1; uint8_t* list = *(uint8_t**)(w + 0x6a0); uint32_t hz = 0;
    for (int i = 0; list && i < n && i < 512; i++) { uint32_t* m = *(uint32_t**)(list + i * 28 + 0xc);
        if (m && (LONG)m[0] == r.right - r.left && (LONG)m[1] == r.bottom - r.top && m[2] >= hz) { best = i; hz = m[2]; } }
    return best;
}
// The game reads the mouse in window pixels and lays out its menus for its own resolution, so a borderless window
// runs at the resolution of the screen.
static bool AtScreenSize() {
    uint8_t* d = Device(); HWND h = GameWindow(); RECT r; if (!d || !h || !MonitorRect(h, &r)) return true;
    return *(LONG*)(d + 0x108) == r.right - r.left && *(LONG*)(d + 0x10c) == r.bottom - r.top;
}
static void Rebuild(uint8_t* w) {                // apply a display mode (again): the game resets the device
    if (*(int*)(w + 0x6a4) != -1) return;
    int i = DisplayBorderless() ? ScreenMode(w) : -1; if (i < 0) i = ModeIndex(w);
    if (i >= 0) *(int*)(w + 0x6a4) = i;
}
static void Switch() {                           // fullscreen <-> window, the game's own way
    uint8_t* d = Device(); if (!d || *(uint8_t*)(d + 0x1b9)) return;
    uintptr_t fn = VA(0x6aa570);
    __asm__ volatile("call %1" : "+c"(d) : "r"(fn) : "eax", "edx", "cc", "memory", "st", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7");
}
static void Restyle(bool borderless) {           // the window itself, before the game resets the device for it
    uint8_t* w = Window(); HWND h = GameWindow(); if (!w || !h || IsIconic(h)) return;
    LONG st = GetWindowLongA(h, GWL_STYLE);
    if (borderless) { RECT r; if (!MonitorRect(h, &r)) return;
        o_SetWindowLongA(h, GWL_STYLE, (st & ~kFrame) | WS_POPUP);
        o_SetWindowPos(h, HWND_NOTOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {                                     // a normal window the size of the chosen mode, centred
        int i = ModeIndex(w); if (i < 0) return; uint32_t* m = *(uint32_t**)(*(uint8_t**)(w + 0x6a0) + i * 28 + 0xc); if (!m) return;
        RECT a = { 0, 0, (LONG)m[0], (LONG)m[1] }; AdjustWindowRect(&a, 0xca0000, FALSE); RECT r; if (!MonitorRect(h, &r)) return;
        int cx = a.right - a.left, cy = a.bottom - a.top, x = r.left + ((r.right - r.left) - cx) / 2, y = r.top + ((r.bottom - r.top) - cy) / 2;
        o_SetWindowLongA(h, GWL_STYLE, (st & ~WS_POPUP) | 0xca0000);
        o_SetWindowPos(h, HWND_NOTOPMOST, x < r.left ? r.left : x, y < r.top ? r.top : y, cx, cy, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    }
}
void DisplayPump() {
    if (!s_on) return;
#ifdef BENCH
    if (GetAsyncKeyState(VK_F8) & 1) { HWND h = GameWindow(); RECT r = {}, c = {}, m = {}; GetWindowRect(h, &r); GetClientRect(h, &c); MonitorRect(h, &m);
        Log("window style %08lx rect %ld,%ld-%ld,%ld client %ldx%ld monitor %ldx%ld fullscreen %d borderless %d", GetWindowLongA(h, GWL_STYLE), r.left, r.top, r.right, r.bottom, c.right, c.bottom, m.right - m.left, m.bottom - m.top, Fullscreen(), DisplayBorderless()); }
#endif
    uint8_t* d = Device(); uint8_t* w = Window(); if (!d || !w || *(uint8_t*)(w + 0xa1)) return;
    LONG want = InterlockedExchange(&s_wantBorderless, -1);
    if (want >= 0) {
        bool on = want == 1, full = Fullscreen(), was = DisplayBorderless();
        if (on != (cfg.borderless != 0)) { cfg.borderless = on; SaveSettings(); }
        if (on) { if (full) Switch(); else { Restyle(true); Rebuild(w); } Log("Borderless window on"); }
        else if (was) { Restyle(false); Switch(); Log("Borderless window off: back to fullscreen"); }
    }
    if (s_wantRebuild && InterlockedExchange(&s_wantRebuild, 0)) { Rebuild(w); Log("Display rebuilt for split screen"); }
#ifdef DIAG
    static LONG uwDone; if (s_uwW && uwDone != s_uwW * 7 + s_uwH && *(int*)(w + 0x6a4) == -1 && !*(uint8_t*)(d + 0x1b9)) {
        int n = *(int*)(w + 0x69c), best = -1; uint8_t* list = *(uint8_t**)(w + 0x6a0);
        for (int i = 0; list && i < n && i < 512; i++) { uint32_t* m = *(uint32_t**)(list + i * 28 + 0xc); if (m && (LONG)m[0] == s_uwW && (LONG)m[1] == s_uwH) best = i; }
        Log("Test: ultrawide mode %ldx%ld is mode %d of the game's %d", s_uwW, s_uwH, best, n);
        uwDone = s_uwW * 7 + s_uwH;
        if (best >= 0) *(int*)(w + 0x6a4) = best; else Rebuild(w);
    }
    if (s_uwW) { *(UINT*)(d + 0x108) = s_uwW; *(UINT*)(d + 0x10c) = s_uwH; }    // the game's mode, as on an ultrawide screen (it puts the desktop's back)
    if (s_uwW) { HWND h = GameWindow(); RECT c, r; static DWORD last; DWORD t = GetTickCount();
        if (h && t - last > 1000 && GetClientRect(h, &c) && (c.right != s_uwW || c.bottom != s_uwH) && MonitorRect(h, &r)) { last = t;
            RECT a = { 0, 0, s_uwW, s_uwH }; AdjustWindowRect(&a, 0xca0000, FALSE); int cx = a.right - a.left, cy = a.bottom - a.top;
            if (IsZoomed(h)) ShowWindow(h, SW_RESTORE);
            o_SetWindowLongA(h, GWL_STYLE, (GetWindowLongA(h, GWL_STYLE) & ~(WS_POPUP | WS_MAXIMIZE)) | 0xca0000);
            o_SetWindowPos(h, HWND_NOTOPMOST, r.left + ((r.right - r.left) - cx) / 2, r.top + ((r.bottom - r.top) - cy) / 2, cx, cy, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
            RECT c2; GetClientRect(h, &c2); Log("Test: window sized for %ldx%ld: client %ldx%ld, style %08lx", s_uwW, s_uwH, c2.right, c2.bottom, GetWindowLongA(h, GWL_STYLE)); } }
#endif
    // keep a borderless window covering its screen (after the screen's resolution changes, for example)
    static DWORD last; static int tries; DWORD t = GetTickCount();
    if (DisplayBorderless() && t - last > 1000) { last = t; HWND h = GameWindow(); RECT r, wr;
        if (h && !IsIconic(h) && MonitorRect(h, &r) && GetWindowRect(h, &wr)) {
            bool off = (GetWindowLongA(h, GWL_STYLE) & WS_CAPTION) || memcmp(&r, &wr, sizeof r) || (!AtScreenSize() && ScreenMode(w) >= 0);
            if (!off) tries = 0; else if (*(int*)(w + 0x6a4) == -1 && !*(uint8_t*)(d + 0x1b9) && tries < 3) { tries++; Restyle(true); Rebuild(w); } } }
    // VSync switched in the menu while in a borderless window (the game itself only resets the device in fullscreen)
    if (DisplayBorderless() && ((*(uint32_t*)(d + 0xbc) & 1) != 0) != s_vsyncLive) Rebuild(w);
    // supersampling changed: rebuild the buffers through the game's own display-mode change
    if (Renderer() && Fit(Wanted(), s_bbW, s_bbH) != s_ssaaLive) Rebuild(w);
}

void InstallDisplay(HMODULE exe) {
    if (!g_build) return;
    if (memcmp((void*)VA(0x623a0c), kSsaaSite, sizeof kSsaaSite) == 0) {
        uint8_t b[29]; memset(b, 0x90, sizeof b); b[0] = 0xe8; *(int32_t*)(b + 1) = (int32_t)((uintptr_t)Stub_Ssaa - (VA(0x623a0c) + 5));
        b[5] = 0xeb; b[6] = 29 - 7;                 // jump over the rest of the old code
        s_ssaaOk = PokeBytes(VA(0x623a0c), b, sizeof b);
    }
    if (!s_ssaaOk) Log("Supersampling unavailable: the game's code is not what I expect");
    const uint8_t* t = (const uint8_t*)VA(0x6aa570);
    bool sw = t[0] == 0x55 && t[1] == 0x8b && t[2] == 0xec;
    bool hooks = HookImport(exe, "user32.dll", "SetWindowLongA", (void*)Hook_SetWindowLongA, (void**)&o_SetWindowLongA) &&
                 HookImport(exe, "user32.dll", "SetWindowPos", (void*)Hook_SetWindowPos, (void**)&o_SetWindowPos);
    s_on = sw && hooks;
    if (!s_on) Log("Borderless window unavailable");
}

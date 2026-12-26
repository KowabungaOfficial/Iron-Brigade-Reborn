// Split screen: one copy of the game per player.
// Iron Brigade draws one player's view and plays co-op only over the network, so each extra player runs in a copy of
// the game started by the first one ("player 1", the host). Each copy keeps its own save, reads only its own player's
// controller and joins player 1's game through a local link that stands in for Steam's lobbies and connections.
#include "common.h"
#include <string.h>
#include <stdlib.h>
#include <shlobj.h>

int g_player = 1;                        // 1 the copy you started, 2-4 a copy started for another player
static int s_w = 1280, s_h = 720;        // size of this copy's picture (the other players' copies)
static DWORD s_token;                    // which split-screen session (player 1's process id)
static HWND s_win;                       // the game's window in this copy
static WNDPROC s_gameProc;
static HANDLE s_job;                     // player 1: the other copies end with this one
static HANDLE s_proc[5];

// ------------------------------------------------------------ which player this copy is for
void SplitEarly() {
    const char* c = GetCommandLineA(); const char* p = c ? strstr(c, "-ibrplayer ") : nullptr;
    if (p) { int n = atoi(p + 11); if (n >= 2 && n <= 4) g_player = n; }
    if (const char* w = c ? strstr(c, "-width ") : nullptr) s_w = atoi(w + 7);
    if (const char* h = c ? strstr(c, "-height ") : nullptr) s_h = atoi(h + 8);
    if (s_w < 320 || s_w > 16384) s_w = 1280; if (s_h < 200 || s_h > 16384) s_h = 720;
    if (const char* t = c ? strstr(c, "-ibrsession ") : nullptr) s_token = strtoul(t + 12, nullptr, 10);
}
// The other players' copies always draw in a window of their own size: never fullscreen, which would take the screen.
bool SplitWindowed(unsigned* w, unsigned* h) { if (!SplitGuest()) return false; *w = s_w; *h = s_h; return true; }
bool SplitGuest() { return g_player > 1; }
// Settings in the other players' copies: player 1's, in a window, and lighter (several copies share the graphics card).
void SplitSettings() {
    if (!SplitGuest()) return;
    cfg.borderless = 0; if (cfg.ssaa > 2) cfg.ssaa = 2; cfg.shadowRes = 0;
}

// ------------------------------------------------------------ Steam
typedef bool (__cdecl* SteamInit_t)(); static SteamInit_t o_SteamInit;
static bool __cdecl Hook_SteamInit() { bool ok = o_SteamInit(); Log("Steam %s", ok ? "ready" : "not available"); return ok; }

// ------------------------------------------------------------ the other copies' windows never take the focus away
static LRESULT CALLBACK GuestProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {                 // the game pauses and lets go of its input when it loses the focus: it never does here
    case WM_ACTIVATEAPP: if (!w) return 0; break;
    case WM_ACTIVATE: if (LOWORD(w) == WA_INACTIVE) return 0; break;
    case WM_KILLFOCUS: return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return CallWindowProcA(s_gameProc, h, m, w, l);
}
typedef HWND (WINAPI* CreateWindowExA_t)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static CreateWindowExA_t o_CreateWindowExA;
// Their windows have no frame, are the size of their part of the screen and stay behind player 1's (the split view
// shows them); they never show in the taskbar.
bool SplitGuestRect(RECT* r) {
    if (!SplitGuest()) return false; MONITORINFO mi = { sizeof mi }; POINT o = { 0, 0 };
    if (GetMonitorInfoA(MonitorFromPoint(o, MONITOR_DEFAULTTOPRIMARY), &mi)) { o.x = mi.rcMonitor.left; o.y = mi.rcMonitor.top; }
    r->left = o.x; r->top = o.y; r->right = o.x + s_w; r->bottom = o.y + s_h; return true;
}
void SplitNetSetWindow(HWND h);
static HWND WINAPI Hook_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR title, DWORD st, int x, int y, int w, int h, HWND parent, HMENU menu, HINSTANCE inst, LPVOID param) {
    char t[64]; RECT gr;
    if (!parent && SplitGuestRect(&gr)) { ex |= WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW; st = WS_POPUP | (st & WS_VISIBLE); snprintf(t, sizeof t, "Iron Brigade - Player %d", g_player); title = t;
        x = gr.left; y = gr.top; w = gr.right - gr.left; h = gr.bottom - gr.top; }
    HWND r = o_CreateWindowExA(ex, cls, title, st, x, y, w, h, parent, menu, inst, param);
    if (r && !parent && !s_win) { s_win = r; SplitNetSetWindow(r);
        if (SplitGuest()) { s_gameProc = (WNDPROC)SetWindowLongA(r, GWL_WNDPROC, (LONG)GuestProc); SetWindowPos(r, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            Log("Player %d window: %dx%d, behind player 1's, kept active without the focus", g_player, w, h); } }
    return r;
}
HWND SplitGameWindow() { return s_win; }
typedef BOOL (WINAPI* ShowWindow_t)(HWND, int); static ShowWindow_t o_ShowWindow;
static BOOL WINAPI Hook_ShowWindow(HWND h, int cmd) {
    if (SplitGuest() && h == s_win) { if (cmd == SW_MINIMIZE || cmd == SW_SHOWMINIMIZED || cmd == SW_HIDE) return TRUE; cmd = SW_SHOWNOACTIVATE; }
    return o_ShowWindow(h, cmd);
}
// The game refuses to start when it finds its own window already open: the other copies look past player 1's.
typedef HWND (WINAPI* FindWindowA_t)(LPCSTR, LPCSTR); static FindWindowA_t o_FindWindowA;
static HWND WINAPI Hook_FindWindowA(LPCSTR cls, LPCSTR title) { if (SplitGuest()) { Log("Player %d's copy: started alongside player 1's", g_player); return nullptr; } return o_FindWindowA(cls, title); }
typedef BOOL (WINAPI* ClipCursor_t)(const RECT*); static ClipCursor_t o_ClipCursor;
static BOOL WINAPI Hook_ClipCursor(const RECT* r) { return SplitGuest() ? TRUE : o_ClipCursor(r); }
typedef HWND (WINAPI* SetCapture_t)(HWND); static SetCapture_t o_SetCapture;
static HWND WINAPI Hook_SetCapture(HWND h) { return SplitGuest() ? nullptr : o_SetCapture(h); }

void InstallSplitView(HMODULE exe); void SplitViewPump(); void SplitGuestPump(); bool SplitViewStart(int players, int layout);
bool SplitNetMadeOwnLobby(); int SplitNetPlayerCount(); void SplitNetSetPlayers(int n);

// ------------------------------------------------------------ the local link (splitnet.cpp)
bool SplitNetOpen(DWORD token, bool create); void SplitNetEnable(bool on); void SplitNetSetName(int player, const char* name);
uint64_t SplitNetHostLobby(); bool SplitNetInLobby(uint64_t lobby); void SplitNetAskToJoin(uint64_t lobby); void InstallSplitNet(HMODULE exe);
bool SplitHostLink() {                    // player 1: the link the other copies will join
    if (!SplitNetOpen(GetCurrentProcessId(), true)) return false;
    typedef void* (__cdecl* Acc)(); HMODULE st = GetModuleHandleA("steam_api.dll"); Acc fr = st ? (Acc)GetProcAddress(st, "SteamFriends") : nullptr;
    if (void* f = fr ? fr() : nullptr) { const char* nm = ((const char*(__attribute__((thiscall))*)(void*))(*(void***)f)[0])(f); SplitNetSetName(1, nm); }
    SplitNetEnable(true); if (s_win) SplitNetSetWindow(s_win); return true;
}

// ------------------------------------------------------------ player 1 starts the other copies
static bool TestSave() {
#ifdef DIAG
    char f[MAX_PATH]; snprintf(f, sizeof f, "%s\\ibtestsave.txt", ModDir()); return GetFileAttributesA(f) != INVALID_FILE_ATTRIBUTES;
#else
    return false;
#endif
}
static void SaveDir(int n, char* out, size_t cap) {       // what APPDATA is for that copy; the game adds \Doublefine\IronBrigade
    char app[MAX_PATH] = ""; if (FAILED(SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, app))) GetEnvironmentVariableA("APPDATA", app, sizeof app);
    if (n == 1) { if (TestSave()) snprintf(out, cap, "%s\\Doublefine\\IronBrigade Reborn\\Test", app); else strncpy(out, app, cap); return; }
    snprintf(out, cap, "%s\\Doublefine\\IronBrigade Reborn\\%sPlayer %d", app, TestSave() ? "Test " : "", n);
}
static void MakeDirs(const char* path) {
    char p[MAX_PATH]; strncpy(p, path, sizeof p - 1); p[sizeof p - 1] = 0;
    for (char* s = p + 3; *s; s++) if (*s == '\\') { *s = 0; CreateDirectoryA(p, nullptr); *s = '\\'; }
    CreateDirectoryA(p, nullptr);
}
// The game keeps each Steam user's progress in a folder named after the user's Steam ID. The first time a player's
// copy starts, that player's folder begins as a copy of player 1's, so nobody starts with nothing unlocked (and the
// game only lets players who finished the tutorial into co-op).
static uint64_t RealSteamId() {
    typedef void* (__cdecl* Acc)(); HMODULE st = GetModuleHandleA("steam_api.dll"); Acc u = st ? (Acc)GetProcAddress(st, "SteamUser") : nullptr;
    void* user = u ? u() : nullptr; if (!user) return 0; uint64_t id = 0;
    ((uint64_t*(__attribute__((thiscall))*)(void*, uint64_t*))(*(void***)user)[2])(user, &id); return id;
}
static uint64_t GuestSteamId(int n) { return 0x0110000100000000ULL + 0x49420000u + (uint64_t)n; }   // as splitnet.cpp gives them out
static void FirstSave(int n, const char* dir) {
    char app[MAX_PATH] = ""; SaveDir(1, app, sizeof app); uint64_t me = RealSteamId();
    char from[MAX_PATH], to[MAX_PATH]; snprintf(from, sizeof from, "%s\\Doublefine\\IronBrigade\\%lld", app, (long long)me);
    snprintf(to, sizeof to, "%s\\Doublefine\\IronBrigade\\%lld", dir, (long long)GuestSteamId(n));
    bool fresh = TestSave() || GetFileAttributesA(to) == INVALID_FILE_ATTRIBUTES;        // test saves: a fresh copy every time
    if (!me || !fresh) return;
    MakeDirs(to); char pat[MAX_PATH]; snprintf(pat, sizeof pat, "%s\\*", from); WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pat, &fd); int n2 = 0;
    if (h != INVALID_HANDLE_VALUE) { do { if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue; char a[MAX_PATH], b[MAX_PATH];
        snprintf(a, sizeof a, "%s\\%s", from, fd.cFileName); snprintf(b, sizeof b, "%s\\%s", to, fd.cFileName); if (CopyFileA(a, b, FALSE)) n2++; } while (FindNextFileA(h, &fd)); FindClose(h); }
    Log("Player %d's save started from player 1's (%d files)", n, n2);
}
// The environment for a copy: this one's, with APPDATA pointing at that player's own save folder.
static char* EnvFor(const char* appdata) {
    char* env = GetEnvironmentStringsA(); size_t n = 0; while (env[n] || env[n + 1]) n++; n += 2;
    size_t extra = strlen(appdata) + 16; char* out = (char*)malloc(n + extra); size_t k = 0;
    for (char* e = env; *e; e += strlen(e) + 1) if (_strnicmp(e, "APPDATA=", 8)) { size_t l = strlen(e) + 1; memcpy(out + k, e, l); k += l; }
    k += snprintf(out + k, extra, "APPDATA=%s", appdata) + 1; out[k] = 0;
    FreeEnvironmentStringsA(env); return out;
}
bool SplitStart(int n, int w, int h) {
    if (SplitGuest() || n < 2 || n > 4) return false;
    if (!SplitHostLink()) return false;
    if (s_proc[n]) { DWORD code; if (GetExitCodeProcess(s_proc[n], &code) && code == STILL_ACTIVE) return true; CloseHandle(s_proc[n]); s_proc[n] = nullptr; }
    if (!s_job) { s_job = CreateJobObjectA(nullptr, nullptr); JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {}; li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (s_job) SetInformationJobObject(s_job, JobObjectExtendedLimitInformation, &li, sizeof li); }
    char dir[MAX_PATH]; SaveDir(n, dir, sizeof dir); char game[MAX_PATH]; snprintf(game, sizeof game, "%s\\Doublefine\\IronBrigade", dir); MakeDirs(game); FirstSave(n, dir);
    char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, sizeof exe); char cmd[MAX_PATH * 2]; snprintf(cmd, sizeof cmd, "\"%s\" -window -width %d -height %d -ibrplayer %d -ibrsession %lu", exe, w, h, n, (unsigned long)GetCurrentProcessId());
    char* env = EnvFor(dir); STARTUPINFOA si = { sizeof si }; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_SHOWNOACTIVATE; PROCESS_INFORMATION pi = {};
    char cwd[MAX_PATH]; strncpy(cwd, exe, sizeof cwd); if (char* s = strrchr(cwd, '\\')) *s = 0;
    BOOL ok = CreateProcessA(exe, cmd, nullptr, nullptr, FALSE, CREATE_SUSPENDED, env, cwd, &si, &pi); free(env);
    if (!ok) { Log("Player %d's copy of the game could not start (error %lu)", n, GetLastError()); return false; }
    if (s_job) AssignProcessToJobObject(s_job, pi.hProcess);
    ResumeThread(pi.hThread); CloseHandle(pi.hThread); s_proc[n] = pi.hProcess;
    Log("Player %d's copy of the game started (%dx%d, save in %s)", n, w, h, dir); return true;
}
#ifdef DIAG
// test builds: another player's copy with no split-screen link (its own save, a window), to test online play on one PC
bool SplitSpawnLoose(int n, int w, int h, int rate) {
    if (SplitGuest() || n < 2 || n > 4) return false;
    if (!s_job) { s_job = CreateJobObjectA(nullptr, nullptr); JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {}; li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (s_job) SetInformationJobObject(s_job, JobObjectExtendedLimitInformation, &li, sizeof li); }
    char dir[MAX_PATH]; SaveDir(n, dir, sizeof dir); char game[MAX_PATH]; snprintf(game, sizeof game, "%s\\Doublefine\\IronBrigade", dir); MakeDirs(game); FirstSave(n, dir);
    char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, sizeof exe); char cmd[MAX_PATH * 2]; snprintf(cmd, sizeof cmd, "\"%s\" -window -width %d -height %d -ibrplayer %d -ibrrate %d", exe, w, h, n, rate >= 30 && rate <= 240 ? rate : cfg.frameRate);
    char* env = EnvFor(dir); STARTUPINFOA si = { sizeof si }; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_SHOWNOACTIVATE; PROCESS_INFORMATION pi = {};
    char cwd[MAX_PATH]; strncpy(cwd, exe, sizeof cwd); if (char* s = strrchr(cwd, '\\')) *s = 0;
    BOOL ok = CreateProcessA(exe, cmd, nullptr, nullptr, FALSE, CREATE_SUSPENDED, env, cwd, &si, &pi); free(env);
    if (!ok) { Log("Test copy %d could not start (error %lu)", n, GetLastError()); return false; }
    if (s_job) AssignProcessToJobObject(s_job, pi.hProcess);
    ResumeThread(pi.hThread); CloseHandle(pi.hThread); s_proc[n] = pi.hProcess; Log("Test copy %d started without a split link", n); return true;
}
#endif
void SplitTiles(int players, int layout, int w, int h, RECT* t);
// Start split screen for this many players: the link, the other copies (each the size of its part of the screen), the
// view that shows them all, and player 1's own picture at the size of its part.
bool SplitBegin(int players, int layout) {
    if (SplitGuest() || players < 2 || players > 4 || !s_win) return false;
    if (!SplitHostLink()) return false;
    SplitNetSetPlayers(players);
    MONITORINFO mi = { sizeof mi }; if (!GetMonitorInfoA(MonitorFromWindow(s_win, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    RECT t[5]; SplitTiles(players, layout, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, t);
    for (int n = 2; n <= players; n++) SplitStart(n, t[n].right - t[n].left, t[n].bottom - t[n].top);
    SplitViewStart(players, layout); DisplayRequestRebuild();
    Log("Split screen started for %d players", players); return true;
}
bool SplitCopyRunning(int n) { DWORD c; return n >= 2 && n <= 4 && s_proc[n] && GetExitCodeProcess(s_proc[n], &c) && c == STILL_ACTIVE; }
void SplitStop() { for (int n = 2; n <= 4; n++) if (s_proc[n]) { TerminateProcess(s_proc[n], 0); CloseHandle(s_proc[n]); s_proc[n] = nullptr; Log("Player %d's copy closed", n); } }

// ------------------------------------------------------------ where the game is (September build)
// 0 no world (the title screen, or loading), 1 the ship, 2 a mission. The same test as the game's own
// session.IsInLobbyWorld and IsInGameWorld, which crash when they are asked at the title screen.
int GameWorld() {
    if (g_build != 9) return -1;
    uint8_t* s = *(uint8_t**)(0xd6214c + g_delta); if (!s) return 0;
    uint8_t* d = *(uint8_t**)(s + 0x18); uint32_t pick = 0; int mode = *(int*)(s + 0x4c);
    if ((mode == 3 || mode == 1) && d) { unsigned n = *(uint32_t*)(d + 0x20) >> 6, c = 0; uint32_t* a = *(uint32_t**)(d + 0x28);
        for (unsigned i = 0; i < n && a; i++) if (a[i]) c++; if (c > 1 && a) pick = a[0]; }
    if (!pick && d) { int c = *(int*)(d + 0x38); unsigned n = *(uint32_t*)(d + 0x20) >> 6; uint32_t* a = *(uint32_t**)(d + 0x28);
        for (; c >= 0 && a; c--) { if ((unsigned)c >= n || !a[c]) continue; uint8_t* x = *(uint8_t**)(a[c] + 4); if (x && *(int*)(x + 0x34) >= 5) { pick = a[c]; break; } } }
    if (!pick) return 0;
    void* w = *(void**)(pick + 0x18); if (!w) return 0;
    uint8_t* t = ((uint8_t*(__attribute__((thiscall))*)(void*))(*(void***)w)[1])(w);
    auto is = [&](uintptr_t cls) { uint8_t* k = *(uint8_t**)(cls + g_delta); uint8_t* x = t; if (!k || !x) return false; while (x && x[0xa] > k[0xa]) x = *(uint8_t**)x; return x == k; };
    return is(0xd63094) ? 1 : is(0xd6266c) ? 2 : 0;
}

// ------------------------------------------------------------ the game's Lua (September build)
// Runs Lua text in the game's script state, on the game's thread. Results (or the error) go to out, joined by tabs.
bool GameLua(const char* code, char* out, size_t cap) {
    if (out && cap) *out = 0; if (g_build != 9) return false;
    uint8_t* sys = *(uint8_t**)(0xd6215c + g_delta); void* L = sys ? *(void**)(sys + 0x18) : nullptr; if (!L) return false;   // the script system's state
    auto gettop = (int(__cdecl*)(void*))(0x8f8aa0 + g_delta); auto settop = (void(__cdecl*)(void*, int))(0x8f8ab0 + g_delta);
    auto load = (int(__cdecl*)(void*, const char*, size_t, const char*))(0x8fa510 + g_delta);
    auto pcall = (int(__cdecl*)(void*, int, int, int))(0x8f97c0 + g_delta);
    auto tostr = (const char*(__cdecl*)(void*, int, size_t*))(0x8f8e70 + g_delta);
    int top = gettop(L), r = load(L, code, strlen(code), "=mod");
    if (!r) r = pcall(L, 0, -1, 0);
    size_t k = 0;
    for (int i = r ? gettop(L) : top + 1; i <= gettop(L) && out && k + 2 < cap; i++) {
        const char* t = tostr(L, i, nullptr); k += snprintf(out + k, cap - k, "%s%s", k ? "\t" : "", t ? t : "(not text)"); if (k >= cap) k = cap - 1; }
    settop(L, top); return r == 0;
}

#ifdef DIAG
// Test builds: with ibtestsave.txt next to the game, player 1 plays from a test save, never the real one.
typedef int (__cdecl* dupenv_t)(char**, size_t*, const char*); static dupenv_t o_dupenv;
static int __cdecl Hook_dupenv(char** buf, size_t* len, const char* name) {
    if (!SplitGuest() && name && !_stricmp(name, "APPDATA")) {
        static char dir[MAX_PATH]; static int on = -1;
        if (on < 0) { char f[MAX_PATH]; snprintf(f, sizeof f, "%s\\ibtestsave.txt", ModDir()); on = GetFileAttributesA(f) != INVALID_FILE_ATTRIBUTES;
            if (on) { char app[MAX_PATH] = ""; SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, app); snprintf(dir, sizeof dir, "%s\\Doublefine\\IronBrigade Reborn\\Test", app);
                char g[MAX_PATH]; snprintf(g, sizeof g, "%s\\Doublefine\\IronBrigade", dir); MakeDirs(g); Log("Test save in %s", dir); } }
        if (on) { auto m = (void*(__cdecl*)(size_t))GetProcAddress(GetModuleHandleA("msvcr90.dll"), "malloc"); size_t n = strlen(dir) + 1;
            char* b = m ? (char*)m(n) : nullptr; if (b) { memcpy(b, dir, n); *buf = b; if (len) *len = n; return 0; } }
    }
    return o_dupenv(buf, len, name);
}
#endif

// ------------------------------------------------------------ keys for a copy without the focus (its menus read window messages)
static int s_keyUp; static DWORD s_keyUpAt;
static int Dik(int vk) {               // DirectInput key code (the scan code; the arrows and the like are extended)
    switch (vk) { case VK_UP: return 0xc8; case VK_DOWN: return 0xd0; case VK_LEFT: return 0xcb; case VK_RIGHT: return 0xcd; case VK_HOME: return 0xc7; case VK_END: return 0xcf;
    case VK_PRIOR: return 0xc9; case VK_NEXT: return 0xd1; case VK_INSERT: return 0xd2; case VK_DELETE: return 0xd3; case VK_RCONTROL: return 0x9d; }
    return MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
}
void SplitKey(int vk) {
    if (!s_win) return; UINT sc = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
    PostMessageA(s_win, WM_KEYDOWN, vk, 1 | (sc << 16)); InputInjectKey(Dik(vk), true); s_keyUp = vk; s_keyUpAt = GetTickCount() + 150;
}

// ------------------------------------------------------------ main thread, once per loop
void SoundCheck();
void SplitPump() {
    SplitInputPump(); UpdatePump();
    SplitViewPump();
    SoundCheck();
    if (s_keyUp && (LONG)(GetTickCount() - s_keyUpAt) >= 0 && s_win) { UINT sc = MapVirtualKeyA(s_keyUp, MAPVK_VK_TO_VSC); PostMessageA(s_win, WM_KEYUP, s_keyUp, 1 | (sc << 16) | 0xC0000000u); InputInjectKey(Dik(s_keyUp), false); s_keyUp = 0; }
    if (!SplitGuest() || !s_win) return;
    SplitGuestPump();
    {   // get past the title screen, then join player 1's game as soon as it has one
        static DWORD next; DWORD t = GetTickCount(); uint64_t lobby = SplitNetHostLobby();
        if ((LONG)(t - next) >= 0 && !(lobby && SplitNetInLobby(lobby))) {
            if (!SplitNetMadeOwnLobby()) { next = t + 3000; SplitIn* in = SplitNetInput(g_player);        // the main menu makes a lobby of its own: not there yet
                if (in && in->kind == 1) SplitKey(VK_RETURN); else PadTap(0x1000, 150); }
            else if (lobby) { next = t + 10000; SplitNetAskToJoin(lobby); }
        }
    }
    static bool woke = false;            // a copy started in the background never hears that it is active: tell it once
    if (!woke) { woke = true; CallWindowProcA(s_gameProc, s_win, WM_ACTIVATEAPP, TRUE, 0); CallWindowProcA(s_gameProc, s_win, WM_ACTIVATE, WA_ACTIVE, 0); Log("Player %d's copy running", g_player); }
}

void InstallSplit(HMODULE exe) {
    bool ok = HookImport(exe, "steam_api.dll", "SteamAPI_Init", (void*)Hook_SteamInit, (void**)&o_SteamInit);
    ok &= HookImport(exe, "user32.dll", "CreateWindowExA", (void*)Hook_CreateWindowExA, (void**)&o_CreateWindowExA);
    ok &= HookImport(exe, "user32.dll", "FindWindowA", (void*)Hook_FindWindowA, (void**)&o_FindWindowA);
    ok &= HookImport(exe, "user32.dll", "ClipCursor", (void*)Hook_ClipCursor, (void**)&o_ClipCursor);
    ok &= HookImport(exe, "user32.dll", "SetCapture", (void*)Hook_SetCapture, (void**)&o_SetCapture);
    ok &= HookImport(exe, "user32.dll", "ShowWindow", (void*)Hook_ShowWindow, (void**)&o_ShowWindow);
    InstallSplitView(exe);
#ifdef DIAG
    HookImport(exe, "msvcr90.dll", "_dupenv_s", (void*)Hook_dupenv, (void**)&o_dupenv);
#endif
    if (!ok) Log("Split screen: some of the game's calls could not be hooked");
    InstallSplitNet(exe); { extern void InstallOnline(); InstallOnline(); }
    if (SplitGuest()) { Log("This copy is player %d's", g_player); if (s_token && SplitNetOpen(s_token, false)) SplitNetEnable(true);
        SplitIn* in = SplitNetInput(g_player); bool kbm = in && in->kind == 1; PadKeepConnected(!kbm);
        Log("Player %d plays with %s", g_player, kbm ? "the keyboard and mouse" : "a controller"); }
}

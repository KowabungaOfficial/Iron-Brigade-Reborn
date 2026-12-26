// Split screen: who plays with what, and the screen where players join.
// Player 1's copy has the focus, so it alone reads this PC's keyboard, mouse and controllers. When split screen starts,
// every player has picked a device on the join screen (A on a controller, Enter on the keyboard); from then on player 1's
// copy hands each player's device to that player's copy through the shared memory, and keeps only its own.
// Starting: the copies meet through the local link (splitnet.cpp), and player 1's game has to make its lobby there, so it
// goes back to the title screen, the link is switched on, and the game is started again; then the other copies start and
// join. Ending does the same the other way round.
#include "common.h"
#include "imgui.h"
#include <string.h>
#include <stdio.h>
#include <float.h>

bool SplitBegin(int players, int layout); void SplitStop(); bool SplitHostLink(); bool SplitNetOpen(DWORD token, bool create);
void SplitNetEnable(bool on); bool SplitNetOn(); uint64_t SplitNetHostLobby(); HWND SplitNetWindow(int p); bool SplitCopyRunning(int n);
void SplitViewStop(); void SplitTiles(int players, int layout, int w, int h, RECT* t); bool GameLua(const char* code, char* out, size_t cap);
void SplitKey(int vk); HWND SplitGameWindow(); void SplitNetSetPlayers(int n);

struct Seat { int kind, pad, icons; char name[80]; };             // kind: 1 keyboard and mouse, 2 a controller
static Seat s_seat[5]; static int s_nSeats;                       // in the order they joined: seat 1 is player 1
static volatile LONG s_route;                                    // split screen is on: each device goes to its player's copy
static volatile LONG s_join;                                     // the join screen: 0 closed, 1 joining, 2 split screen is on
static int s_players;                                            // players in the running split screen
static char s_note[160];                                         // a line for the join screen (why it cannot start, say)

// ------------------------------------------------------------ controllers, as pad.cpp's thread sees them
struct Seen { int id, icons; char name[80]; WORD b, all, was; bool live; };     // all: with the left stick as a D-pad; was: as PadsPressed last saw it
static Seen s_seen[16]; static CRITICAL_SECTION s_cs; static volatile LONG s_csOk;
static void Lock() { if (InterlockedCompareExchange(&s_csOk, 1, 0) == 0) { InitializeCriticalSection(&s_cs); InterlockedExchange(&s_csOk, 2); } while (s_csOk != 2) Sleep(0); EnterCriticalSection(&s_cs); }
static void Unlock() { LeaveCriticalSection(&s_cs); }
void SplitPadSeen(int id, int icons, const char* name, const void* xp) {
    Lock(); int k = -1; for (int i = 0; i < 16; i++) if (s_seen[i].live && s_seen[i].id == id) k = i;
    if (k < 0) for (int i = 0; i < 16; i++) if (!s_seen[i].live) { k = i; memset(&s_seen[i], 0, sizeof s_seen[i]); s_seen[i].id = id; s_seen[i].live = true; break; }
    if (k >= 0) { s_seen[k].icons = icons; strncpy(s_seen[k].name, name ? name : "Controller", 79); const SplitPadIn* x = (const SplitPadIn*)xp; s_seen[k].b = x->b;
        s_seen[k].all = x->b | (x->ly > 18000 ? 1 : 0) | (x->ly < -18000 ? 2 : 0) | (x->lx < -18000 ? 4 : 0) | (x->lx > 18000 ? 8 : 0); }
    Unlock();
}
WORD PadsPressed() { WORD d = 0; Lock(); for (auto& s : s_seen) if (s.live) { d |= s.all & ~s.was; s.was = s.all; } Unlock(); return d; }     // buttons pressed on any controller since the last call
// A controller that runs out of battery or is unplugged leaves its player's seat open (nothing pressed any more). The next
// one that is plugged in gets the seat, the same kind of controller first, or any spare one that is picked up (SplitPadBack).
void SplitPadGone(int id) {
    Lock(); for (auto& s : s_seen) if (s.live && s.id == id) s.live = false; Unlock(); if (!s_route) return;
    for (int p = 1; p <= s_nSeats; p++) if (s_seat[p].kind == 2 && s_seat[p].pad == id) {
        s_seat[p].pad = 0; if (p > 1) { SplitPadIn none = {}; SplitPadOut(p, s_seat[p].icons, &none); } Log("Split screen: player %d's controller is gone (%s)", p, s_seat[p].name); }
}
void SplitPadBack(int id, int icons, const char* name) {
    if (!s_route) return; int to = 0; for (int p = s_nSeats; p >= 1; p--) if (s_seat[p].kind == 2 && !s_seat[p].pad && (!to || strcmp(s_seat[to].name, name) || !strcmp(s_seat[p].name, name))) to = p; if (!to) return;
    Seat& s = s_seat[to]; strncpy(s.name, name, sizeof s.name - 1); s.name[sizeof s.name - 1] = 0; s.icons = icons; s.pad = id; Log("Split screen: player %d goes on with %s", to, name);
}
int SplitPadOwner(int id) {
    if (!s_route) return -1;
    for (int p = 1; p <= s_nSeats; p++) if (s_seat[p].kind == 2 && s_seat[p].pad == id) return p;
    return 0;
}
void SplitPadOut(int p, int icons, const void* xp) {
    SplitIn* in = SplitNetInput(p); if (!in) return;
    memcpy((void*)&in->pad, xp, sizeof in->pad); in->icons = icons; InterlockedIncrement(&in->seq);
}
bool SplitRumbleFor(int p, WORD* low, WORD* high) {
    SplitIn* in = SplitNetInput(p); if (!in) return false; LONG r = in->rumble; *low = (WORD)(r >> 16); *high = (WORD)r; return true;
}
int SplitKbmOwner() {
    if (!s_route) return -1;
    for (int p = 1; p <= s_nSeats; p++) if (s_seat[p].kind == 1) return p;
    return 0;
}
bool SplitRunning() { return s_route != 0; }
bool SplitJoinOpen() { return s_join != 0; }

// ------------------------------------------------------------ player 1's keyboard and mouse, played by another player
static void PassKeyboardAndMouse() {
    int o = SplitKbmOwner(); if (o < 2) return; SplitIn* in = SplitNetInput(o); if (!in) return;
    uint8_t k[256]; if (InputReadReal(false, k, sizeof k)) memcpy(in->keys, k, sizeof k);
    DWORD ms = InputMouseSize(); uint8_t m[20] = {};
    if (ms >= 16 && ms <= 20 && InputReadReal(true, m, ms)) {
        const LONG* v = (const LONG*)m; InterlockedExchangeAdd(&in->mx, v[0]); InterlockedExchangeAdd(&in->my, v[1]); InterlockedExchangeAdd(&in->mz, v[2]);
        memcpy(in->mb, m + 12, ms - 12);
    }
    InputDrainReal(); InterlockedIncrement(&in->seq);
}
static bool KeyMsg(UINT m) { return m == WM_KEYDOWN || m == WM_KEYUP || m == WM_SYSKEYDOWN || m == WM_SYSKEYUP || m == WM_CHAR || m == WM_SYSCHAR || m == WM_DEADCHAR; }
static int s_keyq[16]; static int s_keyqn;                       // join screen keys, for the main thread
bool SplitInputMessage(HWND h, UINT m, WPARAM w, LPARAM l) {
    bool key = KeyMsg(m), mouse = m >= WM_MOUSEFIRST && m <= WM_MOUSELAST;
    if (s_join) {                        // the join screen has the keyboard; releases still reach the game so nothing sticks
        if (m == WM_KEYDOWN && !(l & 0x40000000)) { Lock(); if (s_keyqn < 16) s_keyq[s_keyqn++] = (int)w; Unlock(); }
        if (m == WM_KEYUP || m == WM_SYSKEYUP || m == WM_LBUTTONUP || m == WM_RBUTTONUP || m == WM_MBUTTONUP) return false;
        return key || mouse;
    }
    int o = SplitKbmOwner(); if (o < 2 || !(key || mouse)) return false;
    if (m == WM_SYSKEYDOWN && w == VK_F4) return false;              // Alt+F4 still closes the game, not the other copy
    HWND g = SplitNetWindow(o); if (!g) return true;
    if (key) { PostMessageA(g, m, w, l); return true; }
    // the mouse: where it is in that player's part of the screen, which is where that copy's window would be
    POINT pt = { (short)LOWORD(l), (short)HIWORD(l) }; if (m != WM_MOUSEWHEEL && m != WM_MOUSEHWHEEL) ClientToScreen(h, &pt);
    MONITORINFO mi = { sizeof mi }; GetMonitorInfoA(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    RECT t[5]; SplitTiles(s_players, cfg.splitLayout, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, t);
    int x = pt.x - mi.rcMonitor.left - t[o].left, y = pt.y - mi.rcMonitor.top - t[o].top;
    if (m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) { POINT c = { x, y }; ClientToScreen(g, &c); x = c.x; y = c.y; }
    PostMessageA(g, m, w, MAKELPARAM((WORD)(short)x, (WORD)(short)y)); return true;
}

// ------------------------------------------------------------ the join screen (main thread)
static WORD s_lastB[8]; static int s_lastId[8];
static int SeatOfPad(int id) { for (int p = 1; p <= s_nSeats; p++) if (s_seat[p].kind == 2 && s_seat[p].pad == id) return p; return 0; }
static int SeatOfKeyboard() { for (int p = 1; p <= s_nSeats; p++) if (s_seat[p].kind == 1) return p; return 0; }
static void Sit(int kind, int pad, int icons, const char* name) {
    if (s_nSeats >= 4) { snprintf(s_note, sizeof s_note, "Four players is the most"); return; }
    Seat& s = s_seat[++s_nSeats]; s.kind = kind; s.pad = pad; s.icons = icons; strncpy(s.name, name, sizeof s.name - 1); s.name[sizeof s.name - 1] = 0;
    s_note[0] = 0; Log("Split screen: player %d joins with %s", s_nSeats, kind == 1 ? "the keyboard and mouse" : name);
}
static void Stand(int p) {
    if (p < 1 || p > s_nSeats) return; Log("Split screen: player %d leaves", p);
    for (int i = p; i < s_nSeats; i++) s_seat[i] = s_seat[i + 1]; memset(&s_seat[s_nSeats], 0, sizeof s_seat[0]); s_nSeats--; s_note[0] = 0;
}
static void SnapPads() {                 // buttons already held when the screen opens do nothing
    Lock(); for (int i = 0; i < 8; i++) { s_lastId[i] = s_seen[i].live ? s_seen[i].id : -1; s_lastB[i] = s_seen[i].b; } s_keyqn = 0; Unlock();
}
int GameWorld();
static bool InShip() { return GameWorld() == 1; }

enum { kIdle, kLeaving, kAtTitle, kStarting, kRunning, kEndLeaving, kEndTitle };
static int s_state = kIdle; static DWORD s_since, s_next;
static void Begin();
static void End();
void SplitMenuPressed() {                // the game's own menu: "Split screen" (or "End split screen")
    if (SplitGuest() || s_join) return;
    if (s_state != kIdle && s_state != kRunning) return;           // already on its way
    s_note[0] = 0; SnapPads(); InterlockedExchange(&s_join, s_route ? 2 : 1);
    Log(s_route ? "Split screen menu: ending" : "Split screen menu: players join");
}
static void Close() { InterlockedExchange(&s_join, 0); if (!s_route) { s_nSeats = 0; memset(s_seat, 0, sizeof s_seat); } }
static void JoinInput() {
    int keys[16], nk; Lock(); nk = s_keyqn; memcpy(keys, s_keyq, sizeof keys); s_keyqn = 0;
    Seen seen[8]; memcpy(seen, s_seen, sizeof seen); Unlock();
    bool start = false, back = false, layout = false;
    for (int i = 0; i < nk; i++) {
        int k = keys[i], me = SeatOfKeyboard();
        if (s_join == 2) { if (k == VK_SPACE) start = true; else if (k == VK_ESCAPE || k == VK_BACK) back = true; continue; }
        if (k == VK_RETURN) { if (!me) Sit(1, 0, kPadXbox, "Keyboard and mouse"); }
        else if (k == VK_ESCAPE || k == VK_BACK) { if (me) Stand(me); else back = true; }
        else if (k == VK_SPACE) { if (me) start = true; }
        else if (k == VK_TAB) layout = true;
    }
    for (int i = 0; i < 8; i++) {
        if (!seen[i].live) continue;
        WORD was = s_lastId[i] == seen[i].id ? s_lastB[i] : seen[i].b; WORD down = seen[i].b & ~was; s_lastId[i] = seen[i].id; s_lastB[i] = seen[i].b;
        int me = SeatOfPad(seen[i].id);
        if (s_join == 2) { if (down & 0x10) start = true; if (down & 0x2000) back = true; continue; }
        if (down & 0x1000) { if (!me) Sit(2, seen[i].id, seen[i].icons, seen[i].name); }
        if (down & 0x2000) { if (me) Stand(me); else back = true; }
        if (down & 0x10) { if (me) start = true; }
        if (down & (0x8000 | 0x20)) layout = true;
    }
    if (layout) { cfg.splitLayout = !cfg.splitLayout; SaveSettings(); }
    if (back) { Close(); return; }                                   // B or Esc from someone who has not joined: away
    if (!start) return;
    if (s_join == 2) { Close(); End(); return; }
    if (s_nSeats < 2) { snprintf(s_note, sizeof s_note, "Split screen needs at least two players"); return; }
    if (!InShip() && !SplitNetOn()) {
        // the title screen's main menu over the first mission: a save that has not finished the tutorial, and the game
        // lets nobody into co-op before that
        char r[8] = ""; bool title = GameLua("if setup.ShowIntroCutscene() then return 'y' end return 'n'", r, sizeof r) && r[0] == 'y';
        snprintf(s_note, sizeof s_note, title ? "Split screen needs player 1's save to be past the tutorial: play it through first"
                                              : "Split screen starts on the ship (after the tutorial): go back to the ship first");
        return; }
    InterlockedExchange(&s_join, 0); Begin();
}

// ------------------------------------------------------------ starting and ending
static void LeaveToTitle() {             // the game's own "Exit to title screen", answered yes
    char r[8]; GameLua("hud.ShowMainMenu(false)", r, sizeof r);
    if (g_build == 9) ((void(__cdecl*)(int))(0x468590 + g_delta))(1);
}
static void Begin() {
    s_players = s_nSeats; SplitNetOpen(GetCurrentProcessId(), true);
    for (int p = 1; p <= 4; p++) if (SplitIn* in = SplitNetInput(p)) { memset(in, 0, sizeof *in); if (p <= s_nSeats) { in->kind = s_seat[p].kind; in->icons = s_seat[p].icons; } }
    s_since = GetTickCount(); s_next = 0;
    if (SplitNetOn() && InShip()) { s_state = kStarting; Log("Split screen: starting for %d players", s_players); return; }
    Log("Split screen: starting for %d players (back to the title screen to move the game onto the link)", s_players);
    LeaveToTitle(); s_state = kLeaving;
}
static void StopView() {
    if (!s_route) return;
    InterlockedExchange(&s_route, 0); SplitViewStop(); SplitNetSetPlayers(1); DisplayRequestRebuild();
}
static void End() {
    Log("Split screen: ending"); SplitStop(); StopView(); s_nSeats = 0; memset(s_seat, 0, sizeof s_seat);
    s_since = GetTickCount(); s_next = 0;
    if (!SplitNetOn()) { s_state = kIdle; return; }
    LeaveToTitle(); s_state = kEndLeaving;
}
// At the title screen: nothing loaded, no ship and no mission (checked twice, a second apart, so a load in between
// does not count).
static bool AtTitle() {
    static DWORD since; DWORD t = GetTickCount(); if (GameWorld() != 0) { since = 0; return false; }
    if (!since) since = t; return t - since > 1500;
}
static void Steps() {
    DWORD t = GetTickCount(); if ((LONG)(t - s_next) < 0) return; s_next = t + 250;
    switch (s_state) {
    case kLeaving: case kEndLeaving:
        if (AtTitle()) {
            if (s_state == kLeaving) { SplitHostLink(); s_state = kAtTitle; } else { SplitNetEnable(false); s_state = kEndTitle; }
            s_since = t; s_next = t + 1500;
        } else if (t - s_since > 60000) { Log("Split screen: the title screen never came"); s_state = kIdle; }
        break;
    case kAtTitle: case kEndTitle:           // press Enter at the title screen until the ship is there again
        if (s_state == kAtTitle && SplitNetHostLobby()) { s_state = kStarting; s_since = t; break; }
        if (s_state == kEndTitle && InShip()) { s_state = kIdle; Log("Split screen: ended, back on Steam"); break; }
        if (t - s_since > 90000) { Log("Split screen: the game did not start again"); s_state = kIdle; break; }
        if (GameWorld() == 2) { Log("Split screen: the game went to a mission (the tutorial?), not the ship"); s_state = kIdle; break; }
        SplitKey(VK_RETURN); s_next = t + 3000; break;
    case kStarting:
        if (!InShip()) { if (t - s_since > 90000) { Log("Split screen: the ship never came"); s_state = kIdle; } break; }
        if (SplitBegin(s_players, cfg.splitLayout)) {
            InterlockedExchange(&s_route, 1); s_state = kRunning;
            // Back at the title the game shows its main menu over the ship: Start Game for player 1, as the others' copies do
            char r[16] = ""; if (GameLua("if setup.ShowIntroCutscene() then setup.EndIntro() return 'started' end return 'on'", r, sizeof r) && !strcmp(r, "started"))
                Log("Split screen: player 1's Start Game pressed");
        } else s_state = kIdle;
        s_next = t + 5000; break;
    case kRunning: {                        // every other copy closed: player 1 has the whole screen again
        bool any = false; for (int n = 2; n <= s_players; n++) any |= SplitCopyRunning(n);
        if (!any) { Log("Split screen: the other players' copies have all closed"); StopView(); s_nSeats = 0; s_state = kIdle; }
        s_next = t + 1000; break; }
    }
}
#ifdef DIAG
static void FakePadUp();
#endif
void SplitInputPump() {
    if (SplitGuest()) return;
#ifdef DIAG
    FakePadUp();
#endif
    if (s_join) JoinInput();
    if (s_route) PassKeyboardAndMouse();
    Steps();
}
#ifdef DIAG
// Test builds: start without the join screen, one player on the keyboard (player 1 unless kb says otherwise) and the
// others on pads only the tests press; or press a pretend controller's buttons on the join screen.
void SplitTestBegin(int n, int kb) {
    s_nSeats = 0; if (kb < 1 || kb > n) kb = 1;
    for (int p = 1; p <= n && p <= 4; p++) { if (p == kb) Sit(1, 0, kPadXbox, "Keyboard and mouse"); else Sit(2, -100 - p, kPadXbox, "Test pad"); }
    Begin();
}
void SplitTestVirtual(int n) {      // seats the virtual pads (pad.cpp, "vpad") as players 1 to n
    extern int PadVirtualId(int); s_nSeats = 0;
    for (int p = 1; p <= n && p <= 4; p++) { int id = PadVirtualId(p); if (id < 0) { Log("split test: virtual pad %d is not there yet", p); return; } char nm[24]; snprintf(nm, sizeof nm, "Test pad %d", p); Sit(2, id, kPadXbox, nm); }
    Begin();
}
static DWORD s_fakeUntil; static int s_fakeId;
void SplitTestPad(int id, WORD b, DWORD ms) { SplitPadIn x = {}; x.b = b; SplitPadSeen(id, kPadXbox, "Test pad", &x); s_fakeId = id; s_fakeUntil = GetTickCount() + ms; }
static void FakePadUp() { if (s_fakeUntil && (LONG)(GetTickCount() - s_fakeUntil) >= 0) { SplitPadIn x = {}; SplitPadSeen(s_fakeId, kPadXbox, "Test pad", &x); s_fakeUntil = 0; } }
#endif

// ------------------------------------------------------------ the join screen (render thread, inside an ImGui frame)
void SplitJoinDraw(float w, float h) {
    LONG mode = s_join; if (!mode) return;
    ImGui::SetNextWindowPos(ImVec2(0, 0)); ImGui::SetNextWindowSize(ImVec2(w, h)); ImGui::SetNextWindowBgAlpha(.72f);
    const ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing;
    if (!ImGui::Begin("##splitjoin", nullptr, fl)) { ImGui::End(); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList(); ImFont* f = ImGui::GetFont(); float u = h / 1080.f; if (u < .5f) u = .5f;
    const ImU32 kText = IM_COL32(240, 232, 200, 255), kDim = IM_COL32(170, 160, 130, 255), kGold = IM_COL32(232, 190, 70, 255), kRed = IM_COL32(200, 70, 50, 255);
    auto text = [&](float size, ImVec2 at, ImU32 col, const char* s, float align) {   // align 0 left, .5 centre
        ImVec2 sz = f->CalcTextSizeA(size, FLT_MAX, 0, s); dl->AddText(f, size, ImVec2(at.x - sz.x * align, at.y), col, s); };
    float cx = w * .5f, top = h * .2f;
    text(64 * u, ImVec2(cx, top), kRed, "SPLIT SCREEN", .5f);
    if (mode == 2) {
        char line[96]; snprintf(line, sizeof line, "%d players are playing on this screen", s_players);
        text(30 * u, ImVec2(cx, top + 110 * u), kText, line, .5f);
        text(30 * u, ImVec2(cx, top + 170 * u), kText, "End split screen? Everyone goes back to the title screen.", .5f);
        text(26 * u, ImVec2(cx, h * .8f), kGold, "START or SPACE: end split screen        B or ESC: keep playing", .5f);
        ImGui::End(); return;
    }
    text(24 * u, ImVec2(cx, top + 78 * u), kText, "Finish the tutorial before playing split screen: the game only allows co-op after it.", .5f);
    float cw = 330 * u, ch = 260 * u, gap = 30 * u, x0 = cx - (4 * cw + 3 * gap) * .5f, y0 = top + 120 * u;
    for (int p = 1; p <= 4; p++) {
        ImVec2 a(x0 + (p - 1) * (cw + gap), y0), b(a.x + cw, a.y + ch); bool on = p <= s_nSeats;
        dl->AddRectFilled(a, b, on ? IM_COL32(70, 66, 40, 235) : IM_COL32(30, 30, 26, 200), 6 * u);
        dl->AddRect(a, b, on ? kGold : IM_COL32(90, 85, 70, 255), 6 * u, 0, 3 * u);
        char hd[16]; snprintf(hd, sizeof hd, "PLAYER %d", p); text(36 * u, ImVec2(a.x + cw * .5f, a.y + 24 * u), on ? kGold : kDim, hd, .5f);
        if (on) {
            const Seat& s = s_seat[p];
            text(26 * u, ImVec2(a.x + cw * .5f, a.y + 110 * u), kText, s.kind == 1 ? "Keyboard and mouse" : "Controller", .5f);
            if (s.kind == 2) { char nm[48]; snprintf(nm, sizeof nm, "%.40s", s.name); text(20 * u, ImVec2(a.x + cw * .5f, a.y + 150 * u), kDim, nm, .5f); }
            text(20 * u, ImVec2(a.x + cw * .5f, a.y + ch - 50 * u), kDim, s.kind == 1 ? "ESC to leave" : "B to leave", .5f);
        } else if (p == s_nSeats + 1) {
            text(26 * u, ImVec2(a.x + cw * .5f, a.y + 105 * u), kText, "Press A", .5f);
            if (!SeatOfKeyboard()) text(22 * u, ImVec2(a.x + cw * .5f, a.y + 145 * u), kDim, "or ENTER for keyboard", .5f);
        }
    }
    float yl = y0 + ch + 50 * u;
    text(26 * u, ImVec2(cx, yl), kText, cfg.splitLayout ? "Two players: side by side" : "Two players: one above the other", .5f);
    text(20 * u, ImVec2(cx, yl + 38 * u), kDim, "Y or TAB to change", .5f);
    text(22 * u, ImVec2(cx, yl + 86 * u), kText, "Saves: player 1 plays on the game's own save, in %APPDATA%\\Doublefine\\IronBrigade.", .5f);
    text(22 * u, ImVec2(cx, yl + 116 * u), kText, "Players 2 to 4 each have their own, in %APPDATA%\\Doublefine\\IronBrigade Reborn\\Player 2 (3, 4), first copied from player 1's.", .5f);
    if (s_note[0]) text(26 * u, ImVec2(cx, yl + 160 * u), IM_COL32(255, 120, 90, 255), s_note, .5f);
    text(26 * u, ImVec2(cx, h * .84f), kGold, s_nSeats >= 2 ? "START or SPACE: play        A or ENTER: join        B or ESC: leave" : "A or ENTER: join        B or ESC: back", .5f);
    ImGui::End();
}

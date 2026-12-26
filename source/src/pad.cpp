// Controllers. The game reads up to four Xbox-style pads through XInput and nothing else. Every pad is read here with
// SDL 3 (built in): Xbox pads, PlayStation (DualSense, DualSense Edge, DualShock 4 and 3), Switch and Switch 2 pads and
// Joy-Cons, GameCube and Wii pads, Steam Controllers, Stadia, Luna, 8BitDo, Flydigi and the hundreds of other pads in
// SDL's own list and the community list (padmap_data.h).
// The game has no local multiplayer, so all of them together are shown to it as one Xbox pad in the first XInput slot:
// whichever controller you pick up works, even with several plugged in.
#include "common.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <SDL3/SDL.h>
#include "padmap_data.h"

struct XPad { WORD b; BYTE lt, rt; SHORT lx, ly, rx, ry; };
struct XState { DWORD packet; XPad pad; };
struct XVib { WORD low, high; };
struct XCaps { BYTE type, sub; WORD flags; XPad pad; XVib vib; };
typedef DWORD (WINAPI *XGet_t)(DWORD, XState*); typedef DWORD (WINAPI *XSet_t)(DWORD, XVib*); typedef DWORD (WINAPI *XCap_t)(DWORD, DWORD, XCaps*);
static XGet_t o_Get; static XSet_t o_Set; static XCap_t o_Cap;

void GyroOpen(int slot, SDL_Gamepad* gc, const char* name); void GyroClose(int slot); void GyroReport(int slot, const SDL_GamepadSensorEvent& e); void GyroPass(int slot, int player, bool use, bool aim); void GyroThread();   // gyro.cpp
struct Slot { SDL_Gamepad* gc; SDL_Joystick* js; int id; int kind; int owner; WORD face[4]; char name[80]; XPad pad; LONG vibSent; DWORD vibAt; LONG otherVib; DWORD otherAt; };
static const int kMax = 16; static Slot s_slot[kMax]; static CRITICAL_SECTION s_cs;
static XPad s_merged; static DWORD s_mergedPacket = 1; static bool s_any = false; static int s_last = -1;   // what the game sees, and who moved last
static XVib s_vib; static LONG s_vibSeq = 0;
static volatile LONG s_quiet = 0;            // 1: the game is closing, stop all rumble; 2: done
static volatile LONG s_state = 0;            // 0 starting, 1 SDL running, -1 SDL off (the game's own XInput only)
volatile LONG g_padKind = kPadXbox;          // the kind of controller the button icons match
static const char* KindName(int k) { return k == kPadPlayStation ? "PlayStation" : k == kPadNintendo ? "Nintendo" : k == kPadXbox ? "Xbox" : "other"; }
// On Automatic the button icons match a controller as soon as it is plugged in, again whenever one is picked up, and
// match the controller that is left when the one they matched is unplugged.
static void IconsFor(int kind, const char* name, const char* why) {
    if (g_padKind != kind) { InterlockedExchange(&g_padKind, kind); Log("Button icons: %s (%s, %s)", KindName(kind), name, why); }
}

int PadList(PadInfo* out, int max) {
    int n = 0; EnterCriticalSection(&s_cs);
    for (int i = 0; i < kMax && n < max; i++) if (s_slot[i].js) { out[n].slot = i; out[n].kind = s_slot[i].kind; strncpy(out[n].name, s_slot[i].name, sizeof out[n].name - 1); out[n].name[sizeof out[n].name - 1] = 0; out[n].mapped = s_slot[i].gc != nullptr; n++; }
    LeaveCriticalSection(&s_cs); return n;
}
bool PadsBySdl() { return s_state == 1 && cfg.morePads; }

// ------------------------------------------------------------ SDL side (one thread)
// Which Xbox button the four face buttons are (south, east, west, north). The game asks for them by letter, but SDL 3
// only says where a button is, so on pads that have the letters in other places (Nintendo's, some of 8BitDo's) the button
// marked A is made A here. The list's plain button maps are taken as they are written, as always.
static const WORD kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000;
static void Faces(SDL_Gamepad* g, WORD out[4]) {
    static const WORD place[4] = { kA, kB, kX, kY }, nintendo[4] = { kB, kA, kY, kX }, remote[4] = { kB, kA, kX, kY }, joyR[4] = { kA, kX, kB, kY };
    auto is = [&](const WORD* w) { memcpy(out, w, 4 * sizeof *w); }; is(place);
    SDL_GUID id = SDL_GetJoystickGUID(SDL_GetGamepadJoystick(g)); bool hid = id.data[14] == 'h'; int model = id.data[15];     // read by one of SDL's own drivers, which says which model it is
    if (hid && SDL_GetGamepadVendor(g) == 0x057e) {
        if ((model >= 7 && model <= 10) || model == 12 || model == 13) return;     // NES, Famicom, N64, Mega Drive pads: SDL goes by the letters itself
        if (model == 128 || model == 129) return is(remote);                       // Wii Remote, with a Nunchuk or without: A and B, then 1 and 2
        if (model == 130 || model == 131) return is(nintendo);                     // Wii Classic Controller, Wii U Pro Controller
    }
    SDL_GamepadType t = SDL_GetGamepadType(g);
    if (t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT) return;                 // one Joy-Con held sideways: arrows, no letters
    if (t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT) return is(joyR);       // and here the letters are turned with it
    char* m = SDL_GetGamepadMapping(g); bool marked = m && (strstr(m, "_LABELS") || strstr(m, ",face:")); SDL_free(m); if (!marked && !hid) return;
    WORD got[4], all = 0;
    for (int i = 0; i < 4; i++) {
        switch (SDL_GetGamepadButtonLabel(g, (SDL_GamepadButton)i)) {
        case SDL_GAMEPAD_BUTTON_LABEL_A: case SDL_GAMEPAD_BUTTON_LABEL_CROSS: got[i] = kA; break;
        case SDL_GAMEPAD_BUTTON_LABEL_B: case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: got[i] = kB; break;
        case SDL_GAMEPAD_BUTTON_LABEL_X: case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: got[i] = kX; break;
        case SDL_GAMEPAD_BUTTON_LABEL_Y: case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: got[i] = kY; break;
        default: got[i] = 0; } all |= got[i]; }
    if (all == (kA | kB | kX | kY)) is(got);
}
static int KindOf(SDL_Gamepad* g) {
    switch (SDL_GetGamepadType(g)) {
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5: return kPadPlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: case SDL_GAMEPAD_TYPE_GAMECUBE: return kPadNintendo;
    case SDL_GAMEPAD_TYPE_XBOX360: case SDL_GAMEPAD_TYPE_XBOXONE: return kPadXbox;
    default: break;
    }
    if (SDL_GetGamepadVendor(g) == 0x057e) return kPadNintendo;            // the older Nintendo pads
    switch (SDL_GetGamepadButtonLabel(g, SDL_GAMEPAD_BUTTON_SOUTH)) {      // another maker's: go by what is on its buttons
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return kPadPlayStation;
    case SDL_GAMEPAD_BUTTON_LABEL_B: return kPadNintendo;
    default: return kPadOther;
    }
}
static bool Present(SDL_JoystickID id) { int n = 0; bool y = false; if (SDL_JoystickID* all = SDL_GetJoysticks(&n)) { while (n--) y |= all[n] == id; SDL_free(all); } return y; }
static const char* NameOr(const char* n) { return n && n[0] ? n : "Controller"; }
static void Open(SDL_JoystickID id) {
    int s = 0; while (s < kMax && s_slot[s].js) s++;
    if (s == kMax) { Log("Controller ignored: %d are connected already (%s)", kMax, NameOr(SDL_GetJoystickNameForID(id))); return; }
    for (int i = 0; i < kMax; i++) if (s_slot[i].js && s_slot[i].id == (int)id) return;
    SDL_Gamepad* gc = SDL_IsGamepad(id) ? SDL_OpenGamepad(id) : nullptr;      // while Steam passes on its own version of a pad, SDL does not show the real one
    SDL_Joystick* js = gc ? SDL_GetGamepadJoystick(gc) : nullptr;
    if (!js) {      // no button map for it: guess the usual order, if it looks like a pad at all
        SDL_JoystickType t = SDL_GetJoystickTypeForID(id); bool seat = t == SDL_JOYSTICK_TYPE_WHEEL || t == SDL_JOYSTICK_TYPE_FLIGHT_STICK || t == SDL_JOYSTICK_TYPE_THROTTLE;
        js = SDL_OpenJoystick(id);
        if (!js) { if (Present(id)) Log("Controller could not be opened: %s (%s)", NameOr(SDL_GetJoystickNameForID(id)), SDL_GetError()); return; }
        if (SDL_GetJoystickVendor(js) == 0x0079 && SDL_GetJoystickProduct(js) == 0x0006) {      // the circuit board in most cheap USB pads: buttons 1 to 4 clockwise from the top
            char m[400]; SDL_GUIDToString(SDL_GetJoystickGUID(js), m, sizeof m); size_t n = strlen(m); int na = SDL_GetNumJoystickAxes(js);
            snprintf(m + n, sizeof m - n, ",%s,a:b2,b:b1,x:b3,y:b0,back:b8,start:b9,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b7,leftstick:b10,rightstick:b11,"
                "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,leftx:a0,lefty:a1,rightx:a2,righty:a%d,", "USB gamepad", na > 4 ? 4 : 3);
            if (na >= 4 && SDL_SetGamepadMapping(id, m) && (gc = SDL_OpenGamepad(id))) { SDL_CloseJoystick(js); js = SDL_GetGamepadJoystick(gc); }
        }
        if (!gc && (seat || SDL_GetNumJoystickButtons(js) < 4 || SDL_GetNumJoystickAxes(js) < 2)) { Log("Ignored (not a gamepad): %s", NameOr(SDL_GetJoystickName(js))); SDL_CloseJoystick(js); return; }
    }
    Slot n; memset(&n, 0, sizeof n); n.gc = gc; n.js = js; n.id = (int)id; n.owner = -1; n.kind = gc ? KindOf(gc) : kPadOther; if (gc) Faces(gc, n.face);
    strncpy(n.name, NameOr(gc ? SDL_GetGamepadName(gc) : SDL_GetJoystickName(js)), sizeof n.name - 1);
    if (gc) SDL_SetGamepadPlayerIndex(gc, 0);       // player 1 light on every pad
    EnterCriticalSection(&s_cs); s_slot[s] = n; LeaveCriticalSection(&s_cs);
    Log("Controller connected: %s (%s, %04x:%04x%s)", n.name, KindName(n.kind), SDL_GetJoystickVendor(js), SDL_GetJoystickProduct(js), gc ? "" : ", no button map: guessed layout");
    GyroOpen(s, gc, n.name);
    SplitPadBack(n.id, n.kind, n.name);
    if (SplitPadOwner(n.id) < 0) IconsFor(n.kind, n.name, "plugged in");       // in a split screen it is nobody's yet
}
static void Close(int id) {
    for (int i = 0; i < kMax; i++) if (s_slot[i].js && s_slot[i].id == id) {
        Slot old = s_slot[i]; if (s_last == i) s_last = -1; EnterCriticalSection(&s_cs); memset(&s_slot[i], 0, sizeof s_slot[i]); LeaveCriticalSection(&s_cs);
        SplitPadGone(old.id); GyroClose(i);
        if (old.gc) SDL_CloseGamepad(old.gc); else SDL_CloseJoystick(old.js);
        Log("Controller disconnected: %s", old.name);
        if (old.kind == g_padKind) for (int k = 0; k < kMax; k++) if (s_slot[k].js && (s_slot[k].owner < 0 || s_slot[k].owner == 1)) { IconsFor(s_slot[k].kind, s_slot[k].name, "still connected"); break; }
    }
}
static void Rumble(Slot& s, WORD low, WORD high, DWORD ms) { if (s.gc) SDL_RumbleGamepad(s.gc, low, high, ms); else SDL_RumbleJoystick(s.js, low, high, ms); }
static SHORT Neg(Sint16 v) { return v == -32768 ? 32767 : (SHORT)-v; }
static BYTE Trig(Sint16 v) { return v <= 0 ? 0 : (BYTE)((v * 255 + 16383) / 32767); }
static void Read(Slot& s, XPad& p) {
    memset(&p, 0, sizeof p);
    if (SDL_Gamepad* g = s.gc) {
        static const struct { SDL_GamepadButton b; WORD m; } map[] = {
            { SDL_GAMEPAD_BUTTON_BACK, 0x20 }, { SDL_GAMEPAD_BUTTON_START, 0x10 }, { SDL_GAMEPAD_BUTTON_LEFT_STICK, 0x40 }, { SDL_GAMEPAD_BUTTON_RIGHT_STICK, 0x80 },
            { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 0x100 }, { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 0x200 }, { SDL_GAMEPAD_BUTTON_DPAD_UP, 1 },
            { SDL_GAMEPAD_BUTTON_DPAD_DOWN, 2 }, { SDL_GAMEPAD_BUTTON_DPAD_LEFT, 4 }, { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 8 },
            { SDL_GAMEPAD_BUTTON_TOUCHPAD, 0x20 }, { SDL_GAMEPAD_BUTTON_MISC1, 0x20 } };   // touchpad click and Share/Capture also act as Back
        for (int i = 0; i < 4; i++) if (SDL_GetGamepadButton(g, (SDL_GamepadButton)i)) p.b |= s.face[i];
        for (auto& m : map) if (SDL_GetGamepadButton(g, m.b)) p.b |= m.m;
        p.lx = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX);  p.ly = Neg(SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY));
        p.rx = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTX); p.ry = Neg(SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTY));
        p.lt = Trig(SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER)); p.rt = Trig(SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
        return;
    }
    // A pad nobody has mapped: buttons 1-4 are the face buttons, then shoulders, triggers, back, start and the stick clicks;
    // axes 1-2 the left stick and 3-4 the right one; the first hat is the d-pad. Put a line for it in gamecontrollerdb.txt to fix it.
    SDL_Joystick* j = s.js; static const WORD bm[12] = { 0x1000, 0x2000, 0x4000, 0x8000, 0x100, 0x200, 0, 0, 0x20, 0x10, 0x40, 0x80 };
    int nb = SDL_GetNumJoystickButtons(j); for (int i = 0; i < 12 && i < nb; i++) if (SDL_GetJoystickButton(j, i)) p.b |= bm[i];
    if (nb > 7) { p.lt = SDL_GetJoystickButton(j, 6) ? 255 : 0; p.rt = SDL_GetJoystickButton(j, 7) ? 255 : 0; }
    auto axis = [&](int a) -> SHORT { Sint16 rest = 0; if (SDL_GetJoystickAxisInitialState(j, a, &rest) && abs(rest) > 20000) return 0; return SDL_GetJoystickAxis(j, a); };   // rests at one end: a throttle or pedal, not a stick
    int na = SDL_GetNumJoystickAxes(j); p.lx = axis(0); p.ly = Neg(axis(1));
    if (na >= 4) { p.rx = axis(2); p.ry = Neg(axis(3)); }
    if (SDL_GetNumJoystickHats(j) > 0) { Uint8 h = SDL_GetJoystickHat(j, 0); if (h & SDL_HAT_UP) p.b |= 1; if (h & SDL_HAT_DOWN) p.b |= 2; if (h & SDL_HAT_LEFT) p.b |= 4; if (h & SDL_HAT_RIGHT) p.b |= 8; }
}
static bool Active(const XPad& a, const XPad& b) {     // something was pressed or pushed well past the centre
    if (b.b & ~a.b) return true;
    auto big = [](int v) { return v > 20000 || v < -20000; };
    return (big(b.lx) && !big(a.lx)) || (big(b.ly) && !big(a.ly)) || (big(b.rx) && !big(a.rx)) || (big(b.ry) && !big(a.ry)) || (b.lt > 128 && a.lt <= 128) || (b.rt > 128 && a.rt <= 128);
}
#ifdef BENCH   // test builds: virtual pads driven by Z:\tmp\fakepad.txt and fakepad2.txt  "vid pid buttons lx ly rx ry lt rt" (hex ids)
static void FakePad(int which) {        // vid 0079 makes a plain joystick with no button map (12 buttons, 4 axes, a hat)
    static SDL_JoystickID jid[2]; static unsigned cur[2]; unsigned vid = 0, pid = 0, b = 0; int ax[6] = {};
    FILE* f = fopen(which ? "Z:\\tmp\\fakepad2.txt" : "Z:\\tmp\\fakepad.txt", "r"); int k = f ? fscanf(f, "%x %x %u %d %d %d %d %d %d", &vid, &pid, &b, ax, ax + 1, ax + 2, ax + 3, ax + 4, ax + 5) : 0; if (f) fclose(f);
    unsigned want = k >= 3 ? vid << 16 | pid : 0; bool plain = vid == 0x0079;
    if (want != cur[which] && jid[which]) { SDL_DetachVirtualJoystick(jid[which]); jid[which] = 0; cur[which] = 0; }
    if (want && !jid[which]) {
        SDL_VirtualJoystickDesc d; SDL_INIT_INTERFACE(&d); d.type = plain ? SDL_JOYSTICK_TYPE_UNKNOWN : SDL_JOYSTICK_TYPE_GAMEPAD;
        d.naxes = plain ? 4 : SDL_GAMEPAD_AXIS_COUNT; d.nbuttons = plain ? 12 : SDL_GAMEPAD_BUTTON_COUNT; d.nhats = plain ? 1 : 0; d.vendor_id = (Uint16)vid; d.product_id = (Uint16)pid; d.name = plain ? "Plain test joystick" : "Test pad";
        d.Rumble = [](void*, Uint16 lo, Uint16 hi) -> bool { if (FILE* w = fopen("Z:\\tmp\\fakerumble.txt", "a")) { fprintf(w, "%u %u\n", lo, hi); fclose(w); } return true; };
        jid[which] = SDL_AttachVirtualJoystick(&d); if (jid[which]) cur[which] = want;
    }
    if (!jid[which]) return;
    SDL_Joystick* j = SDL_GetJoystickFromID(jid[which]); if (!j) return;
    int nb = SDL_GetNumJoystickButtons(j); for (int i = 0; i < nb; i++) SDL_SetJoystickVirtualButton(j, i, (b >> i) & 1);
    int na = SDL_GetNumJoystickAxes(j); for (int i = 0; i < na; i++) SDL_SetJoystickVirtualAxis(j, i, (Sint16)ax[i]);
    if (plain) SDL_SetJoystickVirtualHat(j, 0, (Uint8)(b >> 12 & 15));   // bits 12-15: hat up, right, down, left
}
#endif
#ifdef DIAG
// Test builds: up to four virtual Xbox pads, driven by "vpad N buttons lx ly rx ry ms" in ibcmd.txt (XInput button bits,
// sticks -32767..32767 with up positive), so split screen can be tried with pads that take the same path as real ones.
static volatile LONG s_vpWant; static struct { volatile LONG b; volatile LONG ax[4]; volatile LONG until; } s_vp[4]; static SDL_JoystickID s_vpJid[4]; static volatile LONG s_vpModel[4] = { 0x045e028e, 0x045e028e, 0x045e028e, 0x045e028e }; static LONG s_vpIs[4];
void PadVirtualModel(int n, unsigned vid, unsigned pid) { if (n >= 1 && n <= 4) { InterlockedExchange(&s_vpModel[n - 1], vid << 16 | pid); if (n > s_vpWant) InterlockedExchange(&s_vpWant, n); } }   // 0: unplugged
void PadVirtual(int n, unsigned b, int lx, int ly, int rx, int ry, DWORD ms) {
    if (n < 1 || n > 4) return; auto& v = s_vp[n - 1];
    static const WORD xbits[15] = { 0x1000, 0x2000, 0x4000, 0x8000, 0x20, 0, 0x10, 0x40, 0x80, 0x100, 0x200, 1, 2, 4, 8 };   // SDL button order
    LONG m = 0; for (int i = 0; i < 15; i++) if (xbits[i] & b) m |= 1 << i;
    v.b = m; v.ax[0] = lx; v.ax[1] = -ly; v.ax[2] = rx; v.ax[3] = -ry; v.until = (LONG)(GetTickCount() + ms);
    if (n > s_vpWant) InterlockedExchange(&s_vpWant, n);
    Log("virtual pad %d: buttons %04x left %d,%d right %d,%d for %lu ms", n, b, lx, ly, rx, ry, (unsigned long)ms);
}
// "vgyro N x y z ms [drift]": the pad turns around its own axes (degrees per second; x: up, y: left, z: leans left), as a
// real one reports it: gravity turns along, and the gyro is off by `drift` on every axis. "vtilt N deg": how it is held.
static struct { volatile LONG w[3], drift, until, tilt; double q[4]; bool init; Uint64 at, ts; } s_vg[4];
void PadVirtualGyro(int n, float x, float y, float z, DWORD ms, float drift) { if (n < 1 || n > 4) return; auto& v = s_vg[n - 1]; v.w[0] = (LONG)(x * 1000); v.w[1] = (LONG)(y * 1000); v.w[2] = (LONG)(z * 1000); v.drift = (LONG)(drift * 1000); v.until = (LONG)(GetTickCount() + ms); Log("virtual pad %d turns %.1f %.1f %.1f deg/s for %lu ms, drift %.2f", n, x, y, z, (unsigned long)ms, drift); }
void PadVirtualTilt(int n, float deg) { if (n >= 1 && n <= 4) { s_vg[n - 1].tilt = (LONG)(deg * 1000); s_vg[n - 1].init = false; } }
static void VirtualGyro(int k, SDL_Joystick* j) {
    auto& v = s_vg[k]; Uint64 now = SDL_GetTicksNS(); const double h = .004; if (v.at && now - v.at < 4000000ull) return;
    if (!v.init) { v.init = true; double a = v.tilt / 1000.0 * 3.14159265358979 / 360; v.q[0] = cos(a); v.q[1] = sin(a); v.q[2] = v.q[3] = 0; }
    if (!v.at || now - v.at > 200000000ull) v.at = now - 4000000ull;
    bool on = (LONG)(GetTickCount() - (DWORD)v.until) < 0;
    while (now - v.at >= 4000000ull) {
        v.at += 4000000ull; v.ts += 4000000ull; double w[3]; for (int i = 0; i < 3; i++) w[i] = on ? v.w[i] / 1000.0 * 3.14159265358979 / 180 : 0;
        double* q = v.q, m = sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]), s = m > 0 ? sin(m * h / 2) / m : 0, c = cos(m * h / 2), r[4] = { c, w[0] * s, w[1] * s, w[2] * s }, o[4];
        o[0] = q[0] * r[0] - q[1] * r[1] - q[2] * r[2] - q[3] * r[3]; o[1] = q[0] * r[1] + q[1] * r[0] + q[2] * r[3] - q[3] * r[2];
        o[2] = q[0] * r[2] - q[1] * r[3] + q[2] * r[0] + q[3] * r[1]; o[3] = q[0] * r[3] + q[1] * r[2] - q[2] * r[1] + q[3] * r[0]; memcpy(q, o, sizeof o);
        static unsigned seed = 1; auto noise = [&]() { seed = seed * 1103515245u + 12345u; return ((seed >> 16 & 1023) / 511.5f - 1) * .0015f; };
        float d = v.drift / 1000.0f * 3.1415927f / 180, g[3] = { (float)w[0] + d + noise(), (float)w[1] + d + noise(), (float)w[2] + d + noise() };
        float up[3] = { (float)(2 * (q[1] * q[2] + q[0] * q[3])), (float)(1 - 2 * (q[1] * q[1] + q[3] * q[3])), (float)(2 * (q[2] * q[3] - q[0] * q[1])) };      // the world's up, seen from the pad
        float a[3]; for (int i = 0; i < 3; i++) a[i] = up[i] * SDL_STANDARD_GRAVITY + noise() * 5;
        SDL_SendJoystickVirtualSensorData(j, SDL_SENSOR_GYRO, v.ts, g, 3); SDL_SendJoystickVirtualSensorData(j, SDL_SENSOR_ACCEL, v.ts, a, 3);
    }
}
static struct { volatile LONG l, r, until; } s_vt[4];
void PadVirtualTriggers(int n, int l, int r, DWORD ms) { if (n < 1 || n > 4) return; s_vt[n - 1].l = l; s_vt[n - 1].r = r; s_vt[n - 1].until = (LONG)(GetTickCount() + ms); Log("virtual pad %d: triggers %d %d for %lu ms", n, l, r, (unsigned long)ms); }
int PadVirtualId(int n) { return n >= 1 && n <= 4 && s_vpJid[n - 1] ? (int)s_vpJid[n - 1] : -1; }
static void VirtualPads() {
    LONG want = s_vpWant; DWORD now = GetTickCount();
    for (int k = 0; k < want && k < 4; k++) {
        LONG model = s_vpModel[k]; if (s_vpJid[k] && s_vpIs[k] != model) { SDL_DetachVirtualJoystick(s_vpJid[k]); s_vpJid[k] = 0; continue; } if (!model) continue;
        if (!s_vpJid[k]) {
            SDL_VirtualJoystickDesc d; SDL_INIT_INTERFACE(&d); d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            d.naxes = SDL_GAMEPAD_AXIS_COUNT; d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT; d.vendor_id = (Uint16)(model >> 16); d.product_id = (Uint16)model; s_vpIs[k] = model;
            static char nm[4][24]; snprintf(nm[k], sizeof nm[k], "Test pad %d", k + 1); d.name = nm[k];
            static const SDL_VirtualJoystickSensorDesc sensors[2] = { { SDL_SENSOR_GYRO, 250 }, { SDL_SENSOR_ACCEL, 250 } }; if (model != 0x045e028e) { d.nsensors = 2; d.sensors = sensors; }      // (an Xbox pad has none)
            s_vpJid[k] = SDL_AttachVirtualJoystick(&d); if (!s_vpJid[k]) continue;
        }
        SDL_Joystick* j = SDL_GetJoystickFromID(s_vpJid[k]); if (!j) continue;
        if (model != 0x045e028e) VirtualGyro(k, j);
        bool on = (LONG)(now - (DWORD)s_vp[k].until) < 0;
        for (int i = 0; i < 15; i++) SDL_SetJoystickVirtualButton(j, i, on && (s_vp[k].b >> i & 1));
        for (int i = 0; i < 4; i++) SDL_SetJoystickVirtualAxis(j, i, (Sint16)(on ? s_vp[k].ax[i] : 0));
        bool tr = (LONG)(now - (DWORD)s_vt[k].until) < 0; SDL_SetJoystickVirtualAxis(j, 4, (Sint16)(tr ? s_vt[k].l : -32768)); SDL_SetJoystickVirtualAxis(j, 5, (Sint16)(tr ? s_vt[k].r : -32768));      // (a trigger at rest)
    }
}
#endif
static bool GameInFront() { DWORD p = 0; GetWindowThreadProcessId(GetForegroundWindow(), &p); return p == GetCurrentProcessId() || SplitRunning(); }
static int AddUserMaps(const char* path) {         // read here, as SDL 3 wants UTF-8 file names and the game folder's name may have other letters
    FILE* f = fopen(path, "rb"); if (!f) return 0; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); int added = 0;
    if (n > 0 && n < 16 << 20) if (char* b = (char*)malloc(n)) { n = (long)fread(b, 1, n, f); added = SDL_AddGamepadMappingsFromIO(SDL_IOFromConstMem(b, n), true); free(b); }
    fclose(f); return added;
}
static void SDLCALL SdlSays(void*, int, SDL_LogPriority pri, const char* msg) {     // what SDL has to say about a pad goes into the mod's log
    static LONG n = 0; if (pri >= SDL_LOG_PRIORITY_WARN && InterlockedIncrement(&n) <= 40) Log("SDL: %s", msg);
}
static DWORD WINAPI PadThread(void*) {
    DWORD t0 = GetTickCount();
    SDL_SetLogOutputFunction(SdlSays, nullptr);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");   // there is no SDL window; the game decides what to do with input
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");                  // Xbox pads through XInput, everything else through HID, USB or DirectInput
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "0"); SDL_SetHint(SDL_HINT_JOYSTICK_GAMEINPUT, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "1");          // rumble on PlayStation pads over Bluetooth too
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS3_SIXAXIS_DRIVER, "1"); // PlayStation 3 pads with Sony's own Windows driver
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII, "1");                // Wii U Pro pads and Wii Remotes, off in SDL unless asked for
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) { Log("Controller library could not start (%s): Xbox pads only", SDL_GetError()); InterlockedExchange(&s_state, -1); return 0; }
    static uint8_t raw[PADMAP_RAW + 64];
    size_t n = InflateZ(kPadMap, sizeof kPadMap, raw, sizeof raw); int added = n ? SDL_AddGamepadMappingsFromIO(SDL_IOFromConstMem(raw, n), true) : -1;
    char user[MAX_PATH]; snprintf(user, sizeof user, "%s\\gamecontrollerdb.txt", ModDir()); int mine = GetFileAttributesA(user) != INVALID_FILE_ATTRIBUTES ? AddUserMaps(user) : 0;
    Log("Controllers: SDL %d.%d.%d with %d community button maps%s", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_MICRO_VERSION, added, mine > 0 ? " and your gamecontrollerdb.txt" : "");
    SDL_Event e; while (SDL_PollEvent(&e)) if (e.type == SDL_EVENT_JOYSTICK_ADDED) Open(e.jdevice.which);   // pads already plugged in, before the game looks
    InterlockedExchange(&s_state, 1);
#ifdef DIAG
    Log("Controllers ready after %lu ms", (unsigned long)(GetTickCount() - t0));
#else
    (void)t0;
#endif
    for (;;) {
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_JOYSTICK_ADDED) Open(e.jdevice.which);
            else if (e.type == SDL_EVENT_JOYSTICK_REMOVED) Close((int)e.jdevice.which);
            else if (e.type == SDL_EVENT_GAMEPAD_SENSOR_UPDATE) { for (int i = 0; i < kMax; i++) if (s_slot[i].js && s_slot[i].id == (int)e.gsensor.which) GyroReport(i, e.gsensor); }
        }
#ifdef BENCH
        FakePad(0); FakePad(1);
#endif
#ifdef DIAG
        VirtualPads();
#endif
        if (s_quiet) { if (s_quiet == 1) { for (auto& s : s_slot) if (s.js) Rumble(s, 0, 0, 0); SDL_PumpEvents(); Sleep(30); InterlockedExchange(&s_quiet, 2); } Sleep(1); continue; }
        bool front = GameInFront();                                // gyro aiming waits while another program is in front
        DWORD now = GetTickCount(); XPad all; memset(&all, 0, sizeof all); bool any = false;
        for (int i = 0; i < kMax; i++) {
            Slot& s = s_slot[i]; if (!s.js) continue;
            XPad p; Read(s, p);
            SplitPadSeen(s.id, s.kind, s.name, &p);               // split screen's join screen sees every controller
            int owner = SplitPadOwner(s.id);                       // -1: no split screen; else whose controller it is
            if (owner != s.owner) { s.owner = owner; if (owner == 1) IconsFor(s.kind, s.name, "player 1's"); }
            GyroPass(i, owner, owner >= 2 || (owner != 0 && i == s_last && front), p.lt > 30);
            if (owner >= 2) {                                      // another player's: to that player's copy, with its rumble
                SplitPadOut(owner, s.kind, &p); WORD lo = 0, hi = 0; SplitRumbleFor(owner, &lo, &hi); LONG v = (LONG)lo << 16 | hi;
                if (v != s.otherVib || (v && now - s.otherAt > 1000)) { s.otherVib = v; s.otherAt = now; Rumble(s, lo, hi, 2000); }
                s.pad = p; continue;
            }
            if (owner == 0) { if (p.b & ~s.pad.b) SplitPadBack(s.id, s.kind, s.name); s.pad = p; continue; }     // nobody's in this split screen, unless a player has lost theirs
            any = true;
            if (memcmp(&p, &s.pad, sizeof p)) {
                if (Active(s.pad, p)) { if (s_last != i) { if (s_last >= 0 && s_slot[s_last].js) Rumble(s_slot[s_last], 0, 0, 0); s_last = i; s.vibSent = s_vibSeq - 1; }
                    IconsFor(s.kind, s.name, "in use"); }
                s.pad = p;
#ifdef BENCH
                Log("pad %d: buttons %04x lt %d rt %d left %d,%d right %d,%d", i + 1, p.b, p.lt, p.rt, p.lx, p.ly, p.rx, p.ry);
#endif
            }
            all.b |= p.b; if (p.lt > all.lt) all.lt = p.lt; if (p.rt > all.rt) all.rt = p.rt;     // together: any button, the stick pushed furthest
            auto pick = [](SHORT& a, SHORT v) { if (abs(v) > abs(a)) a = v; }; pick(all.lx, p.lx); pick(all.ly, p.ly); pick(all.rx, p.rx); pick(all.ry, p.ry);
        }
        EnterCriticalSection(&s_cs); if (any != s_any || memcmp(&all, &s_merged, sizeof all)) { s_merged = all; s_mergedPacket++; } s_any = any; LeaveCriticalSection(&s_cs);
        if (s_last >= 0 && SplitPadOwner(s_slot[s_last].id) > 1) s_last = -1;
        if (s_last < 0 || !s_slot[s_last].js) for (int i = 0; i < kMax; i++) if (s_slot[i].js && SplitPadOwner(s_slot[i].id) <= 1 && SplitPadOwner(s_slot[i].id) != 0) { s_last = i; break; }    // rumble goes to the pad in use
        if (s_last >= 0) { Slot& s = s_slot[s_last]; LONG seq = s_vibSeq; bool on = s_vib.low || s_vib.high;
            if (seq != s.vibSent || (on && now - s.vibAt > 1000)) {     // repeat while on: SDL stops a rumble after the time given
                s.vibSent = seq; s.vibAt = now; Rumble(s, s_vib.low, s_vib.high, 2000);
            } }
        GyroThread();
        Sleep(1);
    }
}

// The game's window is going away: pads that are not Xbox pads would go on rumbling after the game has ended.
void PadsQuiet() { if (s_state != 1 || InterlockedCompareExchange(&s_quiet, 1, 0) != 0) return; for (int i = 0; i < 20 && s_quiet != 2; i++) Sleep(10); }

// ------------------------------------------------------------ what the game sees
static bool Sdl() { return s_state == 1 && cfg.morePads; }   // can be switched off while playing: then the game's own XInput again
volatile LONG g_padLookTick, g_mouseLookTick;
// Split screen: the other players' copies keep the first pad slot connected (the game only looks for pads at launch)
// and the mod can tap a button in it (to get past the title screen, for example).
static bool s_keepPad; static WORD s_tap; static DWORD s_tapUntil; static DWORD s_packet = 5000;
void PadKeepConnected(bool on) { s_keepPad = on; }
void PadTap(WORD buttons, DWORD ms) { s_tap = buttons; s_tapUntil = GetTickCount() + ms; s_packet++; }
#ifdef DIAG
static XPad s_over; static DWORD s_overUntil; static DWORD s_overPacket = 1000;
void PadOverride(WORD buttons, int lx, int ly, int rx, int ry, int lt, int rt, DWORD ms) {
    XPad p = {}; p.b = buttons; p.lx = (SHORT)lx; p.ly = (SHORT)ly; p.rx = (SHORT)rx; p.ry = (SHORT)ry; p.lt = (BYTE)lt; p.rt = (BYTE)rt;
    s_over = p; s_overPacket++; s_overUntil = GetTickCount() + ms; Log("pad override %04x for %lu ms", buttons, (unsigned long)ms);
}
#endif
#ifdef DIAG
static volatile LONG s_xgetCalls[4];
#endif
static DWORD WINAPI Hook_XGet(DWORD i, XState* s) {
    DWORD e;
#ifdef DIAG
    if (i < 4) { LONG c = InterlockedIncrement(&s_xgetCalls[i]); if (c == 1 || c == 100 || c == 10000) Log("XInputGetState(%lu) called %ld times", (unsigned long)i, c); }
#endif
#ifdef DIAG
    if (i == 0 && s && s_overUntil) { if ((LONG)(GetTickCount() - s_overUntil) < 0) { s->packet = s_overPacket; s->pad = s_over; return ERROR_SUCCESS; } s_overUntil = 0; s_overPacket++; if (!s_keepPad) { s->packet = s_overPacket; memset(&s->pad, 0, sizeof s->pad); return ERROR_SUCCESS; } }
#endif
    if (SplitGuest()) {          // another player's copy: that player's own controller, from player 1's copy, and nothing else
        e = ERROR_DEVICE_NOT_CONNECTED;
        if (i == 0 && s && s_keepPad) { memset(s, 0, sizeof *s); s->packet = s_packet; e = ERROR_SUCCESS;
            if (SplitIn* in = SplitNetInput(g_player)) if (in->kind == 2) { memcpy(&s->pad, (const void*)&in->pad, sizeof s->pad); s->packet += (DWORD)in->seq * 2;
                if (cfg.buttonIcons == 0 && g_padKind != in->icons) InterlockedExchange(&g_padKind, in->icons); } }
    }
    else if (!Sdl()) e = o_Get ? o_Get(i, s) : ERROR_DEVICE_NOT_CONNECTED;
    else { e = ERROR_DEVICE_NOT_CONNECTED; if (i == 0 && s) { EnterCriticalSection(&s_cs); if (s_any) { s->packet = s_mergedPacket; s->pad = s_merged; e = ERROR_SUCCESS; } LeaveCriticalSection(&s_cs); } }
    if (i == 0 && s && e == ERROR_SUCCESS && s_tapUntil) { if ((LONG)(GetTickCount() - s_tapUntil) < 0) { s->pad.b |= s_tap; s->packet += 0x10000; } else { s_tapUntil = 0; s_packet++; } }
    if (e == ERROR_SUCCESS && s && InputBlocked()) memset(&s->pad, 0, sizeof s->pad);
    if (e == ERROR_SUCCESS && s) { int x = s->pad.rx, y = s->pad.ry; if (x * x + y * y > 8689 * 8689) g_padLookTick = (LONG)GetTickCount(); }   // past the right stick's dead zone
    return e;
}
static DWORD WINAPI Hook_XSet(DWORD i, XVib* v) {
    if (SplitGuest()) {          // rumble goes back to player 1's copy, which has the controller
        if (i != 0 || !v || !s_keepPad) return ERROR_DEVICE_NOT_CONNECTED;
        if (SplitIn* in = SplitNetInput(g_player)) InterlockedExchange(&in->rumble, (LONG)v->low << 16 | v->high); return ERROR_SUCCESS;
    }
    if (!Sdl()) return o_Set ? o_Set(i, v) : ERROR_DEVICE_NOT_CONNECTED;
    if (i != 0 || !v || !s_any) return ERROR_DEVICE_NOT_CONNECTED;
    if (memcmp(v, &s_vib, sizeof *v)) { s_vib = *v; InterlockedIncrement(&s_vibSeq); }
    return ERROR_SUCCESS;
}
static DWORD WINAPI Hook_XCap(DWORD i, DWORD fl, XCaps* c) {
    if (SplitGuest() && !(i == 0 && s_keepPad)) return ERROR_DEVICE_NOT_CONNECTED;
    if (!Sdl() && !(i == 0 && s_keepPad)) return o_Cap ? o_Cap(i, fl, c) : ERROR_DEVICE_NOT_CONNECTED;
    if (i != 0 || !c || (!s_any && !s_keepPad)) return ERROR_DEVICE_NOT_CONNECTED;
    memset(c, 0, sizeof *c); c->type = 1; c->sub = 1; c->pad.b = 0xF3FF; c->pad.lt = c->pad.rt = 255; c->pad.lx = c->pad.ly = c->pad.rx = c->pad.ry = 0x7FFF; c->vib.low = c->vib.high = 0xFFFF; return ERROR_SUCCESS;
}
#ifdef BENCH
bool BenchPadSeen() { XState s; return Hook_XGet(0, &s) == ERROR_SUCCESS; }
#endif
// Wait (briefly) until it is known whether SDL reads the pads: then the game's own DirectInput pads must be hidden.
bool PadsHideDirectInput() { for (int i = 0; i < 300 && s_state == 0; i++) Sleep(10); return s_state == 1; }

// The game itself only looks for pads once, at launch. Its routine skips pads it already knows, so run it again when a
// new one turns up. Called on the main thread once per loop.
// Give player 1 the Xbox layout, the way the game does it at launch (Bind_Gamepad in its own Data/Config/input.lua).
static bool Rebind() {
    void* L = *(void**)(0xd67bdc + g_delta); char* e = *(char**)(0xd67910 + g_delta); if (!L) return false;
    if (!(*(uint32_t*)(0xd67908 + g_delta) >> 6) || !e) return true;        // nothing assigned yet; the game will do it right by itself
    for (int i = 0; i < 6; i++) *(uint32_t*)(e + i * 12) &= 0x3f;           // empty the six lists, keep their memory
    typedef void(__cdecl * Str)(void*, const char*);
    ((Str)(0x8f90e0 + g_delta))(L, "Bind_Gamepad"); ((void(__cdecl*)(void*, int))(0x8f92b0 + g_delta))(L, (int)0xffffd8ee);
    ((void(__cdecl*)(void*, float))(0x8f9060 + g_delta))(L, 0.0f); ((Str)(0x8f90e0 + g_delta))(L, "Xbox360");
    ((int(__cdecl*)(void*, int, int, int))(0x8f97c0 + g_delta))(L, 2, 0, 0); Log("Controller plugged in: button layout set"); return true;
}
void PadPump() {
    if (g_build != 9) return; static DWORD next = 0; static bool known[4]; DWORD t = GetTickCount(); if ((LONG)(t - next) < 0) return; next = t + 250;
    bool fresh = false; XState s;
    for (int i = 0; i < 4; i++) if (!known[i] && Hook_XGet(i, &s) == ERROR_SUCCESS) known[i] = fresh = true;
    char* mgr = *(char**)(0xd72500 + g_delta); if (!mgr) return;
    static bool noPad = false; if (!*(int*)(mgr + 0x1c)) noPad = true;      // launched without a pad: player 1 got the layout for unknown pads
    if (fresh) ((void(__cdecl*)(void*))(0x61c600 + g_delta))(mgr);
    if (noPad && *(int*)(mgr + 0x1c) && Rebind()) noPad = false;
}
void InstallPads(HMODULE exe) {
    InitializeCriticalSection(&s_cs); void *g = nullptr, *s = nullptr, *c = nullptr;
    bool ok = HookOrdinal(exe, "xinput1_3.dll", 2, (void*)Hook_XGet, &g) & HookOrdinal(exe, "xinput1_3.dll", 3, (void*)Hook_XSet, &s) & HookOrdinal(exe, "xinput1_3.dll", 4, (void*)Hook_XCap, &c);
    o_Get = (XGet_t)g; o_Set = (XSet_t)s; o_Cap = (XCap_t)c; if (!ok) { Log("Controller support unavailable"); s_state = -1; return; }
    if (SplitGuest()) { s_state = -1; Log("Controllers: this player's own, passed on by player 1's copy"); return; }
    if (!cfg.morePads) { s_state = -1; Log("Controllers: the game's own XInput only (MorePads=0)"); return; }
    CloseHandle(CreateThread(nullptr, 0, PadThread, nullptr, 0, nullptr));
}

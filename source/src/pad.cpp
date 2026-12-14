// Controllers. The game reads up to four Xbox-style pads through XInput and nothing else. Every pad is read here with
// SDL 2 (built in): Xbox pads, PlayStation (DualSense, DualSense Edge, DualShock 4 and 3), Switch Pro and Joy-Cons,
// Stadia, Luna, 8BitDo and the hundreds of other pads in SDL's own list and the community list (padmap_data.h).
// The game has no local multiplayer, so all of them together are shown to it as one Xbox pad in the first XInput slot:
// whichever controller you pick up works, even with several plugged in.
#include "common.h"
#include <string.h>
#include <stdlib.h>
#include <SDL.h>
#include "padmap_data.h"

struct XPad { WORD b; BYTE lt, rt; SHORT lx, ly, rx, ry; };
struct XState { DWORD packet; XPad pad; };
struct XVib { WORD low, high; };
struct XCaps { BYTE type, sub; WORD flags; XPad pad; XVib vib; };
typedef DWORD (WINAPI *XGet_t)(DWORD, XState*); typedef DWORD (WINAPI *XSet_t)(DWORD, XVib*); typedef DWORD (WINAPI *XCap_t)(DWORD, DWORD, XCaps*);
static XGet_t o_Get; static XSet_t o_Set; static XCap_t o_Cap;

struct Slot { SDL_GameController* gc; SDL_Joystick* js; SDL_JoystickID id; int kind; char name[80]; XPad pad; LONG vibSent; DWORD vibAt; LONG otherVib; DWORD otherAt; };
static const int kMax = 8; static Slot s_slot[kMax]; static CRITICAL_SECTION s_cs;
static XPad s_merged; static DWORD s_mergedPacket = 1; static bool s_any = false; static int s_last = -1;   // what the game sees, and who moved last
static XVib s_vib; static LONG s_vibSeq = 0;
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
static int KindOf(SDL_GameController* gc) {
    switch (gc ? SDL_GameControllerGetType(gc) : SDL_CONTROLLER_TYPE_UNKNOWN) {
    case SDL_CONTROLLER_TYPE_PS3: case SDL_CONTROLLER_TYPE_PS4: case SDL_CONTROLLER_TYPE_PS5: return kPadPlayStation;
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO: case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return kPadNintendo;
    case SDL_CONTROLLER_TYPE_XBOX360: case SDL_CONTROLLER_TYPE_XBOXONE: return kPadXbox;
    default: return kPadOther;
    }
}
static void Open(int index) {
    int s = 0; while (s < kMax && s_slot[s].js) s++;
    if (s == kMax) { Log("Controller ignored: %d are connected already (%s)", kMax, SDL_JoystickNameForIndex(index)); return; }
    SDL_GameController* gc = SDL_IsGameController(index) ? SDL_GameControllerOpen(index) : nullptr;
    SDL_Joystick* js = gc ? SDL_GameControllerGetJoystick(gc) : nullptr;
    if (!js) {      // no button map for it: guess the usual order, if it looks like a pad at all
        js = SDL_JoystickOpen(index); if (!js) return;
        if (SDL_JoystickNumButtons(js) < 4 || SDL_JoystickNumAxes(js) < 2) { Log("Ignored (not a gamepad): %s", SDL_JoystickName(js)); SDL_JoystickClose(js); return; }
    }
    for (int i = 0; i < kMax; i++) if (s_slot[i].js && s_slot[i].id == SDL_JoystickInstanceID(js)) { if (gc) SDL_GameControllerClose(gc); else SDL_JoystickClose(js); return; }
    Slot n; memset(&n, 0, sizeof n); n.gc = gc; n.js = js; n.id = SDL_JoystickInstanceID(js); n.kind = gc ? KindOf(gc) : kPadOther;
    const char* nm = gc ? SDL_GameControllerName(gc) : SDL_JoystickName(js); strncpy(n.name, nm ? nm : "Controller", sizeof n.name - 1);
    if (gc) SDL_GameControllerSetPlayerIndex(gc, 0);       // player 1 light on every pad
    EnterCriticalSection(&s_cs); s_slot[s] = n; LeaveCriticalSection(&s_cs);
    Log("Controller connected: %s (%s%s)", n.name, KindName(n.kind), gc ? "" : ", no button map: guessed layout");
    IconsFor(n.kind, n.name, "plugged in");
}
static void Close(SDL_JoystickID id) {
    for (int i = 0; i < kMax; i++) if (s_slot[i].js && s_slot[i].id == id) {
        Slot old = s_slot[i]; if (s_last == i) s_last = -1; EnterCriticalSection(&s_cs); memset(&s_slot[i], 0, sizeof s_slot[i]); LeaveCriticalSection(&s_cs);
        SplitPadGone(old.id);
        if (old.gc) SDL_GameControllerClose(old.gc); else SDL_JoystickClose(old.js);
        Log("Controller disconnected: %s", old.name);
        if (old.kind == g_padKind) for (int k = 0; k < kMax; k++) if (s_slot[k].js) { IconsFor(s_slot[k].kind, s_slot[k].name, "still connected"); break; }
    }
}
static void RumbleOff(Slot& s) { if (s.gc) SDL_GameControllerRumble(s.gc, 0, 0, 0); else SDL_JoystickRumble(s.js, 0, 0, 0); }
static SHORT Neg(Sint16 v) { return v == -32768 ? 32767 : (SHORT)-v; }
static BYTE Trig(Sint16 v) { return v <= 0 ? 0 : (BYTE)((v * 255 + 16383) / 32767); }
static void Read(Slot& s, XPad& p) {
    memset(&p, 0, sizeof p);
    if (SDL_GameController* g = s.gc) {
        static const struct { SDL_GameControllerButton b; WORD m; } map[] = {
            { SDL_CONTROLLER_BUTTON_A, 0x1000 }, { SDL_CONTROLLER_BUTTON_B, 0x2000 }, { SDL_CONTROLLER_BUTTON_X, 0x4000 }, { SDL_CONTROLLER_BUTTON_Y, 0x8000 },
            { SDL_CONTROLLER_BUTTON_BACK, 0x20 }, { SDL_CONTROLLER_BUTTON_START, 0x10 }, { SDL_CONTROLLER_BUTTON_LEFTSTICK, 0x40 }, { SDL_CONTROLLER_BUTTON_RIGHTSTICK, 0x80 },
            { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 0x100 }, { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 0x200 }, { SDL_CONTROLLER_BUTTON_DPAD_UP, 1 },
            { SDL_CONTROLLER_BUTTON_DPAD_DOWN, 2 }, { SDL_CONTROLLER_BUTTON_DPAD_LEFT, 4 }, { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 8 },
            { SDL_CONTROLLER_BUTTON_TOUCHPAD, 0x20 }, { SDL_CONTROLLER_BUTTON_MISC1, 0x20 } };   // touchpad click and Share/Capture also act as Back
        for (auto& m : map) if (SDL_GameControllerGetButton(g, m.b)) p.b |= m.m;
        p.lx = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTX);  p.ly = Neg(SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTY));
        p.rx = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_RIGHTX); p.ry = Neg(SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_RIGHTY));
        p.lt = Trig(SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_TRIGGERLEFT)); p.rt = Trig(SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_TRIGGERRIGHT));
        return;
    }
    // A pad nobody has mapped: buttons 1-4 are the face buttons, then shoulders, triggers, back, start and the stick clicks;
    // axes 1-2 the left stick and 3-4 the right one; the first hat is the d-pad. Put a line for it in gamecontrollerdb.txt to fix it.
    SDL_Joystick* j = s.js; static const WORD bm[12] = { 0x1000, 0x2000, 0x4000, 0x8000, 0x100, 0x200, 0, 0, 0x20, 0x10, 0x40, 0x80 };
    int nb = SDL_JoystickNumButtons(j); for (int i = 0; i < 12 && i < nb; i++) if (SDL_JoystickGetButton(j, i)) p.b |= bm[i];
    if (nb > 7) { p.lt = SDL_JoystickGetButton(j, 6) ? 255 : 0; p.rt = SDL_JoystickGetButton(j, 7) ? 255 : 0; }
    int na = SDL_JoystickNumAxes(j); p.lx = SDL_JoystickGetAxis(j, 0); p.ly = Neg(SDL_JoystickGetAxis(j, 1));
    if (na >= 4) { p.rx = SDL_JoystickGetAxis(j, 2); p.ry = Neg(SDL_JoystickGetAxis(j, 3)); }
    if (SDL_JoystickNumHats(j) > 0) { Uint8 h = SDL_JoystickGetHat(j, 0); if (h & SDL_HAT_UP) p.b |= 1; if (h & SDL_HAT_DOWN) p.b |= 2; if (h & SDL_HAT_LEFT) p.b |= 4; if (h & SDL_HAT_RIGHT) p.b |= 8; }
}
static bool Active(const XPad& a, const XPad& b) {     // something was pressed or pushed well past the centre
    if (b.b & ~a.b) return true;
    auto big = [](int v) { return v > 20000 || v < -20000; };
    return (big(b.lx) && !big(a.lx)) || (big(b.ly) && !big(a.ly)) || (big(b.rx) && !big(a.rx)) || (big(b.ry) && !big(a.ry)) || (b.lt > 128 && a.lt <= 128) || (b.rt > 128 && a.rt <= 128);
}
#ifdef BENCH   // test builds: virtual pads driven by Z:\tmp\fakepad.txt and fakepad2.txt  "vid pid buttons lx ly rx ry lt rt" (hex ids)
static void FakePad(int which) {        // vid 0079 makes a plain joystick with no button map (12 buttons, 4 axes, a hat)
    static int jid[2] = { -1, -1 }; static unsigned cur[2]; unsigned vid = 0, pid = 0, b = 0; int ax[6] = {};
    FILE* f = fopen(which ? "Z:\\tmp\\fakepad2.txt" : "Z:\\tmp\\fakepad.txt", "r"); int k = f ? fscanf(f, "%x %x %u %d %d %d %d %d %d", &vid, &pid, &b, ax, ax + 1, ax + 2, ax + 3, ax + 4, ax + 5) : 0; if (f) fclose(f);
    unsigned want = k >= 3 ? vid << 16 | pid : 0; bool plain = vid == 0x0079;
    if (want != cur[which] && jid[which] >= 0) { for (int i = 0; i < SDL_NumJoysticks(); i++) if (SDL_JoystickGetDeviceInstanceID(i) == jid[which]) { SDL_JoystickDetachVirtual(i); break; } jid[which] = -1; cur[which] = 0; }
    if (want && jid[which] < 0) {
        SDL_VirtualJoystickDesc d; SDL_zero(d); d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION; d.type = plain ? SDL_JOYSTICK_TYPE_UNKNOWN : SDL_JOYSTICK_TYPE_GAMECONTROLLER;
        d.naxes = plain ? 4 : SDL_CONTROLLER_AXIS_MAX; d.nbuttons = plain ? 12 : SDL_CONTROLLER_BUTTON_MAX; d.nhats = plain ? 1 : 0; d.vendor_id = (Uint16)vid; d.product_id = (Uint16)pid; d.name = plain ? "Plain test joystick" : "Test pad";
        d.Rumble = [](void*, Uint16 lo, Uint16 hi) -> int { if (FILE* w = fopen("Z:\\tmp\\fakerumble.txt", "a")) { fprintf(w, "%u %u\n", lo, hi); fclose(w); } return 0; };
        int idx = SDL_JoystickAttachVirtualEx(&d); if (idx >= 0) { jid[which] = SDL_JoystickGetDeviceInstanceID(idx); cur[which] = want; }
    }
    if (jid[which] < 0) return;
    SDL_Joystick* j = SDL_JoystickFromInstanceID(jid[which]); if (!j) return;
    int nb = SDL_JoystickNumButtons(j); for (int i = 0; i < nb; i++) SDL_JoystickSetVirtualButton(j, i, (b >> i) & 1);
    int na = SDL_JoystickNumAxes(j); for (int i = 0; i < na; i++) SDL_JoystickSetVirtualAxis(j, i, (Sint16)ax[i]);
    if (plain) SDL_JoystickSetVirtualHat(j, 0, (Uint8)(b >> 12 & 15));   // bits 12-15: hat up, right, down, left
}
#endif
#ifdef DIAG
// Test builds: up to four virtual Xbox pads, driven by "vpad N buttons lx ly rx ry ms" in ibcmd.txt (XInput button bits,
// sticks -32767..32767 with up positive), so split screen can be tried with pads that take the same path as real ones.
static volatile LONG s_vpWant; static struct { volatile LONG b; volatile LONG ax[4]; volatile LONG until; } s_vp[4]; static int s_vpJid[4] = { -1, -1, -1, -1 };
void PadVirtual(int n, unsigned b, int lx, int ly, int rx, int ry, DWORD ms) {
    if (n < 1 || n > 4) return; auto& v = s_vp[n - 1];
    static const WORD xbits[15] = { 0x1000, 0x2000, 0x4000, 0x8000, 0x20, 0, 0x10, 0x40, 0x80, 0x100, 0x200, 1, 2, 4, 8 };   // SDL button order
    LONG m = 0; for (int i = 0; i < 15; i++) if (xbits[i] & b) m |= 1 << i;
    v.b = m; v.ax[0] = lx; v.ax[1] = -ly; v.ax[2] = rx; v.ax[3] = -ry; v.until = (LONG)(GetTickCount() + ms);
    if (n > s_vpWant) InterlockedExchange(&s_vpWant, n);
    Log("virtual pad %d: buttons %04x left %d,%d right %d,%d for %lu ms", n, b, lx, ly, rx, ry, (unsigned long)ms);
}
int PadVirtualId(int n) { return n >= 1 && n <= 4 ? s_vpJid[n - 1] : -1; }
static void VirtualPads() {
    LONG want = s_vpWant; DWORD now = GetTickCount();
    for (int k = 0; k < want && k < 4; k++) {
        if (s_vpJid[k] < 0) {
            SDL_VirtualJoystickDesc d; SDL_zero(d); d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION; d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
            d.naxes = SDL_CONTROLLER_AXIS_MAX; d.nbuttons = SDL_CONTROLLER_BUTTON_MAX; d.vendor_id = 0x045e; d.product_id = 0x028e;
            static char nm[4][24]; snprintf(nm[k], sizeof nm[k], "Test pad %d", k + 1); d.name = nm[k];
            int idx = SDL_JoystickAttachVirtualEx(&d); if (idx < 0) continue; s_vpJid[k] = SDL_JoystickGetDeviceInstanceID(idx);
        }
        SDL_Joystick* j = SDL_JoystickFromInstanceID(s_vpJid[k]); if (!j) continue;
        bool on = (LONG)(now - (DWORD)s_vp[k].until) < 0;
        for (int i = 0; i < 15; i++) SDL_JoystickSetVirtualButton(j, i, on && (s_vp[k].b >> i & 1));
        for (int i = 0; i < 4; i++) SDL_JoystickSetVirtualAxis(j, i, (Sint16)(on ? s_vp[k].ax[i] : 0));
    }
}
#endif
static DWORD WINAPI PadThread(void*) {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");   // there is no SDL window; the game decides what to do with input
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");                  // Xbox pads through XInput, everything else through HID or DirectInput
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1"); SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "1");   // Nintendo pads: the button marked A is A
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    if (SDL_Init(SDL_INIT_GAMECONTROLLER) != 0) { Log("Controller library could not start (%s): Xbox pads only", SDL_GetError()); InterlockedExchange(&s_state, -1); return 0; }
    static uint8_t raw[PADMAP_RAW + 64];
    size_t n = InflateZ(kPadMap, sizeof kPadMap, raw, sizeof raw); int added = n ? SDL_GameControllerAddMappingsFromRW(SDL_RWFromConstMem(raw, (int)n), 1) : -1;
    char user[MAX_PATH]; snprintf(user, sizeof user, "%s\\gamecontrollerdb.txt", ModDir()); int mine = GetFileAttributesA(user) != INVALID_FILE_ATTRIBUTES ? SDL_GameControllerAddMappingsFromFile(user) : 0;
    Log("Controllers: SDL %d.%d.%d with %d community button maps%s", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_PATCHLEVEL, added, mine > 0 ? " and your gamecontrollerdb.txt" : "");
    SDL_Event e; while (SDL_PollEvent(&e)) if (e.type == SDL_JOYDEVICEADDED) Open(e.jdevice.which);   // pads already plugged in, before the game looks
    InterlockedExchange(&s_state, 1);
    for (;;) {
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_JOYDEVICEADDED) Open(e.jdevice.which);
            else if (e.type == SDL_JOYDEVICEREMOVED) Close(e.jdevice.which);
        }
#ifdef BENCH
        FakePad(0); FakePad(1);
#endif
#ifdef DIAG
        VirtualPads();
#endif
        DWORD now = GetTickCount(); XPad all; memset(&all, 0, sizeof all); bool any = false;
        for (int i = 0; i < kMax; i++) {
            Slot& s = s_slot[i]; if (!s.js) continue;
            XPad p; Read(s, p);
            SplitPadSeen(s.id, s.kind, s.name, &p);               // split screen's join screen sees every controller
            int owner = SplitPadOwner(s.id);                       // -1: no split screen; else whose controller it is
            if (owner >= 2) {                                      // another player's: to that player's copy, with its rumble
                SplitPadOut(owner, s.kind, &p); WORD lo = 0, hi = 0; SplitRumbleFor(owner, &lo, &hi); LONG v = (LONG)lo << 16 | hi;
                if (v != s.otherVib || (v && now - s.otherAt > 1000)) { s.otherVib = v; s.otherAt = now;
                    if (s.gc) SDL_GameControllerRumble(s.gc, lo, hi, 2000); else SDL_JoystickRumble(s.js, lo, hi, 2000); }
                s.pad = p; continue;
            }
            if (owner == 0) { s.pad = p; continue; }                // nobody's in this split screen
            any = true;
            if (memcmp(&p, &s.pad, sizeof p)) {
                if (Active(s.pad, p)) { if (s_last != i) { if (s_last >= 0 && s_slot[s_last].js) RumbleOff(s_slot[s_last]); s_last = i; s.vibSent = s_vibSeq - 1; }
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
                s.vibSent = seq; s.vibAt = now;
                if (s.gc) SDL_GameControllerRumble(s.gc, s_vib.low, s_vib.high, 2000); else SDL_JoystickRumble(s.js, s_vib.low, s_vib.high, 2000);
            } }
        Sleep(1);
    }
}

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

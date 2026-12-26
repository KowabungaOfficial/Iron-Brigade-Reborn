// Button icons. The PC version draws its gamepad prompts from the PC_Keys picture set (Xbox buttons). The set made for
// the PlayStation 3 version is still in the game's data (UI/Flash/PS3_ControllerIcons). Whenever the game fetches one of
// its Xbox pictures, the matching PlayStation picture is fetched too, and while a PlayStation pad is the one in use the
// PlayStation picture is drawn in its place. Keyboard prompts are the game's own and are left alone.
// September 2015 build only (addresses below are that build's).
#include "common.h"
#include <string.h>
#include <d3d9.h>

struct Pair { uint8_t* pc; uint8_t* ps; int make; void* made; };   // the game's texture resources (ps: null when made here)
// resource -> the game's texture -> its Direct3D texture (read each time: the game may rebuild textures after a mode change)
static void* D3D(uint8_t* res) { uint8_t* t = res ? *(uint8_t**)res : nullptr; return t ? *(void**)(t + 0x10) : nullptr; }
static Pair s_pair[64]; static volatile LONG s_n = 0;
extern "C" { uintptr_t t_lookup; void __cdecl OnIconLookup(const char* path, uint32_t handle); }
static uint8_t* (__stdcall *t_lock)(uint32_t index, void* type); static void* s_texType;

static uint32_t Lookup(const char* name) {           // the game's own "find resource by name": edi = name, esi = result
    uint32_t h = 0xfffffff0; uint32_t* out = &h;
    __asm__ volatile("call %2" : "+D"(name), "+S"(out) : "r"(t_lookup) : "eax", "ecx", "edx", "memory", "cc");
    return h;
}
static uint8_t* Lock(uint32_t h) { return (h & 1) ? t_lock(h >> 4, s_texType) : nullptr; }   // loads it if needed, and keeps it

// Other screens have Xbox letters drawn into their own pictures. Those get the matching PlayStation picture, or (make 1)
// a copy of themselves with the second letter turned into a 1: LB becomes L1, RB becomes R1.
struct Extra { const char* src; const char* ps; int make; };
static const Extra kExtra[] = {
    { "HUD3DSpace/btn_y", "BUTTON_Y", 0 },               // the Y shown over things in the world
    { "HUD3DSpace/A_Btn", "BUTTON_A", 0 }, { "HUD3DSpace/B_Btn", "BUTTON_B", 0 }, { "HUD3DSpace/X_Btn", "BUTTON_X", 0 }, { "HUD3DSpace/Y_Btn", "BUTTON_Y", 0 },      // "press to use" prompts
    { "MatchmakeLobbyHUD2/A_Btn", "BUTTON_A", 0 }, { "MatchmakeLobbyHUD2/B_Btn", "BUTTON_B", 0 }, { "MatchmakeLobbyHUD2/X_Btn", "BUTTON_X", 0 }, { "MatchmakeLobbyHUD2/Y_Btn", "BUTTON_Y", 0 },
    { "HowToPlay/icon_lb", "BUTTON_ShoulderLeft", 0 },
    { "HowToPlay/arrow_LB", nullptr, 1 }, { "HowToPlay/arrow_RB", nullptr, 1 },
    { "HUD/hud_dpad_LB", nullptr, 1 },                   // the weapon wheel in the HUD
};
static const char* PsName(const char* n) {
    static const char* same[] = { "BUTTON_A", "BUTTON_B", "BUTTON_X", "BUTTON_Y", "BUTTON_Start", "BUTTON_Back", "BUTTON_TriggerLeft",
        "BUTTON_TriggerRight", "BUTTON_ShoulderLeft", "BUTTON_ShoulderRight", "BUTTON_StickLeft", "BUTTON_StickRight", "BUTTON_ClickLeft",
        "BUTTON_ClickRight", "BUTTON_DPad", "BUTTON_DPadUp", "BUTTON_DPadDown", "BUTTON_DPadLeft", "BUTTON_DPadRight" };
    static const char* big[][2] = { { "BUTTON_A_64", "BUTTON_A" }, { "BUTTON_B_64", "BUTTON_B" }, { "BUTTON_X_64", "BUTTON_X" }, { "BUTTON_Y_64", "BUTTON_Y" },
        { "BUTTON_START_64", "BUTTON_Start" }, { "BUTTON_BACK_64", "BUTTON_Back" }, { "BUTTON_LT_64", "BUTTON_TriggerLeft" }, { "BUTTON_RT_64", "BUTTON_TriggerRight" },
        { "BUTTON_LB_64", "BUTTON_ShoulderLeft" }, { "BUTTON_RB_64", "BUTTON_ShoulderRight" }, { "BUTTON_L_64", "BUTTON_StickLeft" }, { "BUTTON_R_64", "BUTTON_StickRight" } };
    for (auto s : same) if (!_stricmp(n, s)) return s;
    for (auto& b : big) if (!_stricmp(n, b[0])) return b[1];
    return nullptr;
}
extern "C" void __cdecl OnIconLookup(const char* path, uint32_t handle) {
#ifdef BENCH
    static int seen = 0; if (seen++ < 40) Log("image lookup %s -> %08x", path ? path : "(null)", handle);
#endif
    static const char pre[] = "UI/Flash/"; if (!path || _strnicmp(path, pre, sizeof pre - 1) || !(handle & 1)) return;
    char rest[96]; strncpy(rest, path + sizeof pre - 1, sizeof rest - 1); rest[sizeof rest - 1] = 0; if (char* d = strrchr(rest, '.')) *d = 0;
    const char* ps = nullptr; int make = 0;
    if (!_strnicmp(rest, "pc_keys/", 8)) ps = PsName(rest + 8);
    else for (auto& e : kExtra) if (!_stricmp(rest, e.src)) { ps = e.ps; make = e.make; break; }
    if ((!ps && !make) || s_n >= (LONG)(sizeof s_pair / sizeof s_pair[0])) return;
    uint8_t* a = Lock(handle); for (LONG i = 0; i < s_n; i++) if (s_pair[i].pc == a) return;
    uint8_t* b = nullptr; char want[96] = "";
    if (ps) { snprintf(want, sizeof want, "UI/Flash/PS3_ControllerIcons/%s.dds", ps); b = Lock(Lookup(want)); }
    if (!a || (ps && !b)) { Log("Button icons: %s has no PlayStation picture", path); return; }
    s_pair[s_n].pc = a; s_pair[s_n].ps = b; s_pair[s_n].make = make; InterlockedIncrement(&s_n);
#ifdef BENCH
    Log("icon pair %ld: %s -> %s (textures %p %p)", s_n, path, make ? "relabelled copy" : want, D3D(a), D3D(b));
#endif
}
bool UsePsIcons() { return cfg.buttonIcons == 2 || (cfg.buttonIcons == 0 && g_padKind == kPadPlayStation); }
static void* s_from[64]; static void* s_to[64]; static int s_live = 0; static bool s_on = false;
void* Relabelled(IDirect3DDevice9* dev, void* src);   // below
void IconRefresh(void* dev) {                        // once per frame, on the render thread
    s_on = s_n && UsePsIcons(); if (!s_on) return;
    int n = 0;
    for (LONG i = 0, m = s_n; i < m; i++) {
        Pair& p = s_pair[i]; void* a = D3D(p.pc); if (!a) continue;
        if (p.make == 1 && !p.made) { p.made = Relabelled((IDirect3DDevice9*)dev, a); if (!p.made) p.make = -1; }
        void* b = p.make == 1 ? p.made : p.ps ? D3D(p.ps) : nullptr; if (b) { s_from[n] = a; s_to[n] = b; n++; }
    }
    s_live = n;
}

// ------------------------------------------------------------ LB -> L1
static void Dxt5(const uint8_t* blk, uint8_t out[16][4]) {
    uint8_t a0 = blk[0], a1 = blk[1], av[8] = { a0, a1 }; uint64_t ab = 0; for (int i = 0; i < 6; i++) ab |= (uint64_t)blk[2 + i] << (8 * i);
    if (a0 > a1) for (int i = 1; i < 7; i++) av[i + 1] = (uint8_t)((a0 * (7 - i) + a1 * i) / 7); else { for (int i = 1; i < 5; i++) av[i + 1] = (uint8_t)((a0 * (5 - i) + a1 * i) / 5); av[6] = 0; av[7] = 255; }
    uint16_t c[2] = { (uint16_t)(blk[8] | blk[9] << 8), (uint16_t)(blk[10] | blk[11] << 8) }; uint32_t idx = blk[12] | blk[13] << 8 | blk[14] << 16 | (uint32_t)blk[15] << 24;
    int rgb[4][3]; for (int k = 0; k < 2; k++) { rgb[k][0] = (c[k] >> 11 & 31) * 255 / 31; rgb[k][1] = (c[k] >> 5 & 63) * 255 / 63; rgb[k][2] = (c[k] & 31) * 255 / 31; }
    for (int j = 0; j < 3; j++) { rgb[2][j] = (2 * rgb[0][j] + rgb[1][j]) / 3; rgb[3][j] = (rgb[0][j] + 2 * rgb[1][j]) / 3; }
    for (int i = 0; i < 16; i++) { int k = idx >> (2 * i) & 3; out[i][0] = (uint8_t)rgb[k][0]; out[i][1] = (uint8_t)rgb[k][1]; out[i][2] = (uint8_t)rgb[k][2]; out[i][3] = av[ab >> (3 * i) & 7]; }
}
struct Box { int x0, y0, x1, y1, n; };
// Finds the two letters (white, side by side, inside the picture) and redraws the second one as a "1" with the same stroke.
static bool MakeOne(uint8_t* px, int w, int h) {
    static uint8_t lab[128 * 128]; static int stack[128 * 128]; if (w > 128 || h > 128) return false; memset(lab, 0, (size_t)w * h);
    auto white = [&](int i) { uint8_t* p = px + i * 4; return p[3] > 128 && p[0] > 170 && p[1] > 170 && p[2] > 170; };
    Box let[8]; int nl = 0, comp = 0;
    for (int i = 0; i < w * h; i++) {
        if (lab[i] || !white(i)) continue;
        if (++comp > 250) return false; Box b = { w, h, -1, -1, 0 }; int sp = 0; stack[sp++] = i; lab[i] = (uint8_t)comp;
        while (sp) { int k = stack[--sp], x = k % w, y = k / w; b.n++; if (x < b.x0) b.x0 = x; if (x > b.x1) b.x1 = x; if (y < b.y0) b.y0 = y; if (y > b.y1) b.y1 = y;
            const int nb[4] = { k - 1, k + 1, k - w, k + w }; const bool ok[4] = { x > 0, x < w - 1, y > 0, y < h - 1 };
            for (int q = 0; q < 4; q++) if (ok[q] && !lab[nb[q]] && white(nb[q])) { lab[nb[q]] = (uint8_t)comp; stack[sp++] = nb[q]; } }
        int bw = b.x1 - b.x0 + 1, bh = b.y1 - b.y0 + 1;
        if (bh >= h / 4 && bw < w * 2 / 5 && bw >= 2 && nl < 8) let[nl++] = b;      // letter-sized, not the outline
    }
    if (nl != 2) return false;
    if (let[0].x0 > let[1].x0) { Box t = let[0]; let[0] = let[1]; let[1] = t; }
    Box L = let[0], B = let[1]; int hgt = L.y1 - L.y0 + 1, mid = (L.y0 + L.y1) / 2;
    int sw = 99;                    // stroke width: the narrowest first run of ink over the letter's rows (L and R alike)
    for (int y = L.y0 + hgt / 5; y <= L.y1 - hgt / 10; y++) { int x = L.x0, r = 0; while (x <= L.x1 && !white(y * w + x)) x++; while (x <= L.x1 && white(y * w + x)) { r++; x++; } if (r > 0 && r < sw) sw = r; }
    if (sw == 99 || sw < 1) return false; (void)mid;
    int ink[4] = {}, n = 0; for (int y = L.y0; y <= L.y1; y++) for (int x = L.x0; x <= L.x1; x++) if (white(y * w + x)) { uint8_t* p = px + (y * w + x) * 4; for (int j = 0; j < 4; j++) ink[j] += p[j]; n++; }
    int bg[4] = {}, m = 0;
    for (int y = B.y0 - 2; y <= B.y1 + 2; y++) for (int x = B.x0 - 2; x <= B.x1 + 2; x++) { if (x < 0 || y < 0 || x >= w || y >= h) continue; uint8_t* p = px + (y * w + x) * 4; if (p[3] > 200 && p[0] + p[1] + p[2] < 300) { for (int j = 0; j < 4; j++) bg[j] += p[j]; m++; } }
    if (!n || !m) return false;
    for (int y = B.y0 - 1; y <= B.y1 + 1; y++) for (int x = B.x0 - 1; x <= B.x1 + 1; x++) { if (x < 0 || y < 0 || x >= w || y >= h) continue; uint8_t* p = px + (y * w + x) * 4; for (int j = 0; j < 4; j++) p[j] = (uint8_t)(bg[j] / m); }
    auto put = [&](int x, int y) { if (x < 0 || y < 0 || x >= w || y >= h) return; uint8_t* p = px + (y * w + x) * 4; for (int j = 0; j < 4; j++) p[j] = (uint8_t)(ink[j] / n); };
    int cx = (B.x0 + B.x1 + 1) / 2, left = cx - sw / 2 + (sw > 2 ? 1 : 0);
    for (int y = L.y0; y < L.y0 + hgt; y++) for (int x = left; x < left + sw; x++) put(x, y);         // the stem
    int f = sw + 1, t = sw > 2 ? sw - 1 : 2;                                                          // the flag, down to the left
    for (int k = 0; k < f; k++) for (int x = left - k - t; x < left - k; x++) put(x, L.y0 + k);
    return true;
}
void* Relabelled(IDirect3DDevice9* dev, void* src) {
    auto* s = (IDirect3DTexture9*)src; D3DSURFACE_DESC d = {}; D3DLOCKED_RECT r = {};
    if (!dev || !s || FAILED(s->GetLevelDesc(0, &d)) || d.Width > 128 || d.Height > 128 || (d.Format != D3DFMT_DXT5 && d.Format != D3DFMT_A8R8G8B8)) return nullptr;
    static uint8_t px[128 * 128 * 4]; int w = d.Width, h = d.Height;
    if (FAILED(s->LockRect(0, &r, nullptr, D3DLOCK_READONLY))) return nullptr;
    if (d.Format == D3DFMT_DXT5) {
        for (int by = 0; by < (h + 3) / 4; by++) for (int bx = 0; bx < (w + 3) / 4; bx++) {
            uint8_t o[16][4]; Dxt5((uint8_t*)r.pBits + by * r.Pitch + bx * 16, o);
            for (int i = 0; i < 16; i++) { int x = bx * 4 + i % 4, y = by * 4 + i / 4; if (x < w && y < h) { uint8_t* p = px + (y * w + x) * 4; p[0] = o[i][0]; p[1] = o[i][1]; p[2] = o[i][2]; p[3] = o[i][3]; } }
        }
    } else for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { uint8_t* q = (uint8_t*)r.pBits + y * r.Pitch + x * 4; uint8_t* p = px + (y * w + x) * 4; p[0] = q[2]; p[1] = q[1]; p[2] = q[0]; p[3] = q[3]; }
    s->UnlockRect(0);
    if (!MakeOne(px, w, h)) { Log("Button icons: could not relabel a %dx%d picture", w, h); return nullptr; }
#ifdef BENCH
    { static int k = 0; char fn[64]; snprintf(fn, sizeof fn, "Z:\\tmp\\made_%d_%dx%d.rgba", k++, w, h); if (FILE* f = fopen(fn, "wb")) { fwrite(px, 4, (size_t)w * h, f); fclose(f); } }
#endif
    IDirect3DTexture9* t = nullptr; if (FAILED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr)) || !t) return nullptr;
    if (FAILED(t->LockRect(0, &r, nullptr, 0))) { t->Release(); return nullptr; }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { uint8_t* q = (uint8_t*)r.pBits + y * r.Pitch + x * 4; uint8_t* p = px + (y * w + x) * 4; q[0] = p[2]; q[1] = p[1]; q[2] = p[0]; q[3] = p[3]; }
    t->UnlockRect(0); return t;
}
void* IconSwap(void* tex) {                          // Direct3D SetTexture: same picture, other controller
    if (!s_on || !tex) return tex;
    for (int i = 0; i < s_live; i++) if (s_from[i] == tex) return s_to[i];
    return tex;
}
int IconCount() { return (int)s_n; }
void* GameTexture(const char* name) { return t_lookup ? D3D(Lock(Lookup(name))) : nullptr; }   // by resource name, e.g. UI/Flash/HUD/hud_dpad_LB.dds

#define NAKED extern "C" __attribute__((naked)) void
// Replaces "call find-resource" where the game turns a Flash picture name into a texture: same call, then OnIconLookup.
NAKED Stub_IconLookup() { __asm__(
    "call dword ptr [_t_lookup]\n pushad\n push dword ptr [esi]\n push edi\n call _OnIconLookup\n add esp, 8\n popad\n ret\n"); }

void InstallIcons(HMODULE) {
    const uintptr_t at = 0x8897e5 + g_delta, fn = 0x40ed60 + g_delta; uint8_t* p = (uint8_t*)at;
    if (p[0] != 0xe8 || (uintptr_t)(p + 5) + *(int32_t*)(p + 1) != fn || *(uint32_t*)(0x8897b8 + g_delta) != 0xc1b808 + g_delta) { Log("Button icons: unavailable"); return; }
    t_lookup = fn; t_lock = (decltype(t_lock))(0x8936b0 + g_delta); s_texType = (void*)(0xcbc778 + g_delta);
    uint8_t b[5] = { 0xe8 }; *(int32_t*)(b + 1) = (int32_t)((uintptr_t)Stub_IconLookup - (at + 5));
    DWORD old; VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old); memcpy(p, b, 5); VirtualProtect(p, 5, old, &old); FlushInstructionCache(GetCurrentProcess(), p, 5);
}

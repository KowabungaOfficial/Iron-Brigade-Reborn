#include "common.h"
#include <d3d9.h>
#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "taa.h"
#include "smooth.h"

typedef HRESULT (WINAPI *CreateDevice_t)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
typedef HRESULT (WINAPI *Reset_t)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
typedef HRESULT (WINAPI *Present_t)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef HRESULT (WINAPI *SetSamplerState_t)(IDirect3DDevice9*, DWORD, D3DSAMPLERSTATETYPE, DWORD);
static CreateDevice_t o_CreateDevice; static Reset_t o_Reset; static Present_t o_Present; static SetSamplerState_t o_SetSamplerState;
typedef HRESULT (WINAPI *CreateShader_t)(IDirect3DDevice9*, const DWORD*, void**);
static CreateShader_t o_CreateVS, o_CreatePS;
typedef HRESULT (WINAPI *SetPS_t)(IDirect3DDevice9*, IDirect3DPixelShader9*);
typedef HRESULT (WINAPI *SetVS_t)(IDirect3DDevice9*, IDirect3DVertexShader9*);
typedef HRESULT (WINAPI *DrawP_t)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT);
typedef HRESULT (WINAPI *DrawIP_t)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
typedef HRESULT (WINAPI *DrawPUP_t)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT);
typedef HRESULT (WINAPI *DrawIPUP_t)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*, D3DFORMAT, const void*, UINT);
static SetPS_t o_SetPS; static SetVS_t o_SetVS; static DrawP_t o_DrawP; static DrawIP_t o_DrawIP; static DrawPUP_t o_DrawPUP; static DrawIPUP_t o_DrawIPUP;

static HWND s_hwnd; static WNDPROC o_WndProc;
// Windows' d3d9.dll keeps each device's function table inside the device and writes it afresh after a display reset (a
// few frames later, not during the reset itself), which takes the hooks below out. HookDevice puts them back: after
// every reset, and from the game's main loop on every pass. s_dev is the game's device; the game creates one and keeps
// it until it quits, and the main loop has stopped by the time it is released.
static IDirect3DDevice9* volatile s_dev;
static void* s_real[128];                   // Direct3D's own function behind each hooked slot
static int s_depth[128];                    // a hook already running on this call path: a hook installed by another
                                            // program after ours that calls ours again then reaches Direct3D directly
struct Reentry { int i; bool again; Reentry(int k) : i(k) { again = ++s_depth[k] > 1; } ~Reentry() { --s_depth[i]; } };
static volatile LONG s_resync = 0;          // hooks were put back: re-read the sampler states the game set meanwhile
static void HookDevice(IDirect3DDevice9* d);
static CRITICAL_SECTION s_cs;
static bool s_ui = false, s_open = false, s_dirty = false;
static UINT s_w = 0, s_h = 0, s_maxAniso = 1;
static volatile LONG s_openFlag = 0;
#ifdef BENCH
static volatile LONG b_skip = 0; static LONG b_draws = 0, b_prims = 0, b_statN = 0, b_statLeft = 0; static double b_sumD = 0, b_sumP = 0;
volatile LONG b_texLog = 0; char b_dumpReq[1024]; volatile LONG b_dumpPending = 0;
static void BenchDump() {    // "texdump NAME [NAME...]": raw level-0 data of each texture to Z:\tmp\tex_<n>.bin (w h fmt pitch, then rows)
    if (!b_dumpPending) return; char req[1024]; strcpy(req, b_dumpReq); InterlockedExchange(&b_dumpPending, 0); int n = 0;
    for (char* t = strtok(req, " "); t; t = strtok(nullptr, " "), n++) {
        auto* tex = (IDirect3DTexture9*)GameTexture(t); D3DSURFACE_DESC d = {}; D3DLOCKED_RECT r = {}; if (!tex || FAILED(tex->GetLevelDesc(0, &d))) { Log("texdump %s: not found", t); continue; }
        if (FAILED(tex->LockRect(0, &r, nullptr, D3DLOCK_READONLY))) { Log("texdump %s: lock failed", t); continue; }
        char fn[64]; snprintf(fn, sizeof fn, "Z:\\tmp\\tex_%d.bin", n); FILE* f = fopen(fn, "wb"); bool dxt = d.Format == D3DFMT_DXT1 || d.Format == D3DFMT_DXT5 || d.Format == D3DFMT_DXT3;
        UINT rows = dxt ? (d.Height + 3) / 4 : d.Height; uint32_t h4[4] = { d.Width, d.Height, (uint32_t)d.Format, (uint32_t)r.Pitch }; if (f) { fwrite(h4, 4, 4, f); for (UINT y = 0; y < rows; y++) fwrite((char*)r.pBits + y * r.Pitch, 1, r.Pitch, f); fclose(f); }
        tex->UnlockRect(0); Log("texdump %s: %ux%u fmt %d -> tex_%d.bin", t, d.Width, d.Height, (int)d.Format, n);
    }
}
void BenchStats(int n) { b_sumD = b_sumP = 0; b_statN = n; InterlockedExchange(&b_statLeft, n); }
#endif
float g_fps = 0, g_tps = 0;
bool OverlayOpen() { return s_openFlag != 0; }
bool InputBlocked() { return s_openFlag != 0 || SplitJoinOpen() || UpdateOpen(); }

bool WritePtr(void** slot, void* value) {
    if (*slot == value) return false;
    DWORD old; if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return false;
    *slot = value; VirtualProtect(slot, sizeof(void*), old, &old); return true;
}

// ------------------------------------------------------------ input (main thread) -> queue -> UI (render thread)
struct Ev { UINT m; WPARAM w; LPARAM l; };
static Ev s_q[256]; static int s_qn = 0;
static void Push(UINT m, WPARAM w, LPARAM l) { if (s_qn < 256) s_q[s_qn++] = { m, w, l }; }
static void SetOpen(bool o) {
    if (o == s_open) return;
    s_open = o; InterlockedExchange(&s_openFlag, o);
    if (!o && s_dirty) { s_dirty = false; SaveSettings(); InterlockedExchange(&g_requestSaveOptions, 1); }
}
static LRESULT CALLBACK Hook_WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    bool keyMsg = m == WM_KEYDOWN || m == WM_SYSKEYDOWN || m == WM_KEYUP || m == WM_SYSKEYUP;
    if (!s_hwnd || h != s_hwnd) return CallWindowProcA(o_WndProc, h, m, w, l);      // before the display is ready the mod has nothing to do here
#ifdef DIAG
    if (m == WM_DESTROY) { extern void DiagQuitWatch(); DiagQuitWatch(); }
#endif
    if (m == WM_DESTROY) PadsQuiet();
    if (m == WM_DESTROY) s_dev = nullptr;          // the game is closing: stop looking at its device
    if (m == WM_SIZE && LOWORD(l) && HIWORD(l)) { extern void WindowSizeSeen(int, int); WindowSizeSeen(LOWORD(l), HIWORD(l)); }
#ifdef BENCH
    if (m == WM_KEYDOWN && w == VK_F12) { b_skip = b_skip == 2 ? 0 : 2; Log("interface only %d", (int)b_skip); return 0; }
    if (m == WM_KEYDOWN && w == VK_F11) { b_skip = !b_skip; Log("draw calls %s", b_skip ? "skipped" : "on"); return 0; }
#endif
    if (keyMsg && (int)w == cfg.menuKey) {
        if ((m == WM_KEYDOWN || m == WM_SYSKEYDOWN) && !(l & 0x40000000)) { EnterCriticalSection(&s_cs); SetOpen(!s_open); LeaveCriticalSection(&s_cs); }
        return 0;
    }
    if (!s_open && UpdateMessage(h, m, w, l)) return 0;                           // the question about an update
    if (!s_open && !SplitGuest() && SplitInputMessage(h, m, w, l)) return 0;     // split screen: the join screen, or another player's keys
    if (m == WM_KILLFOCUS || m == WM_ACTIVATEAPP) return CallWindowProcA(o_WndProc, h, m, w, l);
    if (OverlayOpen()) {
        if (m == WM_KEYDOWN && w == VK_ESCAPE) { EnterCriticalSection(&s_cs); SetOpen(false); LeaveCriticalSection(&s_cs); return 0; }
        bool mouse = m >= WM_MOUSEFIRST && m <= WM_MOUSELAST;
        if (mouse || m == WM_KEYDOWN || m == WM_KEYUP || m == WM_CHAR) {
            EnterCriticalSection(&s_cs); Push(m, w, l); LeaveCriticalSection(&s_cs);
            // Releases still reach the game, otherwise a held button would stick.
            if (m != WM_KEYUP && m != WM_LBUTTONUP && m != WM_RBUTTONUP && m != WM_MBUTTONUP) return 0;
        }
    }
    return CallWindowProcA(o_WndProc, h, m, w, l);
}
// The mod's window procedure goes straight above the game's own, when the game registers its window class. Up to 3.5.5
// it was put on top of whatever was there once the Direct3D device existed. In fullscreen that is DXVK's: it puts its own
// procedure on the window, and takes it off again when the game leaves fullscreen. It cannot take it off from under
// another one, so it stayed, no longer knew the game's procedure behind it and passed everything to Windows' default
// one. The game then got no more window messages: Enter, Esc and mouse clicks did nothing in its menus (those come
// from messages; walking and buttons come from DirectInput), and when its window closed the game never heard of it and
// ran on, with its sound, without a window. Anything put on the window now goes on top of the mod's and comes off cleanly.
typedef ATOM (WINAPI* RegisterClassA_t)(const WNDCLASSA*); static RegisterClassA_t o_RegisterClassA;
static ATOM WINAPI Hook_RegisterClassA(const WNDCLASSA* c) {
    if (!c || o_WndProc || !c->lpfnWndProc) return o_RegisterClassA(c);
    WNDCLASSA mine = *c; o_WndProc = c->lpfnWndProc; mine.lpfnWndProc = Hook_WndProc; return o_RegisterClassA(&mine);
}
void InstallWindow(HMODULE exe) {
    InitializeCriticalSection(&s_cs);
    if (!HookImport(exe, "user32.dll", "RegisterClassA", (void*)Hook_RegisterClassA, (void**)&o_RegisterClassA)) Log("Window messages: hooked once the display is ready");
}
static ImGuiKey MapKey(WPARAM w) {
    switch (w) { case VK_TAB: return ImGuiKey_Tab; case VK_LEFT: return ImGuiKey_LeftArrow; case VK_RIGHT: return ImGuiKey_RightArrow;
        case VK_UP: return ImGuiKey_UpArrow; case VK_DOWN: return ImGuiKey_DownArrow; case VK_RETURN: return ImGuiKey_Enter;
        case VK_SPACE: return ImGuiKey_Space; case VK_PRIOR: return ImGuiKey_PageUp; case VK_NEXT: return ImGuiKey_PageDown; }
    return ImGuiKey_None;
}
static void DrainInput() {
    ImGuiIO& io = ImGui::GetIO(); RECT r = { 0, 0, (LONG)s_w, (LONG)s_h }; if (s_hwnd) GetClientRect(s_hwnd, &r);
    float sx = r.right > 0 ? (float)s_w / r.right : 1, sy = r.bottom > 0 ? (float)s_h / r.bottom : 1;
    for (int i = 0; i < s_qn; i++) { const Ev& e = s_q[i];
        if (e.m >= WM_MOUSEFIRST && e.m <= WM_MOUSELAST && e.m != WM_MOUSEWHEEL) io.AddMousePosEvent((short)LOWORD(e.l) * sx, (short)HIWORD(e.l) * sy);
        switch (e.m) {
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: io.AddMouseButtonEvent(0, true); break;  case WM_LBUTTONUP: io.AddMouseButtonEvent(0, false); break;
        case WM_RBUTTONDOWN: io.AddMouseButtonEvent(1, true); break;  case WM_RBUTTONUP: io.AddMouseButtonEvent(1, false); break;
        case WM_MOUSEWHEEL: io.AddMouseWheelEvent(0, (short)HIWORD(e.w) / 120.0f); break;
        case WM_KEYDOWN: case WM_KEYUP: { ImGuiKey k = MapKey(e.w); if (k != ImGuiKey_None) io.AddKeyEvent(k, e.m == WM_KEYDOWN); } break;
        case WM_CHAR: if (e.w > 0 && e.w < 0x10000) io.AddInputCharacterUTF16((ImWchar16)e.w); break; }
    }
    s_qn = 0;
}

// ------------------------------------------------------------ anisotropic filtering
// The game uses anisotropic filtering sparingly (mostly 2x, and not on terrain). Send the chosen level for every smoothly
// filtered texture that has mip levels, which means world surfaces. Screen-sized buffers have a single level and are left
// alone, otherwise the whole picture would soften. 0 = leave everything as the game set it.
static DWORD s_min[16], s_mip[16], s_an[16]; static bool s_chain[16]; static int s_afLive = -1;
static void ResetSamplers() { for (int i = 0; i < 16; i++) { s_min[i] = D3DTEXF_POINT; s_mip[i] = D3DTEXF_NONE; s_an[i] = 1; s_chain[i] = false; } s_afLive = -1; }
static int AfLevel() { int a = cfg.anisotropy; if (a > (int)s_maxAniso) a = s_maxAniso; return a < 2 ? 0 : a; }
static void SendAniso(IDirect3DDevice9* d, DWORD s) {
    bool force = AfLevel() && s_chain[s] && s_mip[s] != D3DTEXF_NONE && (s_min[s] == D3DTEXF_LINEAR || s_min[s] == D3DTEXF_ANISOTROPIC);
    o_SetSamplerState(d, s, D3DSAMP_MAXANISOTROPY, force ? AfLevel() : s_an[s]);
    o_SetSamplerState(d, s, D3DSAMP_MINFILTER, force ? (DWORD)D3DTEXF_ANISOTROPIC : s_min[s]);
}
static HRESULT WINAPI Hook_SetSamplerState(IDirect3DDevice9* d, DWORD s, D3DSAMPLERSTATETYPE t, DWORD v) {
    Reentry r(69); if (r.again) return ((SetSamplerState_t)s_real[69])(d, s, t, v);
    if (s >= 16 || (t != D3DSAMP_MINFILTER && t != D3DSAMP_MIPFILTER && t != D3DSAMP_MAXANISOTROPY)) return o_SetSamplerState(d, s, t, v);
    if (t == D3DSAMP_MINFILTER) s_min[s] = v; else if (t == D3DSAMP_MAXANISOTROPY) s_an[s] = v; else { s_mip[s] = v; o_SetSamplerState(d, s, t, v); }
    SendAniso(d, s); return D3D_OK;
}
typedef HRESULT (WINAPI *SetTexture_t)(IDirect3DDevice9*, DWORD, IDirect3DBaseTexture9*); static SetTexture_t o_SetTexture;
static HRESULT WINAPI Hook_SetTexture(IDirect3DDevice9* d, DWORD s, IDirect3DBaseTexture9* t) {
    Reentry r(65); if (r.again) return ((SetTexture_t)s_real[65])(d, s, t);
#ifdef BENCH
    if (b_texLog > 0 && t) { static void* seen[512]; static int ns = 0; int k = 0; while (k < ns && seen[k] != t) k++; if (k == ns && ns < 512) { seen[ns++] = t; b_texLog--; IDirect3DTexture9* x = nullptr; D3DSURFACE_DESC sd = {}; if (SUCCEEDED(t->QueryInterface(IID_IDirect3DTexture9, (void**)&x)) && x) { x->GetLevelDesc(0, &sd); x->Release(); } Log("tex stage %lu %p %ux%u fmt %d", s, t, sd.Width, sd.Height, (int)sd.Format); } }
#endif
    if (s == 0) t = (IDirect3DBaseTexture9*)IconSwap(t);     // PlayStation button pictures while a PlayStation pad is in use
    HRESULT h = o_SetTexture(d, s, t);
    if (s < 16 && t) { bool c = t->GetLevelCount() > 1; if (c != s_chain[s]) { s_chain[s] = c; SendAniso(d, s); } }
    return h;
}
// After a gap with the hook out, the game may have set filters that the cache above does not know about. Read them back,
// except where the device still holds what SendAniso put there.
static void ResyncSamplers(IDirect3DDevice9* d) {
    const int af = AfLevel();
    for (DWORD s = 0; s < 16; s++) {
        bool force = af && s_chain[s] && s_mip[s] != D3DTEXF_NONE && (s_min[s] == D3DTEXF_LINEAR || s_min[s] == D3DTEXF_ANISOTROPIC);
        DWORD mn = 0, mp = 0, an = 0; IDirect3DBaseTexture9* t = nullptr;
        if (FAILED(d->GetSamplerState(s, D3DSAMP_MINFILTER, &mn)) || FAILED(d->GetSamplerState(s, D3DSAMP_MIPFILTER, &mp)) ||
            FAILED(d->GetSamplerState(s, D3DSAMP_MAXANISOTROPY, &an))) continue;
        if (mn != (force ? (DWORD)D3DTEXF_ANISOTROPIC : s_min[s])) s_min[s] = mn;
        if (an != (force ? (DWORD)af : s_an[s])) s_an[s] = an;
        s_mip[s] = mp;
        if (SUCCEEDED(d->GetTexture(s, &t))) { s_chain[s] = t && t->GetLevelCount() > 1; if (t) t->Release(); }
    }
    s_afLive = -1;
}
static void RefreshAf(IDirect3DDevice9* d) {
    if (s_resync && InterlockedExchange(&s_resync, 0)) ResyncSamplers(d);
    if (s_afLive == AfLevel()) return;
    s_afLive = AfLevel(); for (DWORD i = 0; i < 16; i++) SendAniso(d, i);
}

#ifdef BENCH   // test builds only: F11 skips the draw calls, so the game's own CPU cost can be measured without a GPU
typedef HRESULT (WINAPI *D81)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT); static D81 o81;
typedef HRESULT (WINAPI *D82)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT); static D82 o82;
typedef HRESULT (WINAPI *D83)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT); static D83 o83;
volatile LONG b_afReq = 0;
static void BenchAf(IDirect3DDevice9* d) {
    if (!b_afReq || !InterlockedExchange(&b_afReq, 0)) return; char s[600]; int o = snprintf(s, sizeof s, "samplers (min/mip/aniso):");
    for (DWORD i = 0; i < 8; i++) { DWORD mn = 0, mp = 0, an = 0; d->GetSamplerState(i, D3DSAMP_MINFILTER, &mn); d->GetSamplerState(i, D3DSAMP_MIPFILTER, &mp); d->GetSamplerState(i, D3DSAMP_MAXANISOTROPY, &an); o += snprintf(s + o, sizeof s - o, " %lu/%lu/%lu", mn, mp, an); }
    Log("%s  (game asked: %lu %lu %lu %lu, level %d)", s, s_an[0], s_an[1], s_an[2], s_an[3], AfLevel());
}
static bool Skip(IDirect3DDevice9* d) { if (b_skip != 2) return b_skip != 0; IDirect3DSurface9 *a = nullptr, *b = nullptr; d->GetRenderTarget(0, &a); d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &b); if (a) a->Release(); if (b) b->Release(); return a != b; }
static LONG b_fd, b_fp;
static HRESULT WINAPI H81(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, UINT b) { b_draws++; b_fd++; b_fp += b; return Skip(d) ? D3D_OK : o81(d, t, a, b); }
static HRESULT WINAPI H82(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT a, UINT b, UINT c, UINT e, UINT f) { b_draws++; b_fd++; b_fp += f; return Skip(d) ? D3D_OK : o82(d, t, a, b, c, e, f); }
static HRESULT WINAPI H83(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, const void* b, UINT c) { b_draws++; b_fd++; b_fp += c; return Skip(d) ? D3D_OK : o83(d, t, a, b, c); }
typedef HRESULT (WINAPI *D23)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9**, HANDLE*); static D23 o23;
typedef HRESULT (WINAPI *D28)(IDirect3DDevice9*, UINT, UINT, D3DFORMAT, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9**, HANDLE*); static D28 o28;
typedef HRESULT (WINAPI *D29)(IDirect3DDevice9*, UINT, UINT, D3DFORMAT, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9**, HANDLE*); static D29 o29;
static void Stk(char* o, int n) {   // heuristic stack walk: words that point just after a call in the exe
    uintptr_t* sp = (uintptr_t*)__builtin_frame_address(0); int k = 0; o[0] = 0;
    for (int i = 0; i < 400 && k < n; i++) { uintptr_t v = sp[i]; if (v > 0x401000 && v < 0xb90000) { uint8_t* c = (uint8_t*)v; if (c[-5] == 0xE8 || (c[-6] == 0xFF && c[-5] == 0x15) || (c[-2] == 0xFF && (c[-1] & 0xF8) == 0xD0) || (c[-3] == 0xFF && (c[-2] & 0x38) == 0x10)) { k++; sprintf(o + strlen(o), " %x", (unsigned)v); } } } }
static HRESULT WINAPI H23(IDirect3DDevice9* d, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DTexture9** t, HANDLE* s) {
    if (u & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) { char st[200]; Stk(st, 10); Log("RTTEX %ux%u fmt %d usage %lx stk%s", w, h, (int)f, (unsigned long)u, st); }
    return o23(d, w, h, l, u, f, p, t, s); }
static HRESULT WINAPI H28(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE m, DWORD q, BOOL lk, IDirect3DSurface9** o, HANDLE* s) {
    Log("RTSURF %ux%u fmt %d ms %d ret %p", w, h, (int)f, (int)m, __builtin_return_address(0)); return o28(d, w, h, f, m, q, lk, o, s); }
static HRESULT WINAPI H29(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE m, DWORD q, BOOL lk, IDirect3DSurface9** o, HANDLE* s) {
    Log("DSSURF %ux%u fmt %d ms %d ret %p", w, h, (int)f, (int)m, __builtin_return_address(0)); return o29(d, w, h, f, m, q, lk, o, s); }
#endif

#ifdef DIAG   // diagnostic builds only: log the render targets the game makes, with who asked
typedef HRESULT (WINAPI *G23)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9**, HANDLE*); static G23 g23;
typedef HRESULT (WINAPI *G29)(IDirect3DDevice9*, UINT, UINT, D3DFORMAT, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9**, HANDLE*); static G29 g28, g29;
static void DStk(char* o, int n) {
    uintptr_t* sp = (uintptr_t*)__builtin_frame_address(0); int k = 0; o[0] = 0;
    uintptr_t top; __asm__("mov %0, fs:[4]" : "=r"(top));            // the thread's stack ends here
    for (int i = 0; i < 300 && k < n && (uintptr_t)(sp + i + 1) <= top; i++) { uintptr_t v = sp[i]; if (v > 0x401000 + g_delta && v < 0xb90000 + g_delta) { uint8_t* c = (uint8_t*)v; if (c[-5] == 0xE8 || (c[-6] == 0xFF && c[-5] == 0x15)) { k++; sprintf(o + strlen(o), " %x", (unsigned)(v - g_delta)); } } } }
static HRESULT WINAPI D23(IDirect3DDevice9* d, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DTexture9** t, HANDLE* s) {
    HRESULT r = g23(d, w, h, l, u, f, p, t, s);
    if (u & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) { char st[200]; DStk(st, 8); Log("RTTEX %ux%u fmt %d usage %lx -> %p stk%s", w, h, (int)f, (unsigned long)u, t ? *t : nullptr, st); }
    return r; }
static HRESULT WINAPI D28(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE m, DWORD q, BOOL lk, IDirect3DSurface9** o, HANDLE* s) {
    char st[200]; DStk(st, 8); Log("RTSURF %ux%u fmt %d ms %d stk%s", w, h, (int)f, (int)m, st); return g28(d, w, h, f, m, q, lk, o, s); }
static HRESULT WINAPI D29(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE m, DWORD q, BOOL lk, IDirect3DSurface9** o, HANDLE* s) {
    char st[200]; DStk(st, 8); Log("DSSURF %ux%u fmt %d ms %d stk%s", w, h, (int)f, (int)m, st); return g29(d, w, h, f, m, q, lk, o, s); }
#endif

// ------------------------------------------------------------ the panel
static void Tip(const char* t) { if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && ImGui::BeginTooltip()) { ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32); ImGui::TextUnformatted(t); ImGui::PopTextWrapPos(); ImGui::EndTooltip(); } }
static void Check(const char* n, int* v, const char* tip = nullptr) { bool b = *v != 0; if (ImGui::Checkbox(n, &b)) { *v = b; s_dirty = true; } if (tip) Tip(tip); }
static void Mult(const char* n, float* v, float lo, float hi, const char* tip) { float p = *v * 100; if (ImGui::SliderFloat(n, &p, lo * 100, hi * 100, "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) { *v = p / 100; s_dirty = true; } Tip(tip); }
// Options the game itself owns: a byte in the player's options.
static void Native(const char* n, int profileOff, const char* tip) {
    uint8_t* p = g_gfxPatched ? Profile() : nullptr; uint8_t* e = g_gfxPatched ? Engine() : nullptr;
    ImGui::BeginDisabled(!p || !e); bool b = p && p[profileOff];
    if (ImGui::Checkbox(n, &b) && p && e) { p[profileOff] = b; s_dirty = true; InterlockedExchange(&g_requestSaveOptions, 1); }   // the game applies it itself
    ImGui::EndDisabled(); Tip(tip);
}
static const char* GyroCalText(int state) {
    switch (state) {
    case kCalRunning: return "Calibrating the gyro: put the controller down and leave it still.";
    case kCalDone:    return "The gyro is calibrated.";
    case kCalMoved:   return "The gyro was not calibrated: the controller did not lie still.";
    case kCalNoGyro:  return "No controller with a gyro is connected.";
    } return nullptr;
}
static void DrawPanel() {
    ImGuiIO& io = ImGui::GetIO(); float em = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * .5f, io.DisplaySize.y * .5f), ImGuiCond_Appearing, ImVec2(.5f, .5f));
    ImGui::SetNextWindowSize(ImVec2(em * 34, io.DisplaySize.y * .84f < em * 42 ? io.DisplaySize.y * .84f : em * 42), ImGuiCond_Appearing);
    bool keep = true;
    if (ImGui::Begin("Iron Brigade Reborn", &keep, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::Text("%.0f fps drawn, %.0f game updates per second, %ux%u", g_fps, g_tps, s_w, s_h);
        if (g_status[0]) ImGui::TextColored(ImVec4(1, .6f, .3f, 1), "%s", g_status);
        if (ImGui::Button("Clean image")) { ApplyPreset(1); s_dirty = true; }
        Tip("Turns off depth of field and vignette.");
        ImGui::SameLine(); if (ImGui::Button("Original look")) { ApplyPreset(2); s_dirty = true; }
        Tip("Puts every effect and distance back to how the game shipped. Frame rate is left alone.");
        ImGui::SameLine(); if (ImGui::Button("Highest quality")) { ApplyPreset(3); s_dirty = true; }
        ImGui::PushItemWidth(em * 15);

        ImGui::SeparatorText("Frame rate");
        static const int rates[] = { 30, 60, 90, 120, 144, 165, 240 }; char cur[32]; snprintf(cur, sizeof cur, "%d%s", cfg.frameRate, cfg.frameRate == 30 ? " (original)" : "");
        if (ImGui::BeginCombo("Frame rate", cur)) { for (int r : rates) { char t[32]; snprintf(t, sizeof t, "%d%s", r, r == 30 ? " (original)" : ""); if (ImGui::Selectable(t, r == cfg.frameRate)) { cfg.frameRate = r; s_dirty = true; } } ImGui::EndCombo(); }
        Tip("Runs gameplay, animation, physics and camera at this rate. Match it to your monitor.");
        if (cfg.frameRate != g_ownRate) ImGui::TextColored(ImVec4(1, .8f, .3f, 1), "Restart the game to switch from %d to %d.", g_ownRate, cfg.frameRate);

        Native("VSync", 0x144, "Stops tearing. Works in fullscreen and in a borderless window.");
        Check("Show frame rate in the corner", &cfg.showFps);

        ImGui::SeparatorText("Display");
        { bool b = DisplayBorderless(); if (ImGui::Checkbox("Borderless window", &b)) DisplaySetBorderless(b); }
        Tip("A window without a frame that covers the whole screen, at your desktop resolution. Switching away from the game is instant. Turning it off goes back to fullscreen.");
        Check("HUD at screen edges", &cfg.hudEdges, "On a screen wider than 16:9 (ultrawide), the HUD's corner and side parts (weapons, health, emplacements, the ship's rank and pilot list, text chat) sit at the screen's edges. Off: they stay in the middle 16:9 part, as on a 16:9 screen. Menus are always shown whole in the middle.");
        static const char* ss[] = { "Off", "2x", "4x" }; int si = cfg.ssaa >= 4 ? 2 : cfg.ssaa >= 2 ? 1 : 0;
        if (ImGui::BeginCombo("Supersampling", ss[si])) { for (int i = 0; i < 3; i++) if (ImGui::Selectable(ss[i], i == si)) { cfg.ssaa = i == 2 ? 4 : i == 1 ? 2 : 1; s_dirty = true; } ImGui::EndCombo(); }
        Tip("The game's own anti-aliasing: draws the picture at a higher resolution and scales it down. 2x draws twice the pixels, 4x four times. Very sharp edges, but heavy at 4K.");
        if (cfg.ssaa > 1 && DisplaySsaaLive() < cfg.ssaa) ImGui::TextColored(ImVec4(1, .8f, .3f, 1), "Your graphics card allows %s at this resolution.", DisplaySsaaLive() > 1 ? "2x" : "no supersampling");
        { const ImVec4 warn(1, .8f, .3f, 1); int in = RendererInUse();
          ImGui::BeginDisabled(!cfg.vulkan && !RendererDxvkFound());
          Check("Vulkan (DXVK)", &cfg.vulkan, "Draws the game through DXVK, which runs Direct3D 9 on Vulkan, instead of Windows' own Direct3D 9. Frames can reach the screen more evenly, so it may look smoother, but it is slower with heavy supersampling and does not go above your monitor's refresh rate. On by default; off draws with Windows' own Direct3D 9. Takes effect the next time the game starts. If Vulkan cannot run on this PC, the game starts on Direct3D 9 by itself.");
          ImGui::EndDisabled();
          if (RendererRestartPending()) ImGui::TextColored(warn, "Restart the game to switch to %s.", cfg.vulkan ? "Vulkan" : "Direct3D 9");
          else if (cfg.vulkan && in != 1) ImGui::TextColored(warn, "Vulkan is on but not in use: %s", RendererProblem());
          else if (!cfg.vulkan && !RendererDxvkFound()) ImGui::TextDisabled("DXVK is not in the game folder (dxvk\\d3d9.dll).");
          else ImGui::TextDisabled("Drawing with %s now.", in == 1 ? "Vulkan (DXVK)" : in == 2 ? "the d3d9.dll in the game folder" : "Direct3D 9"); }

        ImGui::SeparatorText("Camera");
        uint8_t* p = g_gfxPatched ? Profile() : nullptr; float a = s_h ? (float)s_w / s_h : 16.f / 9; float h = p ? VerticalToHorizontal(*(float*)(p + 0x160), a) : 79;
        ImGui::BeginDisabled(!p);
        if (ImGui::SliderFloat("Field of view", &h, 60, 120, "%.0f degrees", ImGuiSliderFlags_AlwaysClamp) && p) { *(float*)(p + 0x160) = HorizontalToVertical(h, a); FovChosen(*(float*)(p + 0x160)); s_dirty = true; }
        if (ImGui::IsItemDeactivatedAfterEdit()) InterlockedExchange(&g_requestSaveOptions, 1);     // show the new view right away
        ImGui::SameLine(); if (ImGui::SmallButton("Default") && p) { *(float*)(p + 0x160) = 50.0f; FovChosen(50.0f); s_dirty = true; InterlockedExchange(&g_requestSaveOptions, 1); }
        ImGui::EndDisabled();

        ImGui::SeparatorText("Lens and screen effects");
        Check("Depth of field", &cfg.dof, "Blurs things that are out of focus.");
        Check("Vignette", &cfg.vignette, "Darkens the edges of the screen.");
        Check("Color grading", &cfg.colorGrade, "Per-level contrast, saturation and tint.");
        Native("Bloom", 0x15c, "Glow around bright areas."); Mult("Bloom strength", &cfg.bloomStrength, 0, 2, "100% is the original strength.");
        Check("Fog", &cfg.fog, "Distance and height fog. Turning it off can show the edge of the world.");
        Check("Smoke and dust", &cfg.smoke, "Smoke and dust clouds: smoke over fires, dust kicked up by the trench and by explosions. Fire, sparks and flashes stay.");
        ImGui::TextDisabled("This game has no motion blur, chromatic aberration or lens flares.");

        ImGui::SeparatorText("Edges and textures");
        Native("FXAA", 0x15b, "Smooths jagged edges, slightly softens the image. Less needed at 4K.");
        Check("TAA", &cfg.taa, "Temporal anti-aliasing: each frame is drawn a fraction of a pixel apart and blended with the frames before it, which smooths edges, shimmering grass and thin wires. Works together with FXAA and supersampling. Slightly softer in motion.");
        ImGui::BeginDisabled(!cfg.taa);
        if (ImGui::SliderInt("TAA sharpness", &cfg.taaSharp, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) s_dirty = true;
        ImGui::EndDisabled();
        Tip("Sharpens the TAA picture again, more where it is soft and less where edges already stand out. 0% leaves it as TAA makes it. The game's HUD and menus are not affected.");
        if (cfg.taa && TaaFailed()) ImGui::TextColored(ImVec4(1, .8f, .3f, 1), "TAA needs Windows' shader compiler (d3dcompiler_47.dll), which was not found.");
        static const int afs[] = { 0, 2, 4, 8, 16 }; char ac[24]; snprintf(ac, sizeof ac, cfg.anisotropy ? "%dx" : "Game default", cfg.anisotropy);
        if (ImGui::BeginCombo("Anisotropic filtering", ac)) { for (int v : afs) { char t[24]; snprintf(t, sizeof t, v ? "%dx" : "Game default", v); if (ImGui::Selectable(t, v == cfg.anisotropy)) { cfg.anisotropy = v; s_dirty = true; } } ImGui::EndCombo(); }
        Tip("Keeps surfaces sharp when seen at an angle. Subtle in this game, and nearly free on any graphics card.");

        ImGui::SeparatorText("Shadows and distance");
        Native("Shadows", 0x159, "Sun shadows."); Native("Ambient occlusion (SSAO)", 0x15a, "Soft contact shadows. One of the heavier effects at 4K.");
        Mult("Shadow distance", &cfg.shadowDistance, .5f, 3, "How far away the sun still casts shadows. Shadows near you stay as sharp as before.");
        { static const char* sq[] = { "Original", "High" }; int q = cfg.shadowRes > 0 ? 1 : 0;
          if (ImGui::BeginCombo("Shadow quality", sq[q])) { for (int i = 0; i < 2; i++) if (ImGui::Selectable(sq[i], i == q)) { cfg.shadowRes = i; s_dirty = true; } ImGui::EndCombo(); }
          Tip("High draws the sun's shadows on a map twice as fine (2432 instead of 1216 texels across per cascade), which shows most in distant shadows. Takes effect the next time the game starts."); }
        Mult("Draw distance", &cfg.drawDistance, .5f, 4, "How far away smaller objects stay visible. Higher shows more in the distance.");
        Mult("Object detail", &cfg.lodDistance, .5f, 4, "How far away models and materials keep their full detail. At the maximum, every model is drawn in full at any distance.");
        Mult("Grass", &cfg.grass, 0, 1, "How much grass is drawn. 0% turns it off.");
        { static const char* gd[] = { "Original", "Far (176 units)", "Very far (336 units)", "Maximum (496 units)" }; int g = cfg.grassReach < 0 || cfg.grassReach > 3 ? 0 : cfg.grassReach;
          if (ImGui::BeginCombo("Grass distance", gd[g])) { for (int i = 0; i < 4; i++) if (ImGui::Selectable(gd[i], i == g)) { cfg.grassReach = i; s_dirty = true; } ImGui::EndCombo(); }
          Tip("Original: each kind of grass stops at its own short distance. Far, Very far and Maximum draw all grass out to that distance around you. Maximum costs the most frame rate."); }
        if (ImGui::SliderInt("Grass brightness", &cfg.grassBright, 20, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) s_dirty = true;
        Tip("The game lights its grass without shadows, so on sunny maps it is far brighter than the ground it grows from (and with Grass distance whole islands glow). 100% is the game's own brightness.");
        { extern void OnlinePanel(); ImGui::Separator(); OnlinePanel(); }
        ImGui::SeparatorText("Controllers");
        if (ImGui::SliderFloat("Controller sensitivity", &cfg.padSens, 3, 12, "%.1f", ImGuiSliderFlags_AlwaysClamp)) s_dirty = true;
        ImGui::SameLine(); if (ImGui::SmallButton("Default##pad")) { cfg.padSens = 8.5f; s_dirty = true; }
        Tip("How fast the right stick turns the camera. The game's own Mouse Sensitivity now only sets the mouse. 8.5 is the game's default; same scale as the game's slider (3 to 12).");
        Check("More controllers", &cfg.morePads, "PlayStation, Switch and most other pads, shown to the game as Xbox pads. Turn off if Steam Input or DS4Windows already handles your pad.");
        static const char* icons[] = { "Automatic (follow the controller)", "Xbox", "PlayStation" };
        if (ImGui::BeginCombo("Button icons", icons[cfg.buttonIcons < 0 || cfg.buttonIcons > 2 ? 0 : cfg.buttonIcons])) { for (int i = 0; i < 3; i++) if (ImGui::Selectable(icons[i], i == cfg.buttonIcons)) { cfg.buttonIcons = i; s_dirty = true; } ImGui::EndCombo(); }
        Tip("Keyboard prompts appear by themselves when you use the keyboard.");
        { PadInfo p[8]; int n = PadList(p, 8); static const char* kinds[] = { "Xbox icons", "PlayStation icons", "Xbox icons, Nintendo letters", "Xbox icons" };
          if (!n) ImGui::TextDisabled(PadsBySdl() ? "No controller connected." : "Only the game's own Xbox controller support is on.");
          for (int i = 0; i < n; i++) ImGui::Text("%s  (%s%s%s)", p[i].name, kinds[p[i].kind & 3], GyroOf(p[i].slot) ? ", gyro" : "", p[i].mapped ? "" : ", buttons guessed");
          if (n > 1) ImGui::TextDisabled("Any of them controls the game."); }
        ImGui::SeparatorText("Gyro aiming");
        { static const char* gm[] = { "Off", "Always on", "While aiming (left trigger)" }; int m = cfg.gyroMode < 0 || cfg.gyroMode > 2 ? 0 : cfg.gyroMode;
          if (ImGui::BeginCombo("Gyro aiming", gm[m])) { for (int i = 0; i < 3; i++) if (ImGui::Selectable(gm[i], i == m)) { cfg.gyroMode = i; s_dirty = true; } ImGui::EndCombo(); }
          Tip("Turn the controller to turn the camera, as directly as a mouse. For controllers with a gyro: DualSense, DualShock 4, Switch Pro, Joy-Cons, Steam Deck and others. The sticks work as usual alongside. While aiming: while the left trigger is held (in this game it fires the left arm's weapons), or while looking through a scope.");
          ImGui::BeginDisabled(!cfg.gyroMode);
          if (ImGui::SliderFloat("Gyro sensitivity", &cfg.gyroSens, .1f, 10, "%.2f", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic)) s_dirty = true;
          Tip("1.00 turns the camera as far as the controller turned (real world sensitivity), 2.00 twice as far. Aiming in lowers it in proportion to the narrower view.");
          static const char* gs[] = { "Player space", "World space", "Local yaw", "Local roll" }; int p = cfg.gyroSpace < 0 || cfg.gyroSpace > 3 ? 0 : cfg.gyroSpace;
          if (ImGui::BeginCombo("Gyro space", gs[p])) { for (int i = 0; i < 4; i++) if (ImGui::Selectable(gs[i], i == p)) { cfg.gyroSpace = i; s_dirty = true; } ImGui::EndCombo(); }
          Tip("Player space works however the controller is held, flat or upright: turning it left or right turns the camera. World space goes by where up is in the room for up and down too. Local yaw: only turns around the controller's own upright axis count. Local roll: only leaning it to the side, like a steering wheel.");
          ImGui::EndDisabled();
          int c = GyroCalState(); ImGui::BeginDisabled(!GyroCount() || c == kCalRunning); if (ImGui::Button("Calibrate now")) GyroCalibrate(); ImGui::EndDisabled();
          Tip("The gyro calibrates itself whenever the controller rests. If the camera drifts all the same, put the controller down, press this and leave it still for two seconds."); ImGui::SameLine();
          if (const char* t = GyroCalText(c)) ImGui::TextWrapped("%s", t);
          else ImGui::TextDisabled("%s", GyroCount() ? "Automatic while the controller rests." : "No controller with a gyro."); Tip("Steam Input passes controllers on without their gyro: turn it off for this game (in Steam: Properties, Controller)."); }
        ImGui::SeparatorText("Sound");
        { extern const char* SoundStatus(); ImGui::TextWrapped("%s", SoundStatus()); }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("The game follows the Windows default sound device, and picks its sound back up when the device is reset or comes back (a monitor or TV, a headset)."); ImGui::PopStyleColor();
        ImGui::SeparatorText("Updates");
        { int was = cfg.updateCheck; Check("Check for updates", &cfg.updateCheck, "A few seconds after the game starts, asks GitHub whether there is a newer version of the mod, and offers it on the main menu. Nothing is downloaded or installed unless you choose Yes there.");
          if (cfg.updateCheck && !was) UpdateCheckNow(); ImGui::TextWrapped("%s", UpdateStatus()); }
        ImGui::PopItemWidth();
        ImGui::Separator(); ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); ImGui::TextWrapped("Resolution, refresh rate and fullscreen: Help & Options > Settings & Controls > Display Settings."); ImGui::PopStyleColor();
    }
    ImGui::End();
    if (!keep) SetOpen(false);
}
static void DrawHud() {
    ImGuiIO& io = ImGui::GetIO(); float em = ImGui::GetFontSize();
    const ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (cfg.showFps) { ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - em * .5f, em * .5f), 0, ImVec2(1, 0)); ImGui::SetNextWindowBgAlpha(.45f); if (ImGui::Begin("##fps", 0, fl)) ImGui::Text("%.0f fps", g_fps); ImGui::End(); }
    if (g_optionsMenuOpen && !g_nativeMenu && !s_open) { char k[32] = "F10"; GetKeyNameTextA(MapVirtualKeyA(cfg.menuKey, 0) << 16, k, sizeof k);
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * .5f, em), 0, ImVec2(.5f, 0)); ImGui::SetNextWindowBgAlpha(.8f);
        if (ImGui::Begin("##hint", 0, fl)) ImGui::Text("Press %s for more graphics options: frame rate, depth of field, shadows and more", k); ImGui::End(); }
    if (const char* t = s_open ? nullptr : GyroCalText(GyroCalState())) {      // Calibrate Now, chosen in the game's own menu
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * .5f, em), 0, ImVec2(.5f, 0)); ImGui::SetNextWindowBgAlpha(.85f);
        if (ImGui::Begin("##gyro", 0, fl)) { ImGui::SetWindowFontScale(1.5f); ImGui::TextUnformatted(t); } ImGui::End(); }
}

// ------------------------------------------------------------ render thread
static void InitUi(IDirect3DDevice9* d) {
    ImGui::CreateContext(); ImGuiIO& io = ImGui::GetIO(); io.IniFilename = nullptr; io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle(); s.WindowRounding = 4; s.FrameRounding = 2; s.Colors[ImGuiCol_WindowBg].w = .95f;
    char f[MAX_PATH]; GetWindowsDirectoryA(f, sizeof f); strcat(f, "\\Fonts\\segoeui.ttf");
    if (GetFileAttributesA(f) == INVALID_FILE_ATTRIBUTES || !io.Fonts->AddFontFromFileTTF(f, 18.0f)) io.Fonts->AddFontDefault();
    ImGui_ImplDX9_Init(d); s_ui = true; Log("Settings panel ready");
}
#ifdef DIAG
// test builds: "bench SECONDS LABEL" records every frame's time and logs the average, the median, the slowest frames.
static float* b_ft; static int b_n, b_cap; static LARGE_INTEGER b_prev, b_end; static char b_label[48];
void BenchStart(float sec, const char* label) {
    LARGE_INTEGER f, now; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&now);
    b_cap = (int)(sec * 1000) + 100; free(b_ft); b_ft = (float*)malloc(b_cap * sizeof(float)); b_n = 0; b_prev = now;
    b_end.QuadPart = now.QuadPart + (LONGLONG)(sec * f.QuadPart); strncpy(b_label, label, sizeof b_label - 1); Log("bench %s: %.0f s", b_label, sec);
}
static int CmpF(const void* a, const void* b) { float x = *(const float*)a, y = *(const float*)b; return x < y ? -1 : x > y; }
static void BenchFrame(LARGE_INTEGER now, LARGE_INTEGER fq) {
    if (!b_ft) return;
    if (b_n < b_cap) b_ft[b_n++] = (float)((now.QuadPart - b_prev.QuadPart) * 1000.0 / fq.QuadPart); b_prev = now;
    if (now.QuadPart < b_end.QuadPart) return;
    double sum = 0; for (int i = 0; i < b_n; i++) sum += b_ft[i];
    qsort(b_ft, b_n, sizeof(float), CmpF); auto P = [&](double q) { int i = (int)(q * (b_n - 1)); return b_ft[i < 0 ? 0 : i]; };
    double low = 0; int k = b_n / 100 > 0 ? b_n / 100 : 1; for (int i = b_n - k; i < b_n; i++) low += b_ft[i]; low /= k;
    Log("bench %s: %d frames, %.1f fps average, frame time median %.2f ms, 95%% %.2f ms, 99%% %.2f ms, slowest %.2f ms, 1%% low %.1f fps",
        b_label, b_n, b_n * 1000.0 / sum, P(.5), P(.95), P(.99), b_ft[b_n - 1], 1000.0 / low);
    free(b_ft); b_ft = nullptr;
}
#endif
static void Measure() {
    static LARGE_INTEGER fq, last; static int n = 0; static uint32_t t0 = 0; static double sinceLog = 0; LARGE_INTEGER now; QueryPerformanceCounter(&now);
#ifdef DIAG
    if (fq.QuadPart) BenchFrame(now, fq);
#endif
    if (!fq.QuadPart) { QueryPerformanceFrequency(&fq); last = now; return; }
    n++; double s = (double)(now.QuadPart - last.QuadPart) / fq.QuadPart; if (s < .5) return;
    if (s > 2) { n = 0; last = now; return; }      // frames were not reaching this hook (a reset, a long load): start over
    uint32_t t = g_gfxPatched ? WorldTicks() : 0; g_fps = (float)(n / s); g_tps = t >= t0 ? (float)((t - t0) / s) : 0; t0 = t; n = 0; last = now;
    
#ifdef BENCH
    static int fr = 0; fr += 1; if (b_skip) { Log("  bench: %.1f fps, %.1f updates/s, %ld draws", g_fps, g_tps, b_draws); } b_draws = 0;
#endif
    sinceLog += s; if (sinceLog >= 10) { sinceLog = 0; Log("%.1f fps, %.1f updates/s", g_fps, g_tps); }

}
// While no world is running (title screen, videos, loading) nothing paces the frames, so they would be drawn as fast as
// the card allows, a thousand or more a second. Hold them at the chosen rate there too.
// Online, the game updates at the host's rate. A player whose own frame rate is lower still sees only their own: frames
// are held at it, and the game catches up the updates in between before drawing the next one (as on a slow frame).
static void PaceFrames() {
    static LARGE_INTEGER fq, next; LARGE_INTEGER now;
    bool smooth = g_drawEveryPass; int rate = smooth || g_ownRate < g_activeRate ? g_ownRate : g_activeRate; bool world = g_tps >= 1.0f;   // g_tps: world updates per second, from Measure
    if (!g_simPatched || rate <= 0 || (world && !smooth && rate >= g_activeRate)) { next.QuadPart = 0; return; }
    if (!fq.QuadPart) QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&now); const LONGLONG period = fq.QuadPart / rate;
    if (!next.QuadPart || now.QuadPart - next.QuadPart > period * 4) { next.QuadPart = now.QuadPart + period; return; }
    while (now.QuadPart < next.QuadPart) { if (next.QuadPart - now.QuadPart > fq.QuadPart / 700) Sleep(1); else YieldProcessor(); QueryPerformanceCounter(&now); }
    next.QuadPart += period;
}
#ifdef DIAG
static void TracePresent();
#endif
static void SyncShaders(IDirect3DDevice9* d);
#ifdef DIAG
// "grab N x y": N presented frames in a row, 1280x720 pixels of each from x,y, into IronBrigadeGrab.raw (X8R8G8B8), with
// each frame's blend and update number in the log: to measure how things move from frame to frame.
volatile LONG g_grabN; int g_grabX, g_grabY; extern float g_smoothAlpha; extern bool g_smoothOn; extern uint32_t g_smoothTick;
static void GrabFrame(IDirect3DDevice9* d) {
    static IDirect3DSurface9* rt[24]; static int have, want; static float al[24]; static uint32_t tk[24]; static LONGLONG at[24]; static D3DFORMAT fmt;
    if (!want) { want = (int)InterlockedExchange(&g_grabN, 0); if (!want) return; if (want > 24) want = 24; have = 0; }
    IDirect3DSurface9* bb = nullptr; if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) { want = 0; return; }
    D3DSURFACE_DESC sd; bb->GetDesc(&sd); fmt = sd.Format; RECT r = { g_grabX, g_grabY, g_grabX + 1280, g_grabY + 720 };
    if (!rt[have]) d->CreateRenderTarget(1280, 720, fmt, D3DMULTISAMPLE_NONE, 0, FALSE, &rt[have], nullptr);
    if (rt[have]) d->StretchRect(bb, &r, rt[have], nullptr, D3DTEXF_NONE); bb->Release();
    LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f); al[have] = g_smoothOn ? g_smoothAlpha : -1; tk[have] = g_smoothTick; at[have] = q.QuadPart * 1000000 / f.QuadPart;
    if (++have < want) return;
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\IronBrigadeGrab.raw", ModDir()); FILE* o = fopen(p, "wb"); IDirect3DSurface9* sys = nullptr; d->CreateOffscreenPlainSurface(1280, 720, fmt, D3DPOOL_SYSTEMMEM, &sys, nullptr);
    for (int i = 0; i < want; i++) { D3DLOCKED_RECT l; if (o && sys && rt[i] && SUCCEEDED(d->GetRenderTargetData(rt[i], sys)) && SUCCEEDED(sys->LockRect(&l, nullptr, D3DLOCK_READONLY))) { for (int y = 0; y < 720; y++) fwrite((char*)l.pBits + y * l.Pitch, 1, 5120, o); sys->UnlockRect(); }
        Log("grab: frame %d blend %.3f update %u at %lld us", i, al[i], tk[i], at[i] - at[0]); if (rt[i]) { rt[i]->Release(); rt[i] = nullptr; } }
    if (sys) sys->Release(); if (o) fclose(o); Log("grab: %d frames in IronBrigadeGrab.raw", want); want = 0;
}
#endif
static HRESULT WINAPI Hook_Present(IDirect3DDevice9* d, const RECT* a, const RECT* b, HWND w, const RGNDATA* r) {
    Reentry re(17); if (re.again) return ((Present_t)s_real[17])(d, a, b, w, r);
#ifdef DIAG
    TracePresent();
#endif
#ifdef BENCH
    if (b_statLeft > 0) { b_sumD += b_fd; b_sumP += b_fp; if (--b_statLeft == 0) Log("stats: %.0f draws, %.0f primitives per frame (%ld frames)", b_sumD / b_statN, b_sumP / b_statN, b_statN); }
    b_fd = 0; b_fp = 0; BenchAf(d);
#endif
    Measure(); IconRefresh(d);
#ifdef BENCH
    BenchDump();
#endif
    IDirect3DSurface9* bb = nullptr;
    if (SUCCEEDED(d->TestCooperativeLevel()) && SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) {
        D3DSURFACE_DESC ds; bb->GetDesc(&ds); s_w = ds.Width; s_h = ds.Height;
        EnterCriticalSection(&s_cs);
        if (!s_ui) InitUi(d);
        RefreshAf(d);
        bool join = SplitJoinOpen(), upd = UpdateOpen();
        if (s_open || cfg.showFps || (g_optionsMenuOpen && !g_nativeMenu) || join || upd || GyroCalState() != kCalNone) {
            IDirect3DSurface9 *rt = nullptr, *z = nullptr; D3DVIEWPORT9 vp; DWORD srgb = 0; d->GetRenderTarget(0, &rt); d->GetDepthStencilSurface(&z); d->GetViewport(&vp); d->GetRenderState(D3DRS_SRGBWRITEENABLE, &srgb);
            d->SetRenderTarget(0, bb); d->SetDepthStencilSurface(nullptr); d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
            ImGuiIO& io = ImGui::GetIO(); io.DisplaySize = ImVec2((float)s_w, (float)s_h); io.MouseDrawCursor = s_open || upd;
            static LARGE_INTEGER fq, lt; LARGE_INTEGER t; if (!fq.QuadPart) QueryPerformanceFrequency(&fq); QueryPerformanceCounter(&t);
            float dt = lt.QuadPart ? (float)(t.QuadPart - lt.QuadPart) / fq.QuadPart : 1 / 60.f; lt = t; io.DeltaTime = dt > 0 && dt < .5f ? dt : 1 / 60.f;
            float scale = s_h / 1080.f; if (scale < 1) scale = 1; ImGui::GetStyle().FontScaleMain = scale;
            DrainInput(); ImGui_ImplDX9_NewFrame(); ImGui::NewFrame(); if (join) SplitJoinDraw((float)s_w, (float)s_h); if (upd) UpdateDraw((float)s_w, (float)s_h); if (s_open) DrawPanel(); DrawHud(); ImGui::Render();
            if (SUCCEEDED(d->BeginScene())) { ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData()); d->EndScene(); }
            SyncShaders(d); ResyncSamplers(d);    // the panel puts the game's state back with a state block, which DXVK does without the hooks
            d->SetRenderState(D3DRS_SRGBWRITEENABLE, srgb); if (rt) { d->SetRenderTarget(0, rt); rt->Release(); } d->SetDepthStencilSurface(z); if (z) z->Release(); d->SetViewport(&vp);
        } else s_qn = 0;
        LeaveCriticalSection(&s_cs); bb->Release();
    }
    TaaPresent(s_w, s_h); SmoothPresent();
#ifdef DIAG
    GrabFrame(d);
#endif
    PaceFrames();
    return o_Present(d, a, b, w, r);
}
static void LogMode(const char* what, const D3DPRESENT_PARAMETERS* p) {
    Log("%s: %ux%u %s, refresh %u Hz, vsync %s", what, p->BackBufferWidth, p->BackBufferHeight, p->Windowed ? "windowed" : "fullscreen", p->FullScreen_RefreshRateInHz, p->PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE ? "off" : "on");
}
static HRESULT WINAPI Hook_Reset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* p) {
    Reentry re(16); if (re.again) return ((Reset_t)s_real[16])(d, p);
    DisplayBeforeReset(p, s_hwnd);
    EnterCriticalSection(&s_cs); if (s_ui) ImGui_ImplDX9_InvalidateDeviceObjects(); TaaDeviceLost(); HRESULT h = o_Reset(d, p); ResetSamplers(); LeaveCriticalSection(&s_cs);
    HookDevice(d);
    if (SUCCEEDED(h)) { LogMode("Display mode", p); extern void WindowSizeSeen(int, int); RECT c;    // DXVK keeps the size messages of its own fullscreen changes to itself
        if (s_hwnd && GetClientRect(s_hwnd, &c) && c.right > 0 && c.bottom > 0) WindowSizeSeen(c.right, c.bottom); }
    else Log("Display mode change failed: %08lx", (unsigned long)h);
    return h;
}
// Shaders that read the sun's shadow map have its size written into them: give them the size this run uses.
// ------------------------------------------------------------ smoke and dust
// The game's particle shaders are the ones that read g_samParticleAlbedo (their names stay in the compiled shaders).
// Smoke and dust clouds are the particles lit by the sun and sky; fire, sparks, glows and flashes give their own light
// and use no lighting. With Smoke and Dust off, the lit particles are not drawn: neither into the picture (alpha
// blended, at full resolution) nor into the glow buffer.
static void* s_partPS[2048]; static int s_partN; static IDirect3DPixelShader9* s_curPS; static volatile bool s_curIsPart;
static bool IsParticle(void* ps) { for (int i = 0; i < s_partN; i++) if (s_partPS[i] == ps) return true; return false; }
static bool Names(const DWORD* t, const char* name) {         // the shader's constant table names this parameter
    if (!t || (t[0] & 0xff00) < 0x0200) return false; size_t len = strlen(name);
    for (size_t i = 1; i < 4096 && t[i] != 0x0000ffff; ) { DWORD op = t[i] & 0xffff;
        if (op != 0xfffe) return false;                          // the constant table comes first, before any instruction
        size_t n = (t[i] >> 16) & 0x7fff; const char* c = (const char*)(t + i + 1);
        for (size_t k = 0; k + len <= n * 4; k++) if (!memcmp(c + k, name, len)) return true;
        i += 1 + n; }
    return false;
}
// Smoke and dust are lit by the sun and sky; fire, sparks and glows give their own light and use no lighting at all.
static bool NamesParticle(const DWORD* t) { return Names(t, "g_samParticleAlbedo") && (Names(t, "g_vParticleSunLightDiffuseColor") || Names(t, "g_vParticleSkyLightDiffuseColor")); }
static bool SkipSmoke(IDirect3DDevice9* d) {
    (void)d;
#ifdef DIAG
    if (s_curIsPart) { static int n; if (n < 12) { n++; IDirect3DSurface9* rt = nullptr; D3DSURFACE_DESC sd = {}; if (SUCCEEDED(d->GetRenderTarget(0, &rt)) && rt) { rt->GetDesc(&sd); rt->Release(); }
        DWORD src = 0, dst = 0; d->GetRenderState(D3DRS_SRCBLEND, &src); d->GetRenderState(D3DRS_DESTBLEND, &dst); Log("smoke draw into %ux%u, blend %lu/%lu", sd.Width, sd.Height, src, dst); } }
#endif
    return !cfg.smoke && s_curIsPart;
}
// Grass: the game's grass is drawn by one kind of vertex shader (instanced blades that bend around the player and take
// on the ground's colour), and its pixels are lit without shadows, so on a sunny map it is far brighter than the ground
// it grows from, and with Grass Distance the whole of an island glows. Its draws are dimmed through the blend factor.
static void* s_grassVS[256]; static int s_grassN; static volatile bool s_curGrass; static IDirect3DVertexShader9* s_curVS;
static bool IsGrassVS(void* vs) { for (int i = 0; i < s_grassN; i++) if (s_grassVS[i] == vs) return true; return false; }
struct DimGrass { IDirect3DDevice9* d; bool on; DWORD a, s, t, f, sep = 0;
    DimGrass(IDirect3DDevice9* dev) : d(dev), on(false) {
        float k = cfg.grassBright / 100.0f; if (!s_curGrass || !(k < 0.995f)) return;
        d->GetRenderState(D3DRS_ALPHABLENDENABLE, &a);
#ifdef DIAG
        { static int n; if (n++ < 6) { DWORD sb = 0, db = 0; d->GetRenderState(D3DRS_SRCBLEND, &sb); d->GetRenderState(D3DRS_DESTBLEND, &db);
            IDirect3DSurface9* r = nullptr; D3DSURFACE_DESC dd = {}; if (SUCCEEDED(d->GetRenderTarget(0, &r)) && r) { r->GetDesc(&dd); r->Release(); }
            Log("grass draw: blend %lu %lu/%lu into %ux%u format %d", a, sb, db, dd.Width, dd.Height, (int)dd.Format); } }
#endif
        if (a) return;                   // (grass is drawn opaque with an alpha test; anything else is left alone)
        // only into a picture: never into a depth or other single-channel buffer, which a blend would corrupt
        IDirect3DSurface9* rt = nullptr; D3DSURFACE_DESC sd = {}; if (FAILED(d->GetRenderTarget(0, &rt)) || !rt) return; rt->GetDesc(&sd); rt->Release();
        if (sd.Format != D3DFMT_A8R8G8B8 && sd.Format != D3DFMT_X8R8G8B8 && sd.Format != D3DFMT_A16B16G16R16F && sd.Format != D3DFMT_A2R10G10B10 && sd.Format != D3DFMT_A8B8G8R8) return;
        d->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, &sep);
        on = true; d->GetRenderState(D3DRS_SRCBLEND, &s); d->GetRenderState(D3DRS_DESTBLEND, &t); d->GetRenderState(D3DRS_BLENDFACTOR, &f);
        if (sep) d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        DWORD c = (DWORD)(k < 0 ? 0 : k * 255 + .5f); if (c > 255) c = 255;
        d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE); d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_BLENDFACTOR); d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ZERO);
        d->SetRenderState(D3DRS_BLENDFACTOR, 0xff000000u | c << 16 | c << 8 | c);
    }
    ~DimGrass() { if (on) { d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE); d->SetRenderState(D3DRS_SRCBLEND, s); d->SetRenderState(D3DRS_DESTBLEND, t); d->SetRenderState(D3DRS_BLENDFACTOR, f);
        if (sep) d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, sep); } }
};
#define DIM DimGrass dim(d)
// The register a shader keeps one of its named parameters in (its constant table), or -1. cls: 2 matrix stored by rows,
// 3 by columns.
int ShaderConst(const DWORD* t, const char* name, int* cls, int* count) {
    if (!t || (t[0] & 0xff00) < 0x0200) return -1;
    for (size_t i = 1; i < 4096 && t[i] != 0x0000ffff; ) { DWORD op = t[i] & 0xffff; if (op != 0xfffe) break;
        size_t n = (t[i] >> 16) & 0x7fff; const uint8_t* c = (const uint8_t*)(t + i + 1);
        if (n >= 8 && !memcmp(c, "CTAB", 4)) { const uint8_t* b = c + 4; size_t sz = n * 4 - 4;
            uint32_t cnt = *(const uint32_t*)(b + 12), info = *(const uint32_t*)(b + 16);
            for (uint32_t k = 0; k < cnt && info + k * 20 + 20 <= sz; k++) { const uint8_t* e = b + info + k * 20;
                uint32_t no = *(const uint32_t*)e; if (no >= sz) continue;
                if (strncmp((const char*)b + no, name, sz - no) || strlen(name) >= sz - no || b[no + strlen(name)]) continue;
                uint32_t ti = *(const uint32_t*)(e + 12); if (cls) *cls = ti + 2 <= sz ? *(const uint16_t*)(b + ti) : 0;
                if (count) *count = *(const uint16_t*)(e + 8);
                return *(const uint16_t*)(e + 6); } }
        i += 1 + n; }
    return -1;
}
#ifdef DIAG
// ------------------------------------------------------------ test builds: one frame, draw by draw ("frame" command)
struct ShNames { void* p; char n[200]; int vp, vpc, wv, wvc; };
static ShNames* s_sn; static int s_snN; static volatile LONG s_traceReq; static int s_trace; static FILE* s_tf; static FILE* s_sf; static int s_tdraw;
static void KeepNames(const DWORD* t, void* sh, bool vs) {
    if (!s_sn) s_sn = (ShNames*)calloc(40000, sizeof(ShNames));
    if (!s_sn || s_snN >= 40000 || !t || (t[0] & 0xff00) < 0x0200) return; ShNames& o = s_sn[s_snN++]; o.p = sh; o.n[0] = 0; size_t used = 0;
    for (size_t i = 1; i < 4096 && t[i] != 0x0000ffff; ) { DWORD op = t[i] & 0xffff; if (op != 0xfffe) break;
        size_t n = (t[i] >> 16) & 0x7fff; const char* c = (const char*)(t + i + 1);
        for (size_t k = 0; k + 3 < n * 4; k++) if (c[k] == 'g' && c[k + 1] == '_' && (k == 0 || c[k - 1] == 0)) {
            size_t L = 0; while (k + L < n * 4 && c[k + L] > 32 && c[k + L] < 127) L++;
            if (used + L + 2 < sizeof o.n) { memcpy(o.n + used, c + k + 2, L - 2); used += L - 2; o.n[used++] = ' '; o.n[used] = 0; } }
        i += 1 + n; }
    o.vp = o.wv = -1;
    if (vs) { o.vp = ShaderConst(t, "g_mCamWorldToProject", &o.vpc, nullptr); o.wv = ShaderConst(t, "g_mViewToProject", &o.wvc, nullptr); }
}
static ShNames* NamesOf(void* sh) { for (int i = s_snN - 1; i >= 0; i--) if (s_sn[i].p == sh) return &s_sn[i]; return nullptr; }
static ShNames* NamesFor(void* sh, bool vs) {     // shaders made while the hooks were out: read their code back
    if (ShNames* n = NamesOf(sh)) return n; UINT sz = 0;
    if (vs ? FAILED(((IDirect3DVertexShader9*)sh)->GetFunction(nullptr, &sz)) : FAILED(((IDirect3DPixelShader9*)sh)->GetFunction(nullptr, &sz))) return nullptr;
    DWORD* b = (DWORD*)malloc(sz); if (!b) return nullptr;
    if (SUCCEEDED(vs ? ((IDirect3DVertexShader9*)sh)->GetFunction(b, &sz) : ((IDirect3DPixelShader9*)sh)->GetFunction(b, &sz))) KeepNames(b, sh, vs);
    free(b); return NamesOf(sh);
}
static void DumpCode(void* sh, bool vs, int id) {
    if (!s_sf) return; UINT sz = 0;
    if (vs ? FAILED(((IDirect3DVertexShader9*)sh)->GetFunction(nullptr, &sz)) : FAILED(((IDirect3DPixelShader9*)sh)->GetFunction(nullptr, &sz))) return;
    DWORD* b = (DWORD*)malloc(sz); if (!b) return;
    if (SUCCEEDED(vs ? ((IDirect3DVertexShader9*)sh)->GetFunction(b, &sz) : ((IDirect3DPixelShader9*)sh)->GetFunction(b, &sz))) { int h[3] = { vs ? 1 : 2, id, (int)sz }; fwrite(h, 4, 3, s_sf); fwrite(b, 1, sz, s_sf); }
    free(b);
}
void OverlayTraceFrame() { InterlockedExchange(&s_traceReq, 1); }
static void* s_seen[4096]; static int s_seenN;
static int ShId(void* p) { for (int i = 0; i < s_seenN; i++) if (s_seen[i] == p) return i; if (s_seenN < 4096) s_seen[s_seenN++] = p; return -(s_seenN - 1) - 1; }
static void SurfDesc(IDirect3DSurface9* r, char* o, size_t n) { if (!r) { snprintf(o, n, "-"); return; } D3DSURFACE_DESC d = {}; r->GetDesc(&d); snprintf(o, n, "%p %ux%u f%d", (void*)r, d.Width, d.Height, (int)d.Format); }
static void TraceShader(void* p, const char* kind) {
    int id = ShId(p); if (id >= 0) return; id = -id - 1; ShNames* n = NamesFor(p, kind[0] == 'V'); DumpCode(p, kind[0] == 'V', id);
    fprintf(s_tf, "  %s%d = %p: %s", kind, id, p, n ? n->n : "?");
    if (n && n->vp >= 0) fprintf(s_tf, " [CamWorldToProject c%d cls%d]", n->vp, n->vpc);
    if (n && n->wv >= 0) fprintf(s_tf, " [ViewToProject c%d cls%d]", n->wv, n->wvc);
    fputc('\n', s_tf);
}
static void TraceDraw(IDirect3DDevice9* d, const char* kind, UINT prims) {
    if (!s_trace || !s_tf) return; if (s_tdraw++ > 20000) return;
    IDirect3DVertexShader9* vs = nullptr; IDirect3DPixelShader9* ps = nullptr; d->GetVertexShader(&vs); d->GetPixelShader(&ps);
    if (vs) { TraceShader(vs, "VS"); vs->Release(); } if (ps) { TraceShader(ps, "PS"); ps->Release(); }
    IDirect3DSurface9 *rt = nullptr, *ds = nullptr; d->GetRenderTarget(0, &rt); d->GetDepthStencilSurface(&ds);
    char a[96], b[96]; SurfDesc(rt, a, sizeof a); SurfDesc(ds, b, sizeof b); if (rt) rt->Release(); if (ds) ds->Release();
    DWORD ab = 0, sb = 0, db = 0, z = 0, zw = 0, cw = 0; d->GetRenderState(D3DRS_ALPHABLENDENABLE, &ab); d->GetRenderState(D3DRS_SRCBLEND, &sb); d->GetRenderState(D3DRS_DESTBLEND, &db);
    d->GetRenderState(D3DRS_ZENABLE, &z); d->GetRenderState(D3DRS_ZWRITEENABLE, &zw); d->GetRenderState(D3DRS_COLORWRITEENABLE, &cw);
    D3DVIEWPORT9 v = {}; d->GetViewport(&v);
    fprintf(s_tf, "%5d %s n%u VS%d PS%d rt[%s] ds[%s] vp%lu,%lu,%lux%lu blend%lu %lu/%lu z%lu/%lu cw%lx", s_tdraw, kind, prims, vs ? ShId(vs) : -1, ps ? ShId(ps) : -1, a, b,
        v.X, v.Y, v.Width, v.Height, ab, sb, db, z, zw, cw);
    for (DWORD i = 0; i < 16; i++) { IDirect3DBaseTexture9* t = nullptr; if (FAILED(d->GetTexture(i, &t)) || !t) continue;
        if (t->GetType() == D3DRTYPE_TEXTURE) { D3DSURFACE_DESC td = {}; ((IDirect3DTexture9*)t)->GetLevelDesc(0, &td); fprintf(s_tf, " t%lu=%p %ux%u f%d%s", i, (void*)t, td.Width, td.Height, (int)td.Format, td.Usage & D3DUSAGE_RENDERTARGET ? "rt" : td.Usage & D3DUSAGE_DEPTHSTENCIL ? "ds" : ""); }
        else fprintf(s_tf, " t%lu=%p type%d", i, (void*)t, (int)t->GetType());
        t->Release(); }
    ShNames* n = vs ? NamesOf(vs) : nullptr;
    if (n && (n->vp >= 0 || n->wv >= 0)) { int r = n->vp >= 0 ? n->vp : n->wv; float m[16]; d->GetVertexShaderConstantF(r, m, 4);
        fprintf(s_tf, " M[c%d]=", r); for (int i = 0; i < 16; i++) fprintf(s_tf, "%g%c", m[i], i == 15 ? ' ' : ','); }
    fputc('\n', s_tf);
}
#define TRACE(k, n) TraceDraw(d, k, n)
static bool TraceClear(DWORD fl, D3DCOLOR c, float z) { if (s_trace && s_tf) fprintf(s_tf, "      Clear flags %lx color %08lx z %g\n", fl, (unsigned long)c, z); return true; }
typedef HRESULT (WINAPI *SRT_t)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*); static SRT_t o_SRT;
typedef HRESULT (WINAPI *SR_t)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE); static SR_t o_SR;
static HRESULT WINAPI Hook_SRT(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* r) {
    Reentry re(37); if (re.again) return ((SRT_t)s_real[37])(d, i, r);
    if (s_trace && s_tf) { char a[96]; SurfDesc(r, a, sizeof a); fprintf(s_tf, "      SetRenderTarget %lu [%s]\n", i, a); } return o_SRT(d, i, r); }
static HRESULT WINAPI Hook_SR(IDirect3DDevice9* d, IDirect3DSurface9* a, const RECT* ra, IDirect3DSurface9* b, const RECT* rb, D3DTEXTUREFILTERTYPE f) {
    Reentry re(34); if (re.again) return ((SR_t)s_real[34])(d, a, ra, b, rb, f);
    if (s_trace && s_tf) { char x[96], y[96]; SurfDesc(a, x, sizeof x); SurfDesc(b, y, sizeof y); fprintf(s_tf, "      StretchRect [%s] -> [%s] filter %d\n", x, y, (int)f); } return o_SR(d, a, ra, b, rb, f); }
static void TracePresent() {
    if (s_trace) { s_trace = 0; if (s_tf) { fprintf(s_tf, "Present\n"); fclose(s_tf); s_tf = nullptr; } if (s_sf) { fclose(s_sf); s_sf = nullptr; } Log("test: frame traced, %d draws", s_tdraw); }
    if (InterlockedExchange(&s_traceReq, 0)) { char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\IronBrigadeFrame.txt", ModDir()); s_tf = fopen(p, "w");
        snprintf(p, sizeof p, "%s\\IronBrigadeShaders.bin", ModDir()); s_sf = fopen(p, "wb"); s_trace = 1; s_tdraw = 0; s_seenN = 0; }
}
#else
#define TRACE(k, n) ((void)0)
static bool TraceClear(DWORD, D3DCOLOR, float) { return true; }
#endif
// The picture's own clear: on a screen wider than 16:9 the menus are shown in the middle, and where no 3D world is drawn
// behind them (the title screen, loading) the sides show what the game cleared the picture to, a grey. Black there.
typedef HRESULT (WINAPI *CL_t)(IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD); static CL_t o_CL;
bool WideShape(int w, int h);
static HRESULT WINAPI Hook_CL(IDirect3DDevice9* d, DWORD n, const D3DRECT* r, DWORD fl, D3DCOLOR c, float z, DWORD st) {
    Reentry re(43); if (re.again) return ((CL_t)s_real[43])(d, n, r, fl, c, z, st);
    TraceClear(fl, c, z);
    if ((fl & D3DCLEAR_TARGET) && !n && (c & 0xffffff) && s_w && s_h && WideShape((int)s_w, (int)s_h)) {
        IDirect3DSurface9 *rt = nullptr, *bb = nullptr;
        if (SUCCEEDED(d->GetRenderTarget(0, &rt)) && SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && rt == bb) c &= 0xff000000;
        if (rt) rt->Release(); if (bb) bb->Release();
    }
    return o_CL(d, n, r, fl, c, z, st); }
#ifdef DIAG
static void LogNames(const DWORD* t, const char* what, void* sh) {   // test builds: every new parameter name, once
    static char seen[24000]; static size_t used; static int shown;
    if (!t || (t[0] & 0xff00) < 0x0200) return;
    for (size_t i = 1; i < 4096 && t[i] != 0x0000ffff; ) { DWORD op = t[i] & 0xffff; if (op != 0xfffe) break;
        size_t n = (t[i] >> 16) & 0x7fff; const char* c = (const char*)(t + i + 1);
        for (size_t k = 0; k + 3 < n * 4; k++) if (c[k] == 'g' && c[k + 1] == '_' && (k == 0 || c[k - 1] == 0)) {
            char nm[64]; size_t L = 0; while (L < 63 && k + L < n * 4 && c[k + L] > 32 && c[k + L] < 127) { nm[L] = c[k + L]; L++; } nm[L] = 0;
            char key[72]; snprintf(key, sizeof key, "|%s|", nm);
            if (!strstr(seen, key) && used + strlen(key) < sizeof seen - 1) { strcat(seen, key); used += strlen(key); if (shown++ < 400) Log("test: %s %p first names %s", what, sh, nm); } }
        i += 1 + n; }
}
#endif
typedef HRESULT (WINAPI *SDS_t)(IDirect3DDevice9*, IDirect3DSurface9*); static SDS_t o_SDS;
static HRESULT WINAPI Hook_SDS(IDirect3DDevice9* d, IDirect3DSurface9* r) {
    Reentry re(39); if (re.again) return ((SDS_t)s_real[39])(d, r);
#ifdef DIAG
    if (s_trace && s_tf) { char a[96]; SurfDesc(r, a, sizeof a); fprintf(s_tf, "      SetDepthStencil [%s]\n", a); }
#endif
    TaaSetDS(r); return o_SDS(d, r); }
static HRESULT WINAPI Hook_SetPS(IDirect3DDevice9* d, IDirect3DPixelShader9* p) {
    Reentry re(107); if (re.again) return ((SetPS_t)s_real[107])(d, p);
    if (p != s_curPS) { s_curPS = p; s_curIsPart = p && IsParticle(p); } TaaSetPS(p); return o_SetPS(d, p); }
static HRESULT WINAPI Hook_SetVS(IDirect3DDevice9* d, IDirect3DVertexShader9* v) {
    Reentry re(92); if (re.again) return ((SetVS_t)s_real[92])(d, v);
    if (v != s_curVS) { s_curVS = v; s_curGrass = v && IsGrassVS(v); } TaaSetVS(v); return o_SetVS(d, v); }
// The TAA pass sets shaders of its own and puts the game's back without passing through the hooks above: read them.
static void SyncShaders(IDirect3DDevice9* d) {
    IDirect3DVertexShader9* v = nullptr; IDirect3DPixelShader9* p = nullptr; d->GetVertexShader(&v); d->GetPixelShader(&p);
    s_curVS = v; s_curGrass = v && IsGrassVS(v); TaaSetVS(v); s_curPS = p; s_curIsPart = p && IsParticle(p); TaaSetPS(p);
    if (v) v->Release(); if (p) p->Release(); InterlockedExchange(&s_resync, 1);
}
#define TAA TaaDraw taa(d); if (taa.resolved) SyncShaders(d)
static HRESULT WINAPI Hook_DrawP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, UINT b) {
    Reentry re(81); if (re.again) return ((DrawP_t)s_real[81])(d, t, a, b);
    if (SkipSmoke(d)) return D3D_OK; DIM; SmoothDraw sm(d, 1, t, a, b); TAA; TRACE("DP", b); return o_DrawP(d, t, a, b); }
static HRESULT WINAPI Hook_DrawIP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT a, UINT b, UINT c, UINT e, UINT f) {
    Reentry re(82); if (re.again) return ((DrawIP_t)s_real[82])(d, t, a, b, c, e, f);
    if (SkipSmoke(d)) return D3D_OK; DIM; SmoothDraw sm(d, t | 2 << 8, (uint32_t)a, b, c, e, f); TAA; TRACE("DIP", f); return o_DrawIP(d, t, a, b, c, e, f); }
static HRESULT WINAPI Hook_DrawPUP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, const void* b, UINT c) {
    Reentry re(83); if (re.again) return ((DrawPUP_t)s_real[83])(d, t, a, b, c);
    if (SkipSmoke(d)) return D3D_OK; DIM; SmoothDraw sm(d, t | 3 << 8, a, c); TAA; TRACE("DPUP", c); return o_DrawPUP(d, t, a, b, c); }
static HRESULT WINAPI Hook_DrawIPUP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, UINT b, UINT c, const void* e, D3DFORMAT f, const void* g, UINT h) {
    Reentry re(84); if (re.again) return ((DrawIPUP_t)s_real[84])(d, t, a, b, c, e, f, g, h);
    if (SkipSmoke(d)) return D3D_OK; DIM; SmoothDraw sm(d, t | 4 << 8, a, b, c, h); TAA; TRACE("DIPUP", c); return o_DrawIPUP(d, t, a, b, c, e, f, g, h); }

static HRESULT WINAPI Hook_CreateVS(IDirect3DDevice9* d, const DWORD* f, void** out) {
    Reentry re(91); if (re.again) return ((CreateShader_t)s_real[91])(d, f, out);
    void* tmp; const void* c = ShadowResShader(f, tmp); HRESULT h = o_CreateVS(d, (const DWORD*)c, out); free(tmp);
    if (SUCCEEDED(h) && out && *out && s_grassN < 256 && Names(f, "g_vInstanceParams") && Names(f, "g_vTerrainInfluence")) s_grassVS[s_grassN++] = *out;
    if (SUCCEEDED(h) && out && *out) { TaaShaderCreated(f, *out, true); SmoothShaderCreated((const DWORD*)c, *out, true); }
#ifdef DIAG
    if (SUCCEEDED(h) && out && *out) { LogNames(f, "VS", *out); KeepNames(f, *out, true); }
#endif
    return h; }
static HRESULT WINAPI Hook_CreatePS(IDirect3DDevice9* d, const DWORD* f, void** out) {
    Reentry re(106); if (re.again) return ((CreateShader_t)s_real[106])(d, f, out);
    void* tmp; const void* c = ShadowResShader(f, tmp); HRESULT h = o_CreatePS(d, (const DWORD*)c, out); free(tmp);
    if (SUCCEEDED(h) && out && *out && s_partN < 2048 && NamesParticle(f)) s_partPS[s_partN++] = *out;
    if (SUCCEEDED(h) && out && *out) { TaaShaderCreated(f, *out, false); SmoothShaderCreated((const DWORD*)c, *out, false); }
#ifdef DIAG
    if (SUCCEEDED(h) && out && *out) { LogNames(f, "PS", *out); KeepNames(f, *out, false); }
#endif
    return h; }
static void HookDevice(IDirect3DDevice9* d) {
    struct Slot { int i; void* mine; void** orig; };
    const Slot k[] = { { 16, (void*)Hook_Reset, (void**)&o_Reset }, { 17, (void*)Hook_Present, (void**)&o_Present },
                       { 65, (void*)Hook_SetTexture, (void**)&o_SetTexture }, { 69, (void*)Hook_SetSamplerState, (void**)&o_SetSamplerState },
                       { 91, (void*)Hook_CreateVS, (void**)&o_CreateVS }, { 106, (void*)Hook_CreatePS, (void**)&o_CreatePS },
                       { 107, (void*)Hook_SetPS, (void**)&o_SetPS }, { 92, (void*)Hook_SetVS, (void**)&o_SetVS }, { 81, (void*)Hook_DrawP, (void**)&o_DrawP }, { 82, (void*)Hook_DrawIP, (void**)&o_DrawIP },
                       { 83, (void*)Hook_DrawPUP, (void**)&o_DrawPUP }, { 84, (void*)Hook_DrawIPUP, (void**)&o_DrawIPUP }
                       , { 39, (void*)Hook_SDS, (void**)&o_SDS }, { 43, (void*)Hook_CL, (void**)&o_CL }
#ifdef DIAG
                       , { 37, (void*)Hook_SRT, (void**)&o_SRT }, { 34, (void*)Hook_SR, (void**)&o_SR }
#endif
                       };
    void** v = *(void***)d; bool again = false;
#ifdef DIAG
    if (g23 && v[23] != (void*)D23) { WritePtr(&v[23], (void*)D23); WritePtr(&v[28], (void*)D28); WritePtr(&v[29], (void*)D29); }
#endif
    for (const Slot& x : k) if (v[x.i] != x.mine) {
        if (!s_real[x.i]) s_real[x.i] = v[x.i]; else again = true;
        *x.orig = v[x.i]; WritePtr(&v[x.i], x.mine);
    }
    if (again) {
        static bool told; if (!told) { told = true; Log("Direct3D rewrote its function table after a display change: hooks put back (logged once)"); }
        InterlockedExchange(&s_resync, 1);
    }
}
void OverlayKeepHooks() { if (IDirect3DDevice9* d = s_dev) HookDevice(d); }     // game thread, every main-loop pass
static HRESULT WINAPI Hook_CreateDevice(IDirect3D9* o, UINT ad, D3DDEVTYPE ty, HWND w, DWORD fl, D3DPRESENT_PARAMETERS* p, IDirect3DDevice9** out) {
    fl &= ~D3DCREATE_PUREDEVICE;                   // a pure device cannot report its state, which the panel must restore
    { D3DCAPS9 c; if (SUCCEEDED(o->GetDeviceCaps(ad, ty, &c))) { DisplayDeviceCaps(c.MaxTextureWidth, c.MaxTextureHeight); ShadowResChoose(c.MaxTextureWidth, c.MaxTextureHeight); } }
    DisplayBeforeCreate(p, w);
    HRESULT h = o_CreateDevice(o, ad, ty, w, fl, p, out);
    for (int i = 0; h == D3DERR_DEVICELOST && SplitGuest() && i < 40; i++) {     // another copy is changing its display: wait for it
        if (i == 0) { char t[128] = ""; HWND f = GetForegroundWindow(); GetWindowTextA(f, t, sizeof t); Log("CreateDevice: device lost (foreground window \"%s\"), trying again", t); }
        Sleep(250); h = o_CreateDevice(o, ad, ty, w, fl, p, out); }
    if (FAILED(h) || !out || !*out) { Log("CreateDevice failed: %08lx", (unsigned long)h); LogMode("  asked for", p); return h; }
    LogMode("Display mode", p); D3DCAPS9 c; if (SUCCEEDED(o->GetDeviceCaps(ad, ty, &c)) && (c.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC)) s_maxAniso = c.MaxAnisotropy;
    ResetSamplers(); HookDevice(*out); s_dev = *out;
#ifdef DIAG
    { void** dv = *(void***)*out; g23 = (G23)dv[23]; WritePtr(&dv[23], (void*)D23); g28 = (G29)dv[28]; WritePtr(&dv[28], (void*)D28); g29 = (G29)dv[29]; WritePtr(&dv[29], (void*)D29); }
#endif
#ifdef BENCH
    void** v = *(void***)*out;
#endif
#ifdef BENCH
    if (v[23] != (void*)H23) { o23 = (D23)v[23]; WritePtr(&v[23], (void*)H23); o28 = (D28)v[28]; WritePtr(&v[28], (void*)H28); o29 = (D29)v[29]; WritePtr(&v[29], (void*)H29); }
    o81 = (D81)v[81]; WritePtr(&v[81], (void*)H81); o82 = (D82)v[82]; WritePtr(&v[82], (void*)H82); o83 = (D83)v[83]; WritePtr(&v[83], (void*)H83);
#endif
    HWND win = p->hDeviceWindow ? p->hDeviceWindow : w;
    if (win && win != s_hwnd) { bool own = o_WndProc != nullptr; if (!own) o_WndProc = (WNDPROC)GetWindowLongPtrA(win, GWLP_WNDPROC); s_hwnd = win;
        if (!own) SetWindowLongPtrA(win, GWLP_WNDPROC, (LONG_PTR)Hook_WndProc); }
    { extern void WindowSizeSeen(int, int); RECT c; if (win && GetClientRect(win, &c) && c.right > 0 && c.bottom > 0) WindowSizeSeen(c.right, c.bottom); }
    return h;
}
#ifdef DIAG
// Test builds: ultrawide display modes added to the graphics card's list, so a 16:9 screen can show the game in a 21:9
// or 32:9 window ("cfg uw W H").
static const struct { UINT w, h; } kFakeModes[] = { { 3440, 1440 }, { 2560, 1080 }, { 3200, 900 } };
typedef UINT (WINAPI *ModeCount_t)(IDirect3D9*, UINT, D3DFORMAT); static ModeCount_t o_ModeCount;
typedef HRESULT (WINAPI *EnumModes_t)(IDirect3D9*, UINT, D3DFORMAT, UINT, D3DDISPLAYMODE*); static EnumModes_t o_EnumModes;
static UINT WINAPI Hook_ModeCount(IDirect3D9* o, UINT a, D3DFORMAT f) { UINT n = o_ModeCount(o, a, f); return n ? n + 3 : 0; }
static HRESULT WINAPI Hook_EnumModes(IDirect3D9* o, UINT a, D3DFORMAT f, UINT i, D3DDISPLAYMODE* m) {
    UINT n = o_ModeCount(o, a, f); if (i < n || !m) return o_EnumModes(o, a, f, i, m);
    if (i - n >= 3) return D3DERR_INVALIDCALL;
    HRESULT h = o_EnumModes(o, a, f, 0, m); if (FAILED(h)) return h;
    m->Width = kFakeModes[i - n].w; m->Height = kFakeModes[i - n].h; m->RefreshRate = 120; return D3D_OK;
}
#endif
IUnknown* WINAPI Hook_Direct3DCreate9(UINT sdk) {
    static bool once = false; if (!once) { once = true;
        if (HMODULE m = LoadLibraryA("winmm.dll")) if (auto f = (UINT(WINAPI*)(UINT))GetProcAddress(m, "timeBeginPeriod")) f(1); }   // 1 ms sleeps, needed for even pacing above 60 fps
    IDirect3D9* o = RendererCreate(sdk); if (!o) { Log("Direct3DCreate9 failed"); return nullptr; }
    void** v = *(void***)o; if (v[16] != (void*)Hook_CreateDevice) { o_CreateDevice = (CreateDevice_t)v[16]; WritePtr(&v[16], (void*)Hook_CreateDevice); }
#ifdef DIAG
    if (v[6] != (void*)Hook_ModeCount) { o_ModeCount = (ModeCount_t)v[6]; WritePtr(&v[6], (void*)Hook_ModeCount); o_EnumModes = (EnumModes_t)v[7]; WritePtr(&v[7], (void*)Hook_EnumModes); }
#endif
    return o;
}

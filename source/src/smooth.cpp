// Smoothed frames for online play: every game updates at the same shared rate (60 a second), and a player whose own
// frame rate is higher still sees their own rate, with each frame placed between the last two game updates.
//
// The game draws a frame only after the world has updated (patches.cpp makes it draw on every pass of its loop
// instead, while this is on). Everything that moves reaches the graphics card as named vertex shader constants: the
// model's place (g_mModelToCamWorld), the camera (g_mCamWorldToProject and the other g_mCamWorld... matrices, which are
// relative to the camera), the skinning bones (g_avSkinningMatrices), the camera's own position and the world clock.
// So for every draw this records those constants, finds the same draw in the frame of the update before (the same
// shader, geometry, picture and place on it; among several such draws, the one whose model sits nearest), and draws
// with the two blended by how far the time has moved on towards the next update. The game's own values are put back
// after each draw, so the next update starts from exactly what the game set: only the pictures are in between.
// Particles and other geometry the game writes each update (rather than moves with constants) step at the shared rate.
#include "common.h"
#include <d3d9.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "smooth.h"

uint32_t WorldTicks();
extern float g_tps;

// ------------------------------------------------------------ which constants of each vertex shader move
struct Range { uint16_t reg, cnt; };
struct VsInfo { void* key; uint8_t nr; bool done; short model; uint16_t floats; Range r[14]; };   // model: float offset of g_mModelToCamWorld
enum { kVsSlots = 1 << 14 };
static VsInfo* s_vs;
static bool Moves(const char* n) {
    if (!strncmp(n, "g_m", 3) && n[3] >= 'A' && n[3] <= 'Z') return strcmp(n, "g_mColorControls") != 0;   // matrices: places and cameras
    if (!strncmp(n, "g_av", 4)) return true;                                                     // the skinning bones
    static const char* vec[] = { "g_vCameraPosition", "g_vCameraRight", "g_vCameraUp", "g_vCameraView", "g_vPlayerPos", "g_vModelTranslate",
                                 "g_vEmitterPosition", "g_vInstanceOrigin", "g_fWorldTime", nullptr };
    for (int i = 0; vec[i]; i++) if (!strcmp(n, vec[i])) return true;
    return false;
}
static void Parse(VsInfo* e, const DWORD* t) {
    e->nr = 0; e->model = -1; e->floats = 0; e->done = true;
    if (!t || (t[0] & 0xff00) < 0x0200) return;
    for (size_t i = 1; i < 4096 && t[i] != 0x0000ffff; ) { DWORD op = t[i] & 0xffff; if (op != 0xfffe) break;
        size_t n = (t[i] >> 16) & 0x7fff; const uint8_t* c = (const uint8_t*)(t + i + 1);
        if (n >= 8 && !memcmp(c, "CTAB", 4)) { const uint8_t* b = c + 4; size_t sz = n * 4 - 4;
            uint32_t cnt = *(const uint32_t*)(b + 12), info = *(const uint32_t*)(b + 16);
            for (uint32_t k = 0; k < cnt && info + k * 20 + 20 <= sz && e->nr < 14; k++) { const uint8_t* en = b + info + k * 20;
                uint32_t no = *(const uint32_t*)en; uint16_t set = *(const uint16_t*)(en + 4), reg = *(const uint16_t*)(en + 6), rc = *(const uint16_t*)(en + 8);
                if (no >= sz || set != 2 || !rc || reg + rc > 256) continue;                // float4 registers only
                const char* name = (const char*)b + no; size_t len = strnlen(name, sz - no); if (len >= sz - no || !Moves(name)) continue;
                if (!strcmp(name, "g_mModelToCamWorld")) e->model = (short)(e->floats);
                e->r[e->nr].reg = reg; e->r[e->nr].cnt = rc; e->nr++; e->floats += rc * 4; } }
        i += 1 + n; }
}
static VsInfo* Info(void* vs) {
    if (!vs) return nullptr;
    if (!s_vs) { s_vs = (VsInfo*)calloc(kVsSlots, sizeof(VsInfo)); if (!s_vs) return nullptr; }
    size_t h = ((uintptr_t)vs >> 4) * 2654435761u;
    for (size_t i = 0; i < kVsSlots; i++) { VsInfo& e = s_vs[(h + i) & (kVsSlots - 1)];
        if (e.key == vs && e.done) return &e;
        if (!e.key || e.key == vs) {
            e.key = vs; UINT sz = 0; IDirect3DVertexShader9* v = (IDirect3DVertexShader9*)vs;
            DWORD* b = SUCCEEDED(v->GetFunction(nullptr, &sz)) && sz ? (DWORD*)malloc(sz) : nullptr;
            if (b && SUCCEEDED(v->GetFunction(b, &sz))) Parse(&e, b); else { e.nr = 0; e.model = -1; e.done = true; }
            free(b); return &e; } }
    return nullptr;
}
void SmoothShaderCreated(const DWORD* code, void* vs) {     // a new shader may reuse a freed one's address
    if (!s_vs || !vs) return;
    size_t h = ((uintptr_t)vs >> 4) * 2654435761u;
    for (size_t i = 0; i < kVsSlots; i++) { VsInfo& e = s_vs[(h + i) & (kVsSlots - 1)]; if (!e.key) return; if (e.key == vs) { Parse(&e, code); return; } }
}

// ------------------------------------------------------------ the draws of a frame
struct Rec { uint32_t key; uint32_t off; uint16_t floats; short model; int next; bool used; };
struct Frame {
    Rec* rec; float* f; int n, cap; uint32_t fn, fcap; int* head;      // head: hash of the key -> first draw with it (in order)
    void Clear() { n = 0; fn = 0; if (head) memset(head, 0xff, sizeof(int) * 8192); }
    bool Make() { cap = 8192; fcap = 1 << 20; rec = (Rec*)malloc(sizeof(Rec) * cap); f = (float*)malloc(sizeof(float) * fcap); head = (int*)malloc(sizeof(int) * 8192);
                  if (!rec || !f || !head) { free(rec); free(f); free(head); rec = nullptr; f = nullptr; head = nullptr; return false; } Clear(); return true; }
};
static Frame s_a, s_b; static Frame *s_cur = &s_a, *s_prev = &s_b; static int* s_tail;   // s_tail: last draw with each key in s_cur
static bool s_ready, s_failed;

static bool s_on;                 // this frame is drawn smoothed
static bool s_begun;              // the frame's first draw has been seen
static float s_alpha = 1;         // how far from the update before (0) to the latest one (1)
static uint32_t s_ticks; static LARGE_INTEGER s_fq, s_tickAt; static bool s_havePrev;

// The most frames a second this player can see: their own frame rate, and with VSync on no more than the monitor shows.
// Smoothing is only worth it above the update rate: at the same rate every frame would show the update before.
uint8_t* Profile();
static int DrawCap() {
    static DWORD at; static int hz;
    if (!at || GetTickCount() - at > 2000) { at = GetTickCount(); DEVMODEA dm = {}; dm.dmSize = sizeof dm; hz = EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &dm) ? (int)dm.dmDisplayFrequency : 0; }
    uint8_t* p = Profile(); int c = g_ownRate; if (p && p[0x144] && hz > 1 && hz < c) c = hz; return c;
}
static DWORD s_restAt;             // smoothing gained nothing (no frame fell between updates): off for a while
bool SmoothWanted() {
    static int rateSeen; if (g_activeRate != rateSeen) { rateSeen = g_activeRate; s_restAt = 0; }   // a new rate: check again
    return g_build == 9 && g_simPatched && !s_failed && DrawCap() > g_activeRate && (OnlineTogether() || g_activeRate < g_ownRate) && (!s_restAt || GetTickCount() - s_restAt > 30000); }

static void Begin() {
    s_begun = true; s_on = false;
    if (!SmoothWanted() || g_tps < 1.0f) { s_havePrev = false; return; }
    if (!s_ready) { if (!s_a.Make() || !s_b.Make() || !(s_tail = (int*)malloc(sizeof(int) * 8192))) { s_failed = true; Log("Smoothed frames: not enough memory"); return; } s_ready = true; Log("Smoothed frames on: the game updates %d times a second, frames are drawn up to %d", g_activeRate, DrawCap()); }
    if (!s_fq.QuadPart) QueryPerformanceFrequency(&s_fq);
    LARGE_INTEGER now; QueryPerformanceCounter(&now); uint32_t t = WorldTicks();
    if (t != s_ticks) { Frame* x = s_prev; s_prev = s_cur; s_cur = x; s_havePrev = s_ticks != 0 && t - s_ticks < 8; s_ticks = t; s_tickAt = now; }
    s_cur->Clear(); memset(s_tail, 0xff, sizeof(int) * 8192);
    for (int i = 0; i < s_prev->n; i++) s_prev->rec[i].used = false;     // each frame matches against the update before afresh
    double a = (double)(now.QuadPart - s_tickAt.QuadPart) * g_activeRate / s_fq.QuadPart;
    s_alpha = a < 0 ? 0 : a > 1 ? 1 : (float)a;
    s_on = true;
}
#ifdef DIAG
static long st_frames, st_on, st_draws, st_rec, st_blend, st_nomatch, st_jump, st_full; static double st_alpha;
#define ST(x) (x)
#else
#define ST(x)
#endif
void SmoothPresent() {
#ifdef DIAG
    st_frames++; if (s_on) { st_on++; st_alpha += s_alpha; }
    if (st_frames >= 600 && !st_on) { st_frames = st_draws = st_rec = st_blend = st_nomatch = st_jump = st_full = 0; st_alpha = 0; }
    if (st_frames >= 600) { Log("Smoothed frames: %ld of 600 frames smoothed (average blend %.2f); draws %ld, recorded %ld, blended %ld, no match %ld, jumps %ld, record full %ld",
        st_on, st_on ? st_alpha / st_on : 0, st_draws, st_rec, st_blend, st_nomatch, st_jump, st_full); st_frames = st_on = st_draws = st_rec = st_blend = st_nomatch = st_jump = st_full = 0; st_alpha = 0; }
#endif
    // Frames that fall between updates have a blend above 0. If none did for a few seconds, this screen can't show more
    // frames than there are updates (a window, a monitor's refresh): every frame would just show the update before.
    static int on, between; static DWORD since;
    if (s_on) { on++; if (s_alpha > .05f) between++; }
    if (!since) since = GetTickCount();
    if (GetTickCount() - since > 3000) { if (on > 60 && between * 10 < on) { s_restAt = GetTickCount(); if (!s_restAt) s_restAt = 1;
            static bool told; if (!told) { told = true; Log("Smoothed frames: paused, this screen shows no more frames than there are updates (checked again every 30 s)"); } }
        on = between = 0; since = GetTickCount(); }
    s_begun = false; }

static uint32_t Mix(uint32_t h, uint32_t v) { h ^= v + 0x9e3779b9 + (h << 6) + (h >> 2); return h; }
static float s_true[1024], s_mix[1024];

SmoothDraw::SmoothDraw(IDirect3DDevice9* dev, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5) : d(dev), vi(nullptr) {
    if (!s_begun) Begin();
    if (!s_on) return;
    IDirect3DVertexShader9* vs = nullptr; if (FAILED(d->GetVertexShader(&vs)) || !vs) return;
    VsInfo* v = Info(vs); vs->Release();
    if (!v || !v->nr || v->floats > 1024) return;
    ST(st_draws++);
    // which draw this is: the shader, the geometry and where it goes
    IDirect3DVertexBuffer9* vb = nullptr; UINT off = 0, stride = 0; d->GetStreamSource(0, &vb, &off, &stride);
    IDirect3DIndexBuffer9* ib = nullptr; d->GetIndices(&ib);
    IDirect3DSurface9* rt = nullptr; d->GetRenderTarget(0, &rt); D3DVIEWPORT9 vp = {}; d->GetViewport(&vp);
    uint32_t k = Mix(Mix(Mix((uint32_t)(uintptr_t)v->key, (uint32_t)(uintptr_t)vb), off), (uint32_t)(uintptr_t)ib);
    k = Mix(Mix(Mix(k, (uint32_t)(uintptr_t)rt), vp.X | vp.Y << 16), vp.Width | vp.Height << 16);
    k = Mix(Mix(Mix(Mix(Mix(Mix(k, a0), a1), a2), a3), a4), a5);
    if (vb) vb->Release(); if (ib) ib->Release(); if (rt) rt->Release();
    // the game's values for this draw
    float* t = s_true; int o = 0;
    for (int i = 0; i < v->nr; i++) { d->GetVertexShaderConstantF(v->r[i].reg, t + o, v->r[i].cnt); o += v->r[i].cnt * 4; }
    Frame& c = *s_cur;
    if (c.n < c.cap && c.fn + o <= c.fcap) {
        Rec& r = c.rec[c.n]; r.key = k; r.off = c.fn; r.floats = (uint16_t)o; r.model = v->model; r.next = -1; r.used = false;
        memcpy(c.f + c.fn, t, o * sizeof(float)); c.fn += o;
        int slot = k & 8191; if (c.head[slot] < 0) c.head[slot] = c.n; else if (s_tail[slot] >= 0) c.rec[s_tail[slot]].next = c.n; s_tail[slot] = c.n; c.n++;
        ST(st_rec++);
    } else ST(st_full++);
    if (!s_havePrev || s_alpha >= .999f) return;
    // the same draw in the update before
    Frame& p = *s_prev; int best = -1; float bestD = 1e30f;
    for (int j = p.head[k & 8191], walk = 0; j >= 0 && walk < 256; j = p.rec[j].next, walk++) {
        Rec& q = p.rec[j]; if (q.used || q.key != k || q.floats != o) continue;
        if (v->model < 0) { best = j; break; }
        const float* a = p.f + q.off + v->model, *b = t + v->model; float dd = 0; for (int m = 0; m < 16; m++) dd += fabsf(a[m] - b[m]);
        if (dd < bestD) { bestD = dd; best = j; if (dd < 1e-5f) break; }
    }
    if (best < 0) { ST(st_nomatch++); return; }
    if (v->model >= 0) {                                               // a jump (respawn, teleport): no blending across it
        float size = 0; for (int m = 0; m < 16; m++) size += fabsf(t[v->model + m]);   // big or far models move more per update
        if (bestD > 20.0f + size * .5f) { ST(st_jump++); return; } }
    p.rec[best].used = true;
    const float* a = p.f + p.rec[best].off; float al = s_alpha;
    for (int m = 0; m < o; m++) s_mix[m] = a[m] + (t[m] - a[m]) * al;
    o = 0; for (int i = 0; i < v->nr; i++) { d->SetVertexShaderConstantF(v->r[i].reg, s_mix + o, v->r[i].cnt); o += v->r[i].cnt * 4; }
    vi = v; ST(st_blend++);
}
SmoothDraw::~SmoothDraw() {
    if (!vi) return;
    VsInfo* v = (VsInfo*)vi; int o = 0;
    for (int i = 0; i < v->nr; i++) { d->SetVertexShaderConstantF(v->r[i].reg, s_true + o, v->r[i].cnt); o += v->r[i].cnt * 4; }
}

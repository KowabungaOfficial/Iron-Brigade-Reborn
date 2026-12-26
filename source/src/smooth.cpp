// Smoothed frames for online play: every game updates at the same shared rate (60 a second), and a player whose own
// frame rate is higher still sees their own rate, with each frame placed between the last two game updates.
//
// The game draws a frame only after the world has updated (patches.cpp makes it draw on every pass of its loop
// instead, while this is on). It gives the graphics card everything that moves as named shader constants, and nearly
// all of them are measured from the camera ("CamWorld": the world's axes, with the camera at the origin). So a frame
// between two updates is made by moving the camera to where it is at that moment, and everything else with it:
//   * the camera's own matrix (g_mCamWorldToProject) and directions are blended between the two updates;
//   * whatever stands still in the world (terrain, grass, light positions, the places the ground's textures are laid
//     from) is moved by exactly what the camera has moved since: S below;
//   * particles come with their places in the world, so for them it is the camera's position that is set back. Each also
//     has its speed with it (the game stretches fast ones by it), so their shaders get one instruction more, which puts
//     each particle back to where it was at that moment. A flame or glow that sits on something moving has no speed of
//     its own: its emitter is found in the update before, and blended;
//   * models (g_mModelToCamWorld and the bones, g_avSkinningMatrices) also move by themselves: the same model is
//     looked up in the update before (same shader, geometry and pass; the nearest one in the world) and blended. One that
//     was not there yet, or jumped, is only moved with the camera;
//   * the shadow maps are drawn with the light as the latest update has it, and the pixel shaders' way from the picture
//     to the shadow map is turned back by the same camera move, so shadows stay where they fall.
// Up to 3.5.5 every constant was blended with "the same draw" of the update before. Grass is many patches of the same
// geometry, told apart only by their place, so a patch that came into view shifted all the others by one: they were
// blended with their neighbours and flickered. Particles, whose geometry is new in every update, were found by chance
// or not at all, and then drawn from another camera than the world around them; so were lights and shadows.
// The game's own values and shaders are put back after each draw.
#include "common.h"
#include <d3d9.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "smooth.h"

uint32_t WorldTicks();
extern float g_tps;

// ------------------------------------------------------------ what each shader's constants are
enum Kind : uint8_t {
    kModel,       // g_mModelToCamWorld: a model's place
    kBones,       // g_avSkinningMatrices: inside the model
    kCamera,      // g_mCamWorldToProject: the camera, or a light's own "camera" while its shadow map is drawn
    kFromCam,     // another matrix that starts from CamWorld and goes somewhere fixed in the world (textures, lights)
    kPoint,       // a fixed place, measured from the camera
    kWorldCam,    // the camera's own place in the world
    kEmitter,     // where particles are laid from, in the world
    kGlobal,      // the same for every draw of the camera: blended with its value in the update before
    kFromView,    // pixel shaders: matrices (four rows each) that start from the camera's view and go to a shadow map
    kViewToCam    // pixel shaders: the camera's view to CamWorld
};
enum { gPlayer, gRight, gUp, gView, gTime, gToView, gCount };
struct Range { uint16_t reg, cnt, off; Kind kind; uint8_t gid; };
struct ShInfo { void* key; IDirect3DVertexShader9* timed; uint8_t nr; bool done, vs, noTimed; short model, bones, emitter; uint16_t floats; Range r[16]; };
enum { kShSlots = 1 << 14 };
static ShInfo* s_sh;                              // both kinds of shader, by address
static bool Sort(const char* n, bool vs, Range* r) {
    static const struct { const char* n; Kind k; uint8_t g; signed char only; } t[] = {   // only: 1 vertex shaders, 0 pixel shaders, -1 both
        { "g_mModelToCamWorld", kModel, 0, 1 }, { "g_avSkinningMatrices", kBones, 0, 1 }, { "g_mCamWorldToProject", kCamera, 0, 1 },
        { "g_vInstanceOrigin", kPoint, 0, 1 }, { "g_vEmitterPosition", kEmitter, 0, 1 }, { "g_vModelTranslate", kPoint, 0, 1 }, { "g_vCameraPosition", kWorldCam, 0, -1 },
        { "g_vPointLightPosA", kPoint, 0, -1 }, { "g_vPointLightPosB", kPoint, 0, -1 }, { "g_vProjectedLightPos", kPoint, 0, -1 },
        { "g_vPlayerPos", kGlobal, gPlayer, -1 }, { "g_vCameraRight", kGlobal, gRight, -1 }, { "g_vCameraUp", kGlobal, gUp, -1 }, { "g_vCameraView", kGlobal, gView, -1 },
        { "g_fWorldTime", kGlobal, gTime, -1 }, { "g_mCamWorldToView", kGlobal, gToView, 1 }, { "g_mViewToCamWorld", kViewToCam, 0, 0 },
        { "g_amViewToShadowTexture", kFromView, 0, 0 }, { "g_mViewToShadowTexture0", kFromView, 0, 0 }, { "g_mViewToShadowTexture1", kFromView, 0, 0 } };
    for (auto& e : t) if (!strcmp(n, e.n)) { if (e.only >= 0 && (e.only == 1) != vs) return false; r->kind = e.k; r->gid = e.g; return true; }
    if (!strncmp(n, "g_mCamWorldTo", 13)) { r->kind = kFromCam; r->gid = 0; return true; }
    return false;
}
static void Parse(ShInfo* e, const DWORD* t, bool vs) {
    e->nr = 0; e->model = e->bones = e->emitter = -1; if (e->timed) { e->timed->Release(); e->timed = nullptr; } e->noTimed = false; e->floats = 0; e->done = true; e->vs = vs; bool particle = false; int time = -1;
    if (!t || (t[0] & 0xff00) < 0x0200) return;
    for (size_t i = 1; i < 4096 && t[i] != 0x0000ffff; ) { DWORD op = t[i] & 0xffff; if (op != 0xfffe) break;
        size_t n = (t[i] >> 16) & 0x7fff; const uint8_t* c = (const uint8_t*)(t + i + 1);
        if (n >= 8 && !memcmp(c, "CTAB", 4)) { const uint8_t* b = c + 4; size_t sz = n * 4 - 4;
            uint32_t cnt = *(const uint32_t*)(b + 12), info = *(const uint32_t*)(b + 16);
            for (uint32_t k = 0; k < cnt && info + k * 20 + 20 <= sz && e->nr < 16; k++) { const uint8_t* en = b + info + k * 20;
                uint32_t no = *(const uint32_t*)en; uint16_t set = *(const uint16_t*)(en + 4), reg = *(const uint16_t*)(en + 6), rc = *(const uint16_t*)(en + 8);
                if (no >= sz || set != 2 || !rc || reg + rc > (vs ? 256 : 224)) continue;   // float4 registers only
                const char* name = (const char*)b + no; size_t len = strnlen(name, sz - no); if (len >= sz - no) continue;
                if (!strcmp(name, "g_vParticleTintColor")) particle = true;
                Range r = { reg, rc, e->floats, kModel, 0 }; if (!Sort(name, vs, &r)) continue;
                if ((r.kind == kModel || r.kind == kCamera || r.kind == kFromCam || r.kind == kFromView) && (rc < 4 || rc % 4)) continue;
                if (r.kind == kGlobal && rc > 3) continue;
                if (r.kind == kModel) e->model = e->nr; if (r.kind == kBones) e->bones = e->nr; if (r.kind == kEmitter) e->emitter = e->nr; if (r.kind == kGlobal && r.gid == gTime) time = e->nr;
                e->r[e->nr++] = r; e->floats += rc * 4; } }
        i += 1 + n; }
    if (particle && time >= 0) e->r[time].gid = gCount;   // particles are where the latest update has them: so is their clock (left alone)
}
static ShInfo* Slot(void* sh) {
    if (!s_sh) { s_sh = (ShInfo*)calloc(kShSlots, sizeof(ShInfo)); if (!s_sh) return nullptr; }
    size_t h = ((uintptr_t)sh >> 4) * 2654435761u;
    for (size_t i = 0; i < kShSlots; i++) { ShInfo& e = s_sh[(h + i) & (kShSlots - 1)]; if (!e.key || e.key == sh) return &e; }
    return nullptr;
}
template <class T> static ShInfo* Info(T* sh, bool vs) {
    ShInfo* e = sh ? Slot(sh) : nullptr; if (!e || (e->key == sh && e->done && e->vs == vs)) return e;
    e->key = sh; UINT sz = 0; DWORD* b = SUCCEEDED(sh->GetFunction(nullptr, &sz)) && sz ? (DWORD*)malloc(sz) : nullptr;
    Parse(e, b && SUCCEEDED(sh->GetFunction(b, &sz)) ? b : nullptr, vs); free(b); return e;
}
void SmoothShaderCreated(const DWORD* code, void* sh, bool vs) {     // a new shader may reuse a freed one's address
    if (!s_sh || !sh) return; ShInfo* e = Slot(sh); if (e && e->key == sh) Parse(e, code, vs);
}

// ------------------------------------------------------------ a frame: its cameras, and where its models were
struct V3 { float x, y, z; };
static V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 Unit(V3 a) { float l = sqrtf(Dot(a, a)); return l > 1e-8f ? V3{ a.x / l, a.y / l, a.z / l } : V3{ 0, 0, 0 }; }
struct Look { float m[16], blend[16]; V3 r, u, f, br, bu, bf; bool done; };      // a camera matrix; blended for this frame, with the directions of both
struct Cam { V3 p, dir; int nl; Look l[6]; float g[gCount][12]; bool has[gCount]; };   // the camera of a frame: its place, and all that hangs on it
struct Rec { uint32_t key; uint32_t off; uint16_t floats, bones; int next; bool used; float moved; V3 at; };      // moved: how far since the update before, -1 not known
struct Emit { uint32_t key; V3 at; int n; float p[2][8]; bool used; };      // an emitter: its place, and its first particles' places and speeds
struct Frame {
    Rec* rec; float* f; int n, cap; uint32_t fn, fcap; int* head; bool seen; uint32_t tick; Cam cam; Emit em[512]; int ne;      // tick: the update it shows; head: hash of the key -> first model with it (in order)
    void Clear() { n = 0; fn = 0; ne = 0; seen = false; cam.nl = 0; memset(cam.has, 0, sizeof cam.has); if (head) memset(head, 0xff, sizeof(int) * 8192); }
    bool Make() { cap = 8192; fcap = 1 << 20; rec = (Rec*)malloc(sizeof(Rec) * cap); f = (float*)malloc(sizeof(float) * fcap); head = (int*)malloc(sizeof(int) * 8192);
                  if (!rec || !f || !head) { free(rec); free(f); free(head); rec = nullptr; f = nullptr; head = nullptr; return false; } Clear(); return true; }
};
static Frame s_a, s_b; static Frame *s_cur = &s_a, *s_prev = &s_b; static int* s_tail;   // s_tail: last model with each key in s_cur
static bool s_ready, s_failed, s_hooked;

static bool s_on;                 // this frame is drawn smoothed
static bool s_begun;              // the frame's first draw has been seen
static float s_alpha = 1;         // how far from the update before (0) to the latest one (1)
static uint32_t s_ticks; static LARGE_INTEGER s_fq, s_last; static double s_play; static bool s_havePrev;   // s_play: the moment shown, in updates
static float s_span;              // the time between those two updates, in seconds
static V3 s_emitter;              // where the emitter of the particles being drawn is at this moment
static Look* s_look;              // the camera's matrix as last seen
static Cam *s_cam, *s_was; static V3 s_s;   // the camera being drawn from, the same one in the update before (null: none, or a cut), and how far back it is

// The game puts a frame together on one thread and draws it on another, one frame later: what the world and the renderer
// say while drawing is already the next frame's. So the update each frame shows is noted when it is handed over, with
// the frame, and the camera's place is read from the frame's own copy.
static struct { uint8_t* f; uint32_t tick; } s_given[8]; static volatile LONG s_givenN;
extern "C" { uintptr_t t_handOver; void __cdecl SmoothHandOver() {
    uint8_t* r = *(uint8_t**)(0xd620f8 + g_delta); if (!r) return; LONG n = s_givenN; auto& g = s_given[n & 7]; g.f = *(uint8_t**)(r + 0x6bc); g.tick = WorldTicks(); InterlockedExchange(&s_givenN, n + 1); }
void Stub_HandOver(); }
asm(".globl _Stub_HandOver\n_Stub_HandOver:\n call _SmoothHandOver\n jmp dword ptr [_t_handOver]\n");
bool InstallSmooth() {
    uint8_t* at = (uint8_t*)(0x6e2c9a + g_delta); static const uint8_t copy[8] = { 0x66, 0x0f, 0xd6, 0x86, 0xa8, 0x10, 0, 0 };   // the camera's place, into the frame
    if (at[0] != 0xe8 || (uintptr_t)(at + 5) + *(int32_t*)(at + 1) != 0x6241a0 + g_delta || memcmp((void*)(0x621f78 + g_delta), copy, 8)) { Log("Smoothed frames unavailable: the game's code does not match"); return false; }
    t_handOver = 0x6241a0 + g_delta; int32_t to = (int32_t)((uintptr_t)&Stub_HandOver - (uintptr_t)(at + 5)); extern bool PokeBytes(uintptr_t, const void*, size_t); return s_hooked = PokeBytes((uintptr_t)at + 1, &to, 4);
}
static bool FrameNow(V3* p, V3* dir, uint32_t* tick) {       // the frame being drawn: its camera's place and direction, and the update it shows
    uint8_t* r = *(uint8_t**)(0xd620f8 + g_delta); uint8_t* f = r ? *(uint8_t**)(r + 0x6b4) : nullptr; if (!f || !f[0x40]) return false;    // +40: it shows the world
    LONG n = s_givenN; int i = 1; while (i <= 8 && i <= n && s_given[(n - i) & 7].f != f) i++; if (i > 8 || i > n) return false;
    *tick = s_given[(n - i) & 7].tick; *p = *(V3*)(f + 0x5f0); *dir = *(V3*)(f + 0x5fc); return isfinite(p->x) && isfinite(p->y) && isfinite(p->z);
}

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
    return g_build == 9 && g_simPatched && s_hooked && !s_failed && DrawCap() > g_activeRate && (OnlineTogether() || g_activeRate < g_ownRate) && (!s_restAt || GetTickCount() - s_restAt > 30000); }

#ifdef DIAG
static long st_frames, st_on, st_draws, st_rec, st_blend, st_new, st_full, st_cut, st_look, st_pos, st_posBad, st_along; static double st_alpha;
float g_smoothAlpha; bool g_smoothOn; uint32_t g_smoothTick;
#define ST(x) (x)
#else
#define ST(x)
#endif
static uint32_t s_fresh;           // updates shown since the last look at whether smoothing is worth it
static void Begin() {
    s_begun = true; s_on = false; s_cam = s_was = nullptr; s_look = nullptr;
    if (!SmoothWanted() || g_tps < 1.0f) { s_havePrev = false; return; }
    if (!s_ready) { if (!s_a.Make() || !s_b.Make() || !(s_tail = (int*)malloc(sizeof(int) * 8192))) { s_failed = true; Log("Smoothed frames: not enough memory"); return; } s_ready = true; Log("Smoothed frames on: the game updates %d times a second, frames are drawn up to %d", g_activeRate, DrawCap()); }
    if (!s_fq.QuadPart) QueryPerformanceFrequency(&s_fq);
    LARGE_INTEGER now; QueryPerformanceCounter(&now); V3 p, dir; uint32_t t; if (!FrameNow(&p, &dir, &t)) { s_havePrev = false; s_ticks = 0; return; }
    if (t != s_ticks) { Frame* x = s_prev; s_prev = s_cur; s_cur = x; s_havePrev = s_ticks != 0 && t - s_ticks < 8 && s_prev->seen; s_fresh += t - s_ticks < 8 ? t - s_ticks : 1; s_ticks = t; }
    s_cur->Clear(); memset(s_tail, 0xff, sizeof(int) * 8192); s_cur->seen = true; s_cur->tick = t; s_cur->cam.p = p; s_cur->cam.dir = dir;
    for (int i = 0; i < s_prev->ne; i++) s_prev->em[i].used = false;
    for (int i = 0; i < s_prev->n; i++) s_prev->rec[i].used = false;     // each frame matches against the update before afresh
    // The moment to show moves on with the clock, half an update behind the latest one on average, so that neither a
    // late update nor a late frame is seen. (Counting from when each update arrives gave now and then two frames of the
    // same moment and then a double step, whenever the updates and the frames drifted past each other.)
    double run = (double)(now.QuadPart - s_last.QuadPart) * g_activeRate / s_fq.QuadPart; s_last = now;
    s_play += run; if (!(fabs(s_play - t) < 4)) s_play = t - .5;
    s_play += (t - .5 - s_play) * .03; if (s_play < t - 1.0) s_play = t - 1.0; if (s_play > t) s_play = t;
    double span = s_havePrev ? (double)(t - s_prev->tick) : 1, a = span > 0 ? (s_play - (t - span)) / span : 1;
    s_alpha = a < 0 ? 0 : a > 1 ? 1 : (float)a; s_span = (float)(span / g_activeRate);
    s_cam = &s_cur->cam; s_was = nullptr; s_s = { 0, 0, 0 };
    if (s_havePrev) { V3 d = p - s_prev->cam.p; if (Dot(d, d) > 25.0f * 25.0f || Dot(dir, s_prev->cam.dir) < .7f) ST(st_cut++);      // a cut (or a turn of more than 45 degrees): nothing lies between the two
        else { float k = 1 - s_alpha; s_s = { d.x * k, d.y * k, d.z * k }; s_was = &s_prev->cam; } }
    s_on = true;
}
void SmoothPresent() {
#ifdef DIAG
    g_smoothAlpha = s_alpha; g_smoothOn = s_on; g_smoothTick = s_ticks;
    st_frames++; if (s_on) { st_on++; st_alpha += s_alpha; }
    if (st_frames >= 600) { if (st_on) Log("Smoothed frames: %ld of 600 frames smoothed (average blend %.2f); draws %ld, models %ld, blended %ld, new %ld, record full %ld, cameras not found before %ld, cuts %ld; camera place checked %ld times, wrong %ld; emitters with their particles %ld",
        st_on, st_alpha / st_on, st_draws, st_rec, st_blend, st_new, st_full, st_look, st_cut, st_pos, st_posBad, st_along); st_along = st_frames = st_on = st_draws = st_rec = st_blend = st_new = st_full = st_look = st_cut = st_pos = st_posBad = 0; st_alpha = 0; }
#endif
    // Is it worth it? If this screen showed hardly more frames than there were updates (a window, a monitor's refresh),
    // there is nothing to put between them, and the game may as well show each update as it is.
    static int on; static DWORD since;
    if (s_on) on++;
    if (!since) since = GetTickCount();
    if (GetTickCount() - since > 3000) { if (on > 60 && on < s_fresh * 1.1f) { s_restAt = GetTickCount(); if (!s_restAt) s_restAt = 1;
            static bool told; if (!told) { told = true; Log("Smoothed frames: paused, this screen shows no more frames than there are updates (checked again every 30 s)"); } }
        on = 0; s_fresh = 0; since = GetTickCount(); }
    s_begun = false; }

// ------------------------------------------------------------ the in-between camera
static void Back(const float* m, float* o) {        // a matrix from CamWorld: undo the camera's step back first
    memcpy(o, m, 64); for (int j = 0; j < 4; j++) o[12 + j] = m[12 + j] - (s_s.x * m[j] + s_s.y * m[4 + j] + s_s.z * m[8 + j]);
}
static bool FromTheEye(const float* m) { return fabsf(m[12]) < 1e-3f && fabsf(m[13]) < 1e-3f && fabsf(m[15]) < 1e-3f && fabsf(m[3]) + fabsf(m[7]) + fabsf(m[11]) > .5f; }   // the camera itself, not a light
static void Directions(const float* m, V3* r, V3* u, V3* f) { *r = Unit({ m[0], m[4], m[8] }); *u = Unit({ m[1], m[5], m[9] }); *f = Unit({ m[3], m[7], m[11] }); }
static const float* CameraMatrix(const float* m, float* tmp) {
    if (!FromTheEye(m)) { Back(m, tmp); return tmp; }
    Cam& c = *s_cam; for (int i = c.nl - 1; i >= 0; i--) if (!memcmp(c.l[i].m, m, 64)) { s_look = &c.l[i]; return c.l[i].blend; }
    if (c.nl == 6) { Back(m, tmp); return tmp; }
    Look& l = c.l[c.nl]; memcpy(l.m, m, 64); Directions(m, &l.r, &l.u, &l.f);
#ifdef DIAG
    if (!c.nl && Dot(l.f, c.dir) < .9999f) { static int told; if (told++ < 20) Log("smooth: the frame looks %.3f %.3f %.3f, its camera %.3f %.3f %.3f", c.dir.x, c.dir.y, c.dir.z, l.f.x, l.f.y, l.f.z); }
#endif
    Look* o = s_was && c.nl < s_was->nl ? &s_was->l[c.nl] : nullptr;                 // the same one of the update before
    if (o && (Dot(o->f, l.f) < .5f || fabsf(o->m[14] - m[14]) > .01f * fabsf(m[14]) + 1e-4f)) o = nullptr;
    if (!o && s_was) for (int i = 0; i < s_was->nl && !o; i++) if (Dot(s_was->l[i].f, l.f) > .9f && fabsf(s_was->l[i].m[14] - m[14]) < .001f * fabsf(m[14]) + 1e-5f) o = &s_was->l[i];
    c.nl++; for (int i = 0; i < 16; i++) l.blend[i] = o ? o->m[i] + (m[i] - o->m[i]) * s_alpha : m[i];
    if (!o) ST(st_look++);
    else for (int j = 0; j < 4; j++) { float x = 0, y = 0, z = 0; for (int i = 0; i < 12; i += 4) { x += o->m[i + j] * o->m[i + j]; y += m[i + j] * m[i + j]; z += l.blend[i + j] * l.blend[i + j]; }    // a turn, not a cut across: the same field of view
        if (z > 1e-12f) { x = sqrtf(x); y = sqrtf(y); z = (x + (y - x) * s_alpha) / sqrtf(z); for (int i = 0; i < 12; i += 4) l.blend[i + j] *= z; } }
    Directions(l.blend, &l.br, &l.bu, &l.bf); s_look = &l; return l.blend;
}
// The way from the in-between camera's view to the latest update's view (rows; x right, y up, z towards the viewer).
static void ViewToView(const Look& l, float a[4][4]) {
    V3 b[3] = { l.br, l.bu, { -l.bf.x, -l.bf.y, -l.bf.z } }, n[3] = { l.r, l.u, { -l.f.x, -l.f.y, -l.f.z } };
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) a[i][j] = Dot(b[i], n[j]); a[i][3] = 0; }
    for (int j = 0; j < 3; j++) a[3][j] = -Dot(s_s, n[j]); a[3][3] = 1;
}

static float s_true[1024], s_mix[1024], s_pTrue[256], s_pMix[256];

static uint32_t Mix(uint32_t h, uint32_t v) { h ^= v + 0x9e3779b9 + (h << 6) + (h >> 2); return h; }
// ------------------------------------------------------------ particles
static float s_timeWas[4];
enum { kTimeReg = 255 };             // the vertex shader constant that says how far back particles are put (seconds, negative)
// The same shader with one instruction more. All of the game's particle shaders begin with the particle's place,
// "add r, emitter, v(binormal0)"; after it goes "mad r, v(binormal2: speed), time, r".
static IDirect3DVertexShader9* Timed(IDirect3DDevice9* d, IDirect3DVertexShader9* vs, ShInfo* v) {
    if (v->timed || v->noTimed) return v->timed; v->noTimed = true;
    UINT sz = 0; if (FAILED(vs->GetFunction(nullptr, &sz)) || sz < 16 || sz > 65536) return nullptr;
    DWORD* c = (DWORD*)malloc(sz + 20); if (!c) return nullptr; size_t n = sz / 4, at = 0; int place = -1, speed = -1, found = 0; const DWORD em = v->r[v->emitter].reg;
    if (SUCCEEDED(vs->GetFunction(c, &sz)) && c[0] == 0xfffe0300) for (size_t i = 1; i < n && (c[i] & 0xffff) != 0xffff; ) {
        DWORD op = c[i] & 0xffff; if (op == 0xfffe) { i += 1 + ((c[i] >> 16) & 0x7fff); continue; } size_t len = (c[i] >> 24) & 15; if (i + len >= n) { found = 9; break; }
        if (op == 31 && (c[i + 1] & 31) == D3DDECLUSAGE_BINORMAL) { int u = (c[i + 1] >> 16) & 15, reg = c[i + 2] & 0x7ff; if (u == 0) place = reg; if (u == 2) speed = reg; }
        else if (op != 31 && op != 81) for (size_t k = 2; k <= len; k++) if ((c[i + k] & 0x700007ff) == (0x20000000 | em)) { found++;    // reads the emitter's place
            if (op == 2 && len == 3 && k == 2 && !(c[i + 1] & 0x70001800) && (c[i + 3] & 0x70001fff) == (0x10000000u | place)) at = i; else found = 9; }
        i += 1 + len; }
    if (found == 1 && at && speed >= 0) {
        size_t e = at + 4; memmove(c + e + 5, c + e, (n - e) * 4); DWORD dst = c[at + 1];
        c[e] = 0x04000004; c[e + 1] = dst; c[e + 2] = (c[at + 3] & ~0x7ffu) | speed; c[e + 3] = 0xa0000000 | kTimeReg; c[e + 4] = 0x80e40000 | (dst & 0x7ff);
        if (FAILED(d->CreateVertexShader(c, &v->timed))) v->timed = nullptr;
    }
    if (!v->timed) { static bool told; if (!told) { told = true; Log("Smoothed frames: a particle shader is not as expected, its particles step with the updates"); } }
    free(c); return v->timed;
}
// Where the emitter is at this moment. Most leave their particles where they are in the world, whatever they do
// themselves; some carry them along. Which one it is shows in the first particles: what holds still, their places in the
// world or their places from the emitter.
static void Emitter(IDirect3DDevice9* d, const ShInfo* v, const float* c) {
    s_emitter = { c[0], c[1], c[2] }; Frame& f = *s_cur; if (f.ne >= 512) return;
    Emit& e = f.em[f.ne]; e.at = s_emitter; e.n = 0; e.used = false; uint32_t k = (uint32_t)(uintptr_t)v->key;
    for (DWORD i = 0; i < 4; i++) { IDirect3DBaseTexture9* t = nullptr; d->GetTexture(i, &t); k = Mix(k, (uint32_t)(uintptr_t)t); if (t) t->Release(); }
    IDirect3DSurface9* rt = nullptr; d->GetRenderTarget(0, &rt); k = Mix(k, (uint32_t)(uintptr_t)rt); if (rt) rt->Release(); e.key = k; f.ne++;
    UINT cnt = 0, per = 0, off = 0, st = 0; d->GetStreamSourceFreq(0, &cnt); d->GetStreamSourceFreq(1, &per);
    if (per == (D3DSTREAMSOURCE_INSTANCEDATA | 1u) && (cnt & D3DSTREAMSOURCE_INDEXEDDATA)) { cnt &= 0x3fffffff; IDirect3DVertexBuffer9* vb = nullptr; d->GetStreamSource(1, &vb, &off, &st);
        int take = cnt > 2 ? 2 : (int)cnt; void* m = nullptr;
        if (vb && st == 64 && take && SUCCEEDED(vb->Lock(off, st * take, &m, D3DLOCK_NOOVERWRITE)) && m) { for (int i = 0; i < take; i++) { memcpy(e.p[i], (float*)m + i * 16, 16); memcpy(e.p[i] + 4, (float*)m + i * 16 + 8, 16); } e.n = take; vb->Unlock(); }
        if (vb) vb->Release(); }
    if (!s_was) return;
    Emit* o = nullptr; float best = 16;                    // the same one in the update before: the nearest
    for (int i = 0; i < s_prev->ne; i++) { Emit& p = s_prev->em[i]; if (p.key != k || p.used) continue; V3 dv = e.at - p.at; float dd = Dot(dv, dv); if (dd < best) { best = dd; o = &p; } }
    if (!o) return; o->used = true; if (best < 1e-7f) return;
    float still = 1e9f, along = 1e9f; V3 mv = e.at - o->at;
    for (int i = 0; i < e.n; i++) for (int j = 0; j < o->n; j++) { const float *a = e.p[i], *b = o->p[j];
        V3 r = { a[0] - b[0] - a[4] * s_span, a[1] - b[1] - a[5] * s_span, a[2] - b[2] - a[6] * s_span }, w = { r.x + mv.x, r.y + mv.y, r.z + mv.z };
        float x = Dot(r, r), y = Dot(w, w); if (x < along) along = x; if (y < still) still = y; }
    if (along < still * .25f) { float q = 1 - s_alpha; s_emitter = { c[0] - mv.x * q, c[1] - mv.y * q, c[2] - mv.z * q }; ST(st_along++); }
}

// All of a shader's constants but the models': from the game's (t) to this frame's (m).
static void Turn(const ShInfo* v, const float* t, float* m) {
    for (int i = 0; i < v->nr; i++) { const Range& r = v->r[i]; const float* a = t + r.off; float* o = m + r.off; int n = r.cnt * 4;
        switch (r.kind) {
        case kCamera: { float tmp[16]; memcpy(o, CameraMatrix(a, tmp), 64); if (n > 16) memcpy(o + 16, a + 16, (n - 16) * 4); break; }
        case kEmitter: memcpy(o, a, n * 4); memcpy(o, &s_emitter, 12); break;
        case kFromCam: Back(a, o); if (n > 16) memcpy(o + 16, a + 16, (n - 16) * 4); break;
        case kPoint: memcpy(o, a, n * 4); o[0] += s_s.x; o[1] += s_s.y; o[2] += s_s.z; break;
        case kWorldCam:
#ifdef DIAG
            st_pos++; if (fabsf(a[0] - s_cam->p.x) + fabsf(a[1] - s_cam->p.y) + fabsf(a[2] - s_cam->p.z) > .001f) { st_posBad++; static int told; static DWORD at; if (GetTickCount() - at > 1000) { at = GetTickCount(); told = 0; } if (told++ < 3) Log("smooth: %s %p a %.2f was %.3f %.3f %.3f emitter %d;", v->vs ? "vs" : "ps", v->key, s_alpha, s_was ? s_was->p.x : 0, s_was ? s_was->p.y : 0, s_was ? s_was->p.z : 0, v->emitter), Log("smooth: camera place %.3f %.3f %.3f, a draw has %.3f %.3f %.3f", s_cam->p.x, s_cam->p.y, s_cam->p.z, a[0], a[1], a[2]); }
#endif
            memcpy(o, a, n * 4); o[0] -= s_s.x; o[1] -= s_s.y; o[2] -= s_s.z; break;
        case kGlobal: { memcpy(o, a, n * 4); if (r.gid >= gCount) break;
            if (!s_cam->has[r.gid]) { s_cam->has[r.gid] = true; memset(s_cam->g[r.gid], 0, sizeof s_cam->g[0]); memcpy(s_cam->g[r.gid], a, n * 4); }
            if (s_was && s_was->has[r.gid]) { const float* b = s_was->g[r.gid]; for (int k = 0; k < n; k++) o[k] = b[k] + (a[k] - b[k]) * s_alpha; }
            break; }
        case kFromView: case kViewToCam: { memcpy(o, a, n * 4); if (!s_look) break; float w[4][4]; ViewToView(*s_look, w);
#ifdef DIAG
            if (r.kind == kViewToCam) { static int told; if (told++ < 3) Log("smooth: view to world rows %.3f %.3f %.3f / %.3f %.3f %.3f / %.3f %.3f %.3f; right %.3f %.3f %.3f up %.3f %.3f %.3f forward %.3f %.3f %.3f", a[0], a[1], a[2], a[4], a[5], a[6], a[8], a[9], a[10],
                s_look->r.x, s_look->r.y, s_look->r.z, s_look->u.x, s_look->u.y, s_look->u.z, s_look->f.x, s_look->f.y, s_look->f.z); }
#endif
            if (r.kind == kViewToCam) { for (int x = 0; x < 3 && x < r.cnt; x++) for (int j = 0; j < 3; j++) o[x * 4 + j] = w[x][0] * a[j] + w[x][1] * a[4 + j] + (r.cnt > 2 ? w[x][2] * a[8 + j] : 0); break; }
            for (int k = 0; k + 16 <= n; k += 16) for (int x = 0; x < 4; x++) for (int j = 0; j < 4; j++) o[k + x * 4 + j] = w[x][0] * a[k + j] + w[x][1] * a[k + 4 + j] + w[x][2] * a[k + 8 + j] + w[x][3] * a[k + 12 + j];
            break; }
        default: break; } }
}

SmoothDraw::SmoothDraw(IDirect3DDevice9* dev, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5) : d(dev), vi(nullptr), pi(nullptr), game(nullptr) {
    if (!s_begun) Begin();
    if (!s_on) return;
    IDirect3DVertexShader9* vs = nullptr; if (FAILED(d->GetVertexShader(&vs)) || !vs) return;
    ShInfo* v = Info(vs, true); vs->Release(); if (!v) return;
    IDirect3DPixelShader9* ps = nullptr; d->GetPixelShader(&ps); ShInfo* q = ps ? Info(ps, false) : nullptr; if (ps) ps->Release();
    if (v->floats > 1024 || (!v->nr && (!q || !q->nr))) return;
    if (!s_cam) return;
    ST(st_draws++);
    const float* t = s_true; for (int i = 0; i < v->nr; i++) d->GetVertexShaderConstantF(v->r[i].reg, s_true + v->r[i].off, v->r[i].cnt);
    int best = -1; const int mo = v->model >= 0 ? v->r[v->model].off : 0, bo = v->bones >= 0 ? v->r[v->bones].off : 0; const int bf = v->bones >= 0 ? v->r[v->bones].cnt * 4 : 0;
    if (v->model >= 0) {
        // which model this is: the shader, the geometry and where it is drawn to
        IDirect3DVertexBuffer9* vb = nullptr; UINT off = 0, stride = 0; d->GetStreamSource(0, &vb, &off, &stride);
        IDirect3DIndexBuffer9* ib = nullptr; d->GetIndices(&ib);
        IDirect3DSurface9* rt = nullptr; d->GetRenderTarget(0, &rt); D3DVIEWPORT9 vp = {}; d->GetViewport(&vp);
        uint32_t k = Mix(Mix(Mix((uint32_t)(uintptr_t)v->key, (uint32_t)(uintptr_t)vb), off), (uint32_t)(uintptr_t)ib);
        k = Mix(Mix(Mix(k, (uint32_t)(uintptr_t)rt), vp.X | vp.Y << 16), vp.Width | vp.Height << 16);
        k = Mix(Mix(Mix(Mix(Mix(Mix(k, a0), a1), a2), a3), a4), a5);
        if (vb) vb->Release(); if (ib) ib->Release(); if (rt) rt->Release();
        const float* mm = t + mo; V3 at = { mm[12] + s_cam->p.x, mm[13] + s_cam->p.y, mm[14] + s_cam->p.z };     // its place in the world
        Frame& c = *s_cur; int need = 16 + bf, mine = -1;
        if (c.n < c.cap && c.fn + need <= c.fcap) {
            Rec& r = c.rec[c.n]; r.key = k; r.off = c.fn; r.floats = 16; r.bones = (uint16_t)bf; r.next = -1; r.used = false; r.at = at; r.moved = -1;
            memcpy(c.f + c.fn, mm, 64); if (bf) memcpy(c.f + c.fn + 16, t + bo, bf * 4); c.fn += need;
            int slot = k & 8191; if (c.head[slot] < 0) c.head[slot] = c.n; else if (s_tail[slot] >= 0) c.rec[s_tail[slot]].next = c.n; s_tail[slot] = c.n; mine = c.n++;
            ST(st_rec++);
        } else ST(st_full++);
        // The same model in the update before: the nearest one in the world. One that stood still (or moved slowly) can't be
        // far away now: a fence post just come into view must not be taken for its neighbour.
        if (s_was) {
            Frame& p = *s_prev; float bestD = 1e30f;
            for (int j = p.head[k & 8191], walk = 0; j >= 0 && walk < 256; j = p.rec[j].next, walk++) {
                Rec& o = p.rec[j]; if (o.used || o.key != k || o.bones != bf) continue;
                V3 dv = at - o.at; float most = o.moved < 0 ? 4 : o.moved * 1.5f + 1; if (Dot(dv, dv) > most * most) continue; const float* a = p.f + o.off; float dd = sqrtf(Dot(dv, dv)); for (int m = 0; m < 12; m++) dd += .1f * fabsf(a[m] - mm[m]);
                if (dd < bestD) { bestD = dd; best = j; if (dd < 1e-5f) break; }
            }
            if (best < 0) ST(st_new++);
            else { p.rec[best].used = true; if (mine >= 0) { V3 dv = at - p.rec[best].at; c.rec[mine].moved = sqrtf(Dot(dv, dv)); } }
        }
    }
    if (!s_was || s_alpha >= .999f) {          // nothing to go back to: only remember the camera for the next update
        if (v->emitter >= 0) Emitter(d, v, t + v->r[v->emitter].off);
        for (int i = 0; i < v->nr; i++) { const Range& r = v->r[i]; float tmp[16]; if (r.kind == kCamera) CameraMatrix(t + r.off, tmp);
            else if (r.kind == kGlobal && r.gid < gCount && !s_cam->has[r.gid]) { s_cam->has[r.gid] = true; memset(s_cam->g[r.gid], 0, sizeof s_cam->g[0]); memcpy(s_cam->g[r.gid], t + r.off, r.cnt * 16); } }
        return; }
    if (v->nr) {
        if (v->emitter >= 0) { Emitter(d, v, t + v->r[v->emitter].off);
            IDirect3DVertexShader9* own = (IDirect3DVertexShader9*)v->key; if (IDirect3DVertexShader9* x = Timed(d, own, v)) { const float back[4] = { -(1 - s_alpha) * s_span, 0, 0, 0 };
                d->GetVertexShaderConstantF(kTimeReg, s_timeWas, 1); d->SetVertexShader(x); d->SetVertexShaderConstantF(kTimeReg, back, 1); game = own; } }
        Turn(v, t, s_mix);
        if (v->model >= 0) { const float* a = best >= 0 ? s_prev->f + s_prev->rec[best].off : nullptr; const float* mm = t + mo; float* o = s_mix + mo; memcpy(o, mm, v->r[v->model].cnt * 16);
            if (a) {                           // blended in the world, then measured from the in-between camera
                V3 b = s_prev->rec[best].at; float k = 1 - s_alpha;
                for (int m = 0; m < 12; m++) o[m] = a[m] + (mm[m] - a[m]) * s_alpha;
                o[12] = mm[12] + s_s.x - (mm[12] + s_cam->p.x - b.x) * k; o[13] = mm[13] + s_s.y - (mm[13] + s_cam->p.y - b.y) * k; o[14] = mm[14] + s_s.z - (mm[14] + s_cam->p.z - b.z) * k;
                ST(st_blend++);
            } else { o[12] += s_s.x; o[13] += s_s.y; o[14] += s_s.z; }
            if (bf) for (int m = 0; m < bf; m++) s_mix[bo + m] = a ? a[16 + m] + (t[bo + m] - a[16 + m]) * s_alpha : t[bo + m];
        } else if (bf) memcpy(s_mix + bo, t + bo, bf * 4);
        for (int i = 0; i < v->nr; i++) d->SetVertexShaderConstantF(v->r[i].reg, s_mix + v->r[i].off, v->r[i].cnt);
        vi = v;
    }
    if (q && q->nr && q->floats <= 256) {
        for (int i = 0; i < q->nr; i++) d->GetPixelShaderConstantF(q->r[i].reg, s_pTrue + q->r[i].off, q->r[i].cnt);
        Turn(q, s_pTrue, s_pMix);
        for (int i = 0; i < q->nr; i++) d->SetPixelShaderConstantF(q->r[i].reg, s_pMix + q->r[i].off, q->r[i].cnt);
        pi = q;
    }
}
SmoothDraw::~SmoothDraw() {
    if (game) { d->SetVertexShader((IDirect3DVertexShader9*)game); d->SetVertexShaderConstantF(kTimeReg, s_timeWas, 1); }
    if (ShInfo* v = (ShInfo*)vi) for (int i = 0; i < v->nr; i++) d->SetVertexShaderConstantF(v->r[i].reg, s_true + v->r[i].off, v->r[i].cnt);
    if (ShInfo* q = (ShInfo*)pi) for (int i = 0; i < q->nr; i++) d->SetPixelShaderConstantF(q->r[i].reg, s_pTrue + q->r[i].off, q->r[i].cnt);
}

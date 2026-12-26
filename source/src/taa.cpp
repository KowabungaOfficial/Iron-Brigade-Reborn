// Temporal anti-aliasing (off by default).
//
// How the game draws a frame (Direct3D 9): a depth pass into a 32-bit float picture (z/w), the scene in colour into an
// 8-bit picture that stores HDR as RGB divided by alpha (alpha = 1 / max(r, g, b, 1)), and then one composite pass
// (bloom, colour grading, filmic tone curve, depth of field, vignette) that reads the scene picture and the depth. At
// 2x and 4x supersampling all of this is drawn at the larger size and scaled down after the composite and FXAA.
//
// TAA here:
//   * Every draw of the scene (a vertex shader with the camera matrix g_mCamWorldToProject, into the scene's own depth
//     buffer) is moved by a different fraction of a pixel each frame (a Halton 2,3 pattern): the camera matrix the game
//     set is changed for that draw only and put back after it.
//   * A pass of our own blends the picture with the previous result (the history), moved to where each pixel was last
//     frame. That uses the depth and the camera of both frames (the matrices are relative to the camera, so the
//     camera's own movement comes from g_vCameraPosition). The history is limited to the colours around each pixel,
//     which stops ghosting.
//   * Without supersampling it runs right before the composite, on the scene picture, and the composite reads the
//     result. It works on the encoded pixels there, as the game's own composite does: blending those weights each
//     pixel by 1 / brightness, which keeps bright highlights from flickering.
//   * With supersampling it runs at the screen's own size where the game scales the finished picture down (the step
//     before the menus and HUD are drawn), reading the large picture through the filter that scales it. That keeps
//     its two pictures at screen size: the game is a 32-bit program and two pictures at the supersampled size (265 MB
//     at 4K with 4x) would not fit next to its own.
//   * TAA Sharpness (0 to 100, 0 = none): a second pass sharpens the result the way AMD's contrast adaptive sharpening
//     does, less where the picture already has strong contrast. It writes a third picture that only the game reads:
//     the history stays unsharpened, so sharpening never builds up from frame to frame.
// The shaders are compiled when first needed with Windows' own d3dcompiler_47.dll.
#include "common.h"
#include <d3d9.h>
#include <d3dcompiler.h>
#include "taa.h"
#include <string.h>
#include <stdlib.h>

int ShaderConst(const DWORD* t, const char* name, int* cls, int* count);   // overlay.cpp

// ------------------------------------------------------------ what each shader is (by its constant table)
struct Kind { void* key; short cam, pos; signed char src, dep; bool composite, blit; };
enum { kSlots = 1 << 15 };
static Kind* s_vs; static Kind* s_ps;
static Kind* Slot(Kind* t, void* k) { size_t h = ((uintptr_t)k >> 4) * 2654435761u; for (size_t i = 0; i < kSlots; i++) { Kind& e = t[(h + i) & (kSlots - 1)]; if (e.key == k || !e.key) return &e; } return nullptr; }
static bool HasName(const DWORD* t, const char* n) { int c; return ShaderConst(t, n, &c, nullptr) >= 0; }
static void Classify(Kind* e, const DWORD* code, bool vs) {
    e->cam = e->pos = -1; e->src = e->dep = -1; e->composite = e->blit = false; int cls = 0;
    if (vs) {
        int r = ShaderConst(code, "g_mCamWorldToProject", &cls, nullptr); if (r >= 0 && cls == 2) e->cam = (short)r;   // stored by rows
        r = ShaderConst(code, "g_vCameraPosition", &cls, nullptr); if (r >= 0) e->pos = (short)r;
    } else if (HasName(code, "g_GammaExponent") && HasName(code, "g_mColorControls") && HasName(code, "g_vFilmicParams1")) {
        int s = ShaderConst(code, "g_samSourceA", &cls, nullptr), z = ShaderConst(code, "g_samScreenDepth", &cls, nullptr);
        if (s >= 0 && s < 16 && z >= 0 && z < 16) { e->composite = true; e->src = (signed char)s; e->dep = (signed char)z; }
    } else if (HasName(code, "g_samSourceA") && HasName(code, "g_vImageBlendColor") && !HasName(code, "g_samSourceB")) {
        int s = ShaderConst(code, "g_samSourceA", &cls, nullptr); if (s >= 0 && s < 16) { e->blit = true; e->src = (signed char)s; }   // a plain copy
    }
}
static Kind* Lookup(void* sh, bool vs) {
    Kind*& t = vs ? s_vs : s_ps; if (!sh) return nullptr;
    if (!t) { t = (Kind*)calloc(kSlots, sizeof(Kind)); if (!t) return nullptr; }
    Kind* e = Slot(t, sh); if (!e) return nullptr; if (e->key == sh) return e;
    // made while the hooks were out (or before): read its code back
    UINT sz = 0; HRESULT h = vs ? ((IDirect3DVertexShader9*)sh)->GetFunction(nullptr, &sz) : ((IDirect3DPixelShader9*)sh)->GetFunction(nullptr, &sz);
    DWORD* b = SUCCEEDED(h) && sz ? (DWORD*)malloc(sz) : nullptr; e->key = sh; e->cam = e->pos = -1; e->src = e->dep = -1; e->composite = e->blit = false;
    if (b) { if (SUCCEEDED(vs ? ((IDirect3DVertexShader9*)sh)->GetFunction(b, &sz) : ((IDirect3DPixelShader9*)sh)->GetFunction(b, &sz))) Classify(e, b, vs); free(b); }
    return e;
}
void TaaShaderCreated(const DWORD* code, void* sh, bool vs) {
    Kind*& t = vs ? s_vs : s_ps; if (!t) { t = (Kind*)calloc(kSlots, sizeof(Kind)); if (!t) return; }
    Kind* e = Slot(t, sh); if (!e) return; e->key = sh; Classify(e, code, vs);
}

// ------------------------------------------------------------ state
static Kind* s_curVs; static Kind* s_curPs;
static bool s_dsScene;                                   // the depth buffer bound now is the scene's
static UINT s_sceneW, s_sceneH;                          // size of the scene picture (from the last composite)
static UINT s_bbW, s_bbH;                                // the screen's size (the back buffer)
static int s_mode;                                       // 1 before the composite, 2 where the picture is scaled down
static UINT s_taaW, s_taaH;                              // size TAA works at
static IDirect3DBaseTexture9* s_depthTex;                // this frame's depth picture (mode 2)
static float s_jx, s_jy;                                 // this frame's offset, in normalized device units
static int s_seq;
static bool s_haveM, s_havePos, s_prevOk, s_didResolve; static float s_M[16], s_Mp[16], s_pos[3], s_posp[3];
static IDirect3DTexture9* s_tex[2]; static int s_cur; static UINT s_texW, s_texH; static D3DFORMAT s_texF;
static IDirect3DTexture9* s_sharpTex;                    // the sharpened picture the game reads (TAA Sharpness above 0)
static IDirect3DPixelShader9* s_ps9; static IDirect3DPixelShader9* s_psSharp; static IDirect3DStateBlock9* s_sb; static bool s_failed; static IDirect3DDevice9* s_dev;
static bool s_wasOn;

void TaaSetVS(void* v) { s_curVs = cfg.taa ? Lookup(v, true) : nullptr; }
void TaaSetPS(void* p) { s_curPs = cfg.taa ? Lookup(p, false) : nullptr; }
void TaaSetDS(void* s) {
    s_dsScene = false; if (!s || !s_sceneW) return;
    D3DSURFACE_DESC d; if (SUCCEEDED(((IDirect3DSurface9*)s)->GetDesc(&d))) s_dsScene = d.Width == s_sceneW && d.Height == s_sceneH;
}
void TaaDeviceLost() {
    for (auto& t : s_tex) if (t) { t->Release(); t = nullptr; }
    if (s_sharpTex) { s_sharpTex->Release(); s_sharpTex = nullptr; }
    if (s_sb) { s_sb->Release(); s_sb = nullptr; }
    s_texW = s_texH = 0; s_prevOk = false;
}

// ------------------------------------------------------------ the resolve shader
static const char kHlsl[] =
"sampler2D sCur : register(s0); sampler2D sHis : register(s1); sampler2D sDep : register(s2);\n"
"float4 cPx : register(c0); float4 cJit : register(c1);\n"
"float4 cR0 : register(c2); float4 cR1 : register(c3); float4 cR2 : register(c4); float4 cR3 : register(c5);\n"
"float4 cPrm : register(c6);\n"
"float4 T(sampler2D s, float2 uv) { return tex2Dlod(s, float4(uv, 0, 0)); }\n"
// Catmull-Rom in five bilinear fetches (keeps the history sharp)
"float4 Hist(float2 uv) {\n"
"  float2 p = uv * cPx.zw; float2 c1 = floor(p - 0.5) + 0.5; float2 f = p - c1;\n"
"  float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)); float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);\n"
"  float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)); float2 w3 = f * f * (-0.5 + 0.5 * f);\n"
"  float2 w12 = w1 + w2; float2 t12 = (c1 + w2 / w12) * cPx.xy; float2 t0 = (c1 - 1.0) * cPx.xy; float2 t3 = (c1 + 2.0) * cPx.xy;\n"
"  float4 r = T(sHis, float2(t12.x, t0.y)) * (w12.x * w0.y) + T(sHis, float2(t0.x, t12.y)) * (w0.x * w12.y)\n"
"           + T(sHis, t12) * (w12.x * w12.y) + T(sHis, float2(t3.x, t12.y)) * (w3.x * w12.y) + T(sHis, float2(t12.x, t3.y)) * (w12.x * w3.y);\n"
"  return r / (w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y);\n"
"}\n"
"float Near(float a, float b) { return a <= 0 ? b : b <= 0 ? a : min(a, b); }\n"
"float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
"  float2 dx = float2(cPx.x, 0), dy = float2(0, cPx.y);\n"
"  float4 c = T(sCur, uv);\n"
"  float4 a = T(sCur, uv - dx), b = T(sCur, uv + dx), u = T(sCur, uv - dy), v = T(sCur, uv + dy);\n"
"  float4 e = T(sCur, uv - dx - dy), g = T(sCur, uv + dx - dy), h = T(sCur, uv - dx + dy), k = T(sCur, uv + dx + dy);\n"
"  float4 mnC = min(c, min(min(a, b), min(u, v))), mxC = max(c, max(max(a, b), max(u, v)));\n"
"  float4 mn = min(mnC, min(min(e, g), min(h, k))), mx = max(mxC, max(max(e, g), max(h, k)));\n"
"  mn = (mn + mnC) * 0.5; mx = (mx + mxC) * 0.5;\n"                        // rounded neighbourhood box
// the nearest surface around the pixel decides where it was (cleaner edges on things in front)
"  float d = Near(Near(Near(Near(T(sDep, uv).r, T(sDep, uv - dx).r), T(sDep, uv + dx).r), T(sDep, uv - dy).r), T(sDep, uv + dy).r);\n"
"  if (d <= 0) d = cPrm.z;\n"                                              // sky: far away
"  float2 n = float2(uv.x * 2 - 1, 1 - uv.y * 2) - cJit.xy;\n"
"  float4 q = n.x * cR0 + n.y * cR1 + d * cR2 + cR3;\n"
// (the history holds the picture without this frame's offset: it is put back, or the whole picture would shake by it)
"  float2 pn = q.xy / q.w + cJit.xy; float2 pu = float2(pn.x * 0.5 + 0.5, 0.5 - pn.y * 0.5);\n"
"  float4 hi = clamp(Hist(pu), mn, mx);\n"
"  float w = cPrm.x;\n"
"  if (q.w <= 0 || pu.x < 0 || pu.y < 0 || pu.x > 1 || pu.y > 1) w = 0;\n"
"  return lerp(c, hi, w);\n"
"}\n";

// Contrast adaptive sharpening on the cross of 5 pixels around each one. The scene picture (before the composite) holds
// HDR colour as RGB divided by alpha: it is unpacked and squeezed into 0..1 to sharpen, then packed the same way again.
static const char kSharpHlsl[] =
"sampler2D sSrc : register(s0);\n"
"float4 cPx : register(c0); float4 cSh : register(c1);\n"     // cSh.x: peak (negative), cSh.y: 1 = the packed scene picture
"float4 T(float2 uv) { return tex2Dlod(sSrc, float4(uv, 0, 0)); }\n"
"float3 In(float4 p) { if (cSh.y < 0.5) return p.rgb; float3 c = p.rgb / max(p.a, 1.0 / 64); return c / (1 + max(max(c.r, c.g), c.b)); }\n"
"float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
"  float2 dx = float2(cPx.x, 0), dy = float2(0, cPx.y);\n"
"  float4 p = T(uv);\n"
"  float3 c = In(p), n = In(T(uv - dy)), s = In(T(uv + dy)), w = In(T(uv - dx)), e = In(T(uv + dx));\n"
"  float3 mn = min(c, min(min(n, s), min(w, e))), mx = max(c, max(max(n, s), max(w, e)));\n"
"  float3 amp = sqrt(saturate(min(mn, 1 - mx) / max(mx, 1.0 / 256)));\n"
"  float3 wt = amp * cSh.x;\n"
"  float3 r = saturate((c + (n + s + w + e) * wt) / (1 + 4 * wt));\n"
"  if (cSh.y < 0.5) return float4(r, p.a);\n"
"  r = r / (1 - min(max(max(r.r, r.g), r.b), 0.995));\n"
"  float k = max(max(max(r.r, r.g), r.b), 1);\n"
"  return float4(r / k, 1 / k);\n"
"}\n";

static IDirect3DPixelShader9* CompileOne(IDirect3DDevice9* d, pD3DCompile comp, const char* src, size_t len, const char* name) {
    ID3DBlob *code = nullptr, *err = nullptr; IDirect3DPixelShader9* ps = nullptr;
    HRESULT h = comp(src, len, name, nullptr, nullptr, "main", "ps_3_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (FAILED(h) || !code) { Log("TAA unavailable: the %s shader did not compile (%08lx) %s", name, (unsigned long)h, err ? (const char*)err->GetBufferPointer() : ""); if (err) err->Release(); return nullptr; }
    if (err) err->Release();
    h = d->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &ps); code->Release();
    if (FAILED(h) || !ps) { Log("TAA unavailable: CreatePixelShader failed for %s (%08lx)", name, (unsigned long)h); return nullptr; }
    return ps;
}
static bool Compile(IDirect3DDevice9* d) {
    if (s_ps9) return true; if (s_failed) return false;
    s_failed = true;
    HMODULE m = LoadLibraryA("d3dcompiler_47.dll"); if (!m) m = LoadLibraryA("d3dcompiler_46.dll"); if (!m) m = LoadLibraryA("d3dcompiler_43.dll");
    pD3DCompile comp = m ? (pD3DCompile)GetProcAddress(m, "D3DCompile") : nullptr;
    if (!comp) { Log("TAA unavailable: Windows' shader compiler (d3dcompiler_47.dll) was not found"); return false; }
    s_ps9 = CompileOne(d, comp, kHlsl, sizeof kHlsl - 1, "taa"); if (!s_ps9) return false;
    s_psSharp = CompileOne(d, comp, kSharpHlsl, sizeof kSharpHlsl - 1, "sharpen");    // without it TAA still works, unsharpened
    s_failed = false; Log("TAA ready"); return true;
}

// ------------------------------------------------------------ matrices (rows, as the game's shaders use them)
static void Mul(const double* a, const double* b, double* o) { for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { double s = 0; for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j]; o[i * 4 + j] = s; } }
static bool Inv(const double* m, double* o) {
    double a[4][8]; for (int i = 0; i < 4; i++) for (int j = 0; j < 8; j++) a[i][j] = j < 4 ? m[i * 4 + j] : (j - 4 == i);
    for (int c = 0; c < 4; c++) { int p = c; for (int r = c + 1; r < 4; r++) if (fabs(a[r][c]) > fabs(a[p][c])) p = r;
        if (fabs(a[p][c]) < 1e-12) return false; if (p != c) for (int j = 0; j < 8; j++) { double t = a[c][j]; a[c][j] = a[p][j]; a[p][j] = t; }
        double iv = 1 / a[c][c]; for (int j = 0; j < 8; j++) a[c][j] *= iv;
        for (int r = 0; r < 4; r++) if (r != c) { double f = a[r][c]; if (f != 0) for (int j = 0; j < 8; j++) a[r][j] -= f * a[c][j]; } }
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) o[i * 4 + j] = a[i][j + 4]; return true;
}
static float Halton(int i, int b) { float f = 1, r = 0; while (i > 0) { f /= b; r += f * (i % b); i /= b; } return r; }

// ------------------------------------------------------------ the pass
static bool Ensure(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f) {
    if (!Compile(d)) return false;
    if (s_tex[0] && (s_texW != w || s_texH != h || s_texF != f)) TaaDeviceLost();
    if (!s_tex[0]) {
        for (auto& t : s_tex) if (FAILED(d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, f, D3DPOOL_DEFAULT, &t, nullptr))) { TaaDeviceLost(); Log("TAA: no room for its %ux%u pictures", w, h); return false; }
        s_texW = w; s_texH = h; s_texF = f; s_prevOk = false; Log("TAA at %ux%u", w, h);
    }
    if (cfg.taaSharp > 0 && s_psSharp && !s_sharpTex && FAILED(d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, f, D3DPOOL_DEFAULT, &s_sharpTex, nullptr))) {
        s_sharpTex = nullptr; static bool told; if (!told) { told = true; Log("TAA: no room for the sharpened picture: TAA Sharpness has no effect"); } }
    if (!s_sb && FAILED(d->CreateStateBlock(D3DSBT_ALL, &s_sb))) { s_sb = nullptr; return false; }
    return true;
}
#ifdef DIAG
int g_taaDebug;
static LONG t_comp, t_res, t_noM, t_noDep, t_noEns, t_swap, t_cam, t_camNoDs, t_blit; static LONG t_frames;
#define TSTAT(x) (x++)
#else
#define TSTAT(x) ((void)0)
#endif
// Runs right before the composite; returns the texture the composite should read, or null.
static IDirect3DTexture9* Resolve(IDirect3DDevice9* d, IDirect3DTexture9* src, IDirect3DBaseTexture9* depth, UINT W, UINT H, bool scaled) {
    D3DSURFACE_DESC sd; if (FAILED(src->GetLevelDesc(0, &sd))) return nullptr;
    TSTAT(t_res); if (!s_haveM) TSTAT(t_noM); else if (!depth) TSTAT(t_noDep);
    if (!s_haveM || !depth || !W || !H || !Ensure(d, W, H, sd.Format)) { if (s_haveM && depth) TSTAT(t_noEns); s_prevOk = false; return nullptr; }
    // where each pixel was in the last frame: this frame's camera undone, the camera's movement, last frame's camera
    double M[16], P[16], I[16], T[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 }, A[16], R[16];
    for (int i = 0; i < 16; i++) { M[i] = s_M[i]; P[i] = s_Mp[i]; }
    bool reset = !s_prevOk || !Inv(M, I);
    if (s_havePos) for (int i = 0; i < 3; i++) T[12 + i] = (double)s_pos[i] - s_posp[i];
    // a cut (the view turns or jumps at once): start over
    double f0 = M[3] * P[3] + M[7] * P[7] + M[11] * P[11], l0 = sqrt(M[3] * M[3] + M[7] * M[7] + M[11] * M[11]), l1 = sqrt(P[3] * P[3] + P[7] * P[7] + P[11] * P[11]);
    if (l0 * l1 > 0 && f0 / (l0 * l1) < 0.85) reset = true;
    if (T[12] * T[12] + T[13] * T[13] + T[14] * T[14] > 40 * 40) reset = true;
    Mul(I, T, A); Mul(A, P, R);
    float c[7][4] = {};
    c[0][0] = 1.f / W; c[0][1] = 1.f / H; c[0][2] = (float)W; c[0][3] = (float)H;
    c[1][0] = s_jx; c[1][1] = s_jy;
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) c[2 + i][j] = (float)R[i * 4 + j];
    double ww = M[3] * M[3] + M[7] * M[7] + M[11] * M[11], az = ww > 0 ? (M[2] * M[3] + M[6] * M[7] + M[10] * M[11]) / ww : 1;
    c[6][0] = reset ? 0.f : 0.9f; c[6][2] = (float)(az + M[14] / 100000.0);   // z/w of something 100 000 units away
    // draw it
    IDirect3DSurface9 *rt[4] = {}, *ds = nullptr, *out = nullptr;
    for (DWORD i = 0; i < 4; i++) d->GetRenderTarget(i, &rt[i]); d->GetDepthStencilSurface(&ds);
    s_sb->Capture();
    IDirect3DTexture9* dst = s_tex[s_cur]; IDirect3DTexture9* his = s_tex[s_cur ^ 1];
    dst->GetSurfaceLevel(0, &out);
    d->SetRenderTarget(0, out); for (DWORD i = 1; i < 4; i++) d->SetRenderTarget(i, nullptr); d->SetDepthStencilSurface(nullptr);
    D3DVIEWPORT9 vp = { 0, 0, W, H, 0, 1 }; d->SetViewport(&vp);
    static const D3DRENDERSTATETYPE off[] = { D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_STENCILENABLE, D3DRS_SCISSORTESTENABLE,
        D3DRS_FOGENABLE, D3DRS_SRGBWRITEENABLE, D3DRS_CLIPPLANEENABLE, D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_TWOSIDEDSTENCILMODE };
    for (auto s : off) d->SetRenderState(s, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE); d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf); d->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    d->SetVertexShader(nullptr); d->SetPixelShader(s_ps9); d->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    IDirect3DBaseTexture9* tx[3] = { src, reset ? (IDirect3DBaseTexture9*)src : his, depth };
    for (DWORD i = 0; i < 3; i++) {
        d->SetTexture(i, tx[i]);
        D3DTEXTUREFILTERTYPE f = i == 1 || (i == 0 && scaled) ? D3DTEXF_LINEAR : D3DTEXF_POINT;   // a large picture: the filter scales it
        d->SetSamplerState(i, D3DSAMP_MINFILTER, f); d->SetSamplerState(i, D3DSAMP_MAGFILTER, f); d->SetSamplerState(i, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        d->SetSamplerState(i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); d->SetSamplerState(i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        d->SetSamplerState(i, D3DSAMP_SRGBTEXTURE, FALSE); d->SetSamplerState(i, D3DSAMP_MAXMIPLEVEL, 0); d->SetSamplerState(i, D3DSAMP_MAXANISOTROPY, 1);
    }
    d->SetPixelShaderConstantF(0, &c[0][0], 7);
    struct V { float x, y, z, w, u, v; } q[4] = { { -.5f, -.5f, 0, 1, 0, 0 }, { W - .5f, -.5f, 0, 1, 1, 0 }, { -.5f, H - .5f, 0, 1, 0, 1 }, { W - .5f, H - .5f, 0, 1, 1, 1 } };
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
    IDirect3DTexture9* show = dst;
    if (cfg.taaSharp > 0 && s_psSharp && s_sharpTex) {        // sharpen into the picture the game reads; the history stays as it is
        IDirect3DSurface9* so = nullptr;
        if (SUCCEEDED(s_sharpTex->GetSurfaceLevel(0, &so))) {
            d->SetRenderTarget(0, so); d->SetPixelShader(s_psSharp); d->SetTexture(0, dst);
            for (DWORD i = 1; i < 3; i++) d->SetTexture(i, nullptr);
            d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT); d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
            float sh = cfg.taaSharp > 100 ? 1.f : cfg.taaSharp / 100.f, k[2][4] = { { 1.f / W, 1.f / H, 0, 0 }, { -1.f / (8.f - 3.f * sh), scaled ? 0.f : 1.f, 0, 0 } };
            d->SetPixelShaderConstantF(0, &k[0][0], 2);
            d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
            so->Release(); show = s_sharpTex;
        }
    }
#ifdef DIAG
    if (g_taaDebug == 1) { IDirect3DSurface9* fs = nullptr; if (SUCCEEDED(show->GetSurfaceLevel(0, &fs))) { d->ColorFill(fs, nullptr, D3DCOLOR_XRGB(255, 0, 0)); fs->Release(); } }
#endif
    s_sb->Apply();
    for (DWORD i = 0; i < 4; i++) { d->SetRenderTarget(i, rt[i]); if (rt[i]) rt[i]->Release(); }
    d->SetDepthStencilSurface(ds); if (ds) ds->Release(); out->Release();
    // next frame blends with this result
    memcpy(s_Mp, s_M, sizeof s_M); if (s_havePos) memcpy(s_posp, s_pos, sizeof s_pos);
    s_prevOk = true; s_didResolve = true; s_cur ^= 1;
    return show;
}

// ------------------------------------------------------------ every draw
static bool s_busy;
TaaDraw::TaaDraw(IDirect3DDevice9* dev) : d(dev), reg(-1), swapped(nullptr), stage(0), resolved(false) {
    if (!cfg.taa || s_busy || s_failed) return;
    s_dev = dev;
    if (s_curPs && s_curPs->composite) {
        TSTAT(t_comp);
#ifdef DIAG
        { static int told; if (told < 3 && !s_didResolve && !s_mode) { told++; char line[900]; int k = snprintf(line, sizeof line, "TAA composite: ps %p src s%d dep s%d |", s_curPs->key, s_curPs->src, s_curPs->dep);
            for (DWORD i = 0; i < 16; i++) { IDirect3DBaseTexture9* t = nullptr; d->GetTexture(i, &t); if (!t) continue; D3DSURFACE_DESC sd = {};
                if (t->GetType() == D3DRTYPE_TEXTURE) ((IDirect3DTexture9*)t)->GetLevelDesc(0, &sd);
                k += snprintf(line + k, sizeof line - k, " s%lu %p %ux%u f%d", i, t, sd.Width, sd.Height, (int)sd.Format); t->Release(); }
            IDirect3DSurface9* rt = nullptr; d->GetRenderTarget(0, &rt); if (rt) { D3DSURFACE_DESC rd; rt->GetDesc(&rd); k += snprintf(line + k, sizeof line - k, " | rt %p %ux%u f%d", rt, rd.Width, rd.Height, (int)rd.Format); rt->Release(); }
            Log("%s", line); } }
#endif
        if (s_didResolve || s_mode) return;          // once a frame
        IDirect3DBaseTexture9 *src = nullptr, *dep = nullptr; d->GetTexture(s_curPs->src, &src); d->GetTexture(s_curPs->dep, &dep);
        D3DSURFACE_DESC sd;
        if (src && src->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(((IDirect3DTexture9*)src)->GetLevelDesc(0, &sd))) {
            if (s_sceneW != sd.Width || s_sceneH != sd.Height) { s_sceneW = sd.Width; s_sceneH = sd.Height; s_prevOk = false; }
            s_mode = sd.Width == s_bbW && sd.Height == s_bbH ? 1 : 2;
            if (s_mode == 1) {
                // The pass binds shaders of its own, and the game's come back through a state block. Windows' Direct3D
                // restores them through the hooked function table, DXVK does not: so which shader is bound (s_curPs)
                // can't be trusted until SyncShaders, and the game's sampler is taken before the pass.
                int at = s_curPs->src;
                s_busy = true; IDirect3DTexture9* r = Resolve(d, (IDirect3DTexture9*)src, dep, sd.Width, sd.Height, false); s_busy = false; resolved = true;
                if (r) { stage = at; swapped = src; src = nullptr; d->SetTexture(stage, r); TSTAT(t_swap);
#ifdef DIAG
                    { static int told; if (told++ < 3) { IDirect3DBaseTexture9* now = nullptr; d->GetTexture(stage, &now); Log("TAA swap: stage %d was %p, set %p, reads back %p", stage, swapped, r, now); if (now) now->Release(); } }
#endif
                }
            } else s_depthTex = dep;                 // for the pass where the picture is scaled down (alive all frame)
        }
        if (src) src->Release(); if (dep) dep->Release();
        return;
    }
    if (s_curPs && s_curPs->blit && s_mode == 2 && !s_didResolve) {
        IDirect3DBaseTexture9* src = nullptr; d->GetTexture(s_curPs->src, &src); D3DSURFACE_DESC sd;
        if (src && src->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(((IDirect3DTexture9*)src)->GetLevelDesc(0, &sd)) && sd.Width == s_sceneW && sd.Height == s_sceneH) {
            IDirect3DSurface9 *rt = nullptr, *bb = nullptr; d->GetRenderTarget(0, &rt); d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
            bool toScreen = rt && rt == bb; if (rt) rt->Release(); if (bb) bb->Release();
            if (toScreen) {
                int at = s_curPs->src;     // before the pass: see above
                s_busy = true; IDirect3DTexture9* r = Resolve(d, (IDirect3DTexture9*)src, s_depthTex, s_bbW, s_bbH, true); s_busy = false; resolved = true;
                if (r) { stage = at; swapped = src; src = nullptr; d->SetTexture(stage, r); }
            }
        }
        if (src) src->Release();
        return;
    }
#ifdef DIAG
    if (s_curVs && s_curVs->cam >= 0) { if (s_dsScene) t_cam++; else t_camNoDs++; }
#endif
    if (!s_curVs || s_curVs->cam < 0 || !s_dsScene) return;
    reg = s_curVs->cam; float j[16];
    if (FAILED(d->GetVertexShaderConstantF(reg, m, 4))) { reg = -1; return; }
    if (!s_haveM) { memcpy(s_M, m, sizeof m); s_haveM = true; }
    if (!s_havePos && s_curVs->pos >= 0 && fabsf(m[3] - s_M[3]) < 1e-4f && fabsf(m[7] - s_M[7]) < 1e-4f && fabsf(m[11] - s_M[11]) < 1e-4f) {
        float p[4]; if (SUCCEEDED(d->GetVertexShaderConstantF(s_curVs->pos, p, 1))) { memcpy(s_pos, p, sizeof s_pos); s_havePos = true; } }
    memcpy(j, m, sizeof m);
    for (int i = 0; i < 4; i++) { j[i * 4] += s_jx * m[i * 4 + 3]; j[i * 4 + 1] += s_jy * m[i * 4 + 3]; }
    d->SetVertexShaderConstantF(reg, j, 4);
}
TaaDraw::~TaaDraw() {
    if (reg >= 0) d->SetVertexShaderConstantF(reg, m, 4);
    if (swapped) { d->SetTexture(stage, swapped); swapped->Release(); }
}

// ------------------------------------------------------------ end of a frame
void TaaPresent(unsigned bbW, unsigned bbH) {
    s_bbW = bbW; s_bbH = bbH;
#ifdef DIAG
    if (cfg.taa && ++t_frames >= 600) { Log("TAA stats (600 frames): composites %ld, resolves %ld (no camera %ld, no depth %ld, no room %ld), swapped %ld, camera draws %ld (+%ld off the scene depth), mode %d, scene %ux%u, screen %ux%u",
        t_comp, t_res, t_noM, t_noDep, t_noEns, t_swap, t_cam, t_camNoDs, s_mode, s_sceneW, s_sceneH, bbW, bbH); t_frames = t_comp = t_res = t_noM = t_noDep = t_noEns = t_swap = t_cam = t_camNoDs = 0; }
#endif
    if (cfg.taa != (int)s_wasOn) { s_wasOn = cfg.taa != 0; s_prevOk = false; if (s_wasOn) Log("TAA on"); else Log("TAA off"); }
    if (!s_didResolve) s_prevOk = false;             // no 3D picture this frame: what we have is out of date
    // the offsets are fractions of a pixel of the picture TAA works on: the scene's, or the screen's with supersampling
    if (s_mode == 1) { s_taaW = s_sceneW; s_taaH = s_sceneH; } else if (s_mode == 2) { s_taaW = s_bbW; s_taaH = s_bbH; }
    s_didResolve = false; s_haveM = false; s_havePos = false; s_mode = 0; s_depthTex = nullptr;
    s_seq = (s_seq + 1) & 7;
    if (cfg.taa && !s_failed && s_taaW && s_taaH) { s_jx = (Halton(s_seq + 1, 2) - .5f) * 2.f / s_taaW; s_jy = -(Halton(s_seq + 1, 3) - .5f) * 2.f / s_taaH; }
    else s_jx = s_jy = 0;
}
bool TaaFailed() { return s_failed; }

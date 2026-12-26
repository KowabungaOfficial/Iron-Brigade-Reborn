// Native option pages. The game's own Options.gfx is read from the player's disk, the extra pages from menu/menu.py are
// spliced in, and the result is handed to the game from the temp folder. The file in the game folder is never written.
#include "common.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>
#include "menu_data.h"
#include "pause_data.h"
#include "hud_data.h"

// ------------------------------------------------------------ values: profile.GetFOV(id) / profile.SetFOV(value, id)
static int   (__cdecl *l_gettop)(void*);
static float (__cdecl *l_tonumber)(void*, int);
static void  (__cdecl *l_pushnumber)(void*, float);
static int   (__cdecl *o_SetFov)(void*);
static int   (__cdecl *o_GetFov)(void*);
static const int kRates[] = { 30, 60, 90, 120, 144, 165, 240 }, kAniso[] = { 0, 2, 4, 8, 16 };
template<int N> static int IndexOf(const int (&a)[N], int v) { int b = 0; for (int i = 0; i < N; i++) if (a[i] <= v) b = i; return b; }

void ApplyPreset(int n) {
    Settings d;
    if (n == 1) { cfg.dof = cfg.vignette = 0; return; }
    if (n == 3) { cfg.drawDistance = 2; cfg.lodDistance = 2; cfg.shadowDistance = 2; cfg.grass = 1; cfg.grassReach = 3; cfg.shadowRes = 1; cfg.anisotropy = 16; return; }
    if (n != 4) { d.padSens = cfg.padSens; d.gyroMode = cfg.gyroMode; d.gyroSens = cfg.gyroSens; d.gyroSpace = cfg.gyroSpace; }       // presets leave the controller alone; Restore Defaults resets it
    d.frameRate = cfg.frameRate; d.menuKey = cfg.menuKey; d.showFps = cfg.showFps; d.morePads = cfg.morePads; d.buttonIcons = cfg.buttonIcons; d.borderless = cfg.borderless; d.splitLayout = cfg.splitLayout; d.vulkan = cfg.vulkan; d.hudEdges = cfg.hudEdges; d.updateCheck = cfg.updateCheck;
    if (n == 2) { d.dof = d.vignette = 1; d.anisotropy = 0; d.grassBright = 100; }
    cfg = d;
}
static float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float GetValue(int id) {
    switch (id) {
    case 1: return (float)IndexOf(kRates, cfg.frameRate);
    case 2: return (float)cfg.showFps;   case 3: return (float)cfg.dof;        case 4: return (float)cfg.vignette;
    case 6: return (float)cfg.colorGrade; case 7: return (float)cfg.fog;
    case 9: return (float)IndexOf(kAniso, cfg.anisotropy);
    case 10: return cfg.bloomStrength * 100; case 11: return cfg.shadowDistance * 100; case 12: return cfg.drawDistance * 100;
    case 13: return cfg.lodDistance * 100;   case 14: return cfg.grass * 100;   case 20: return (float)cfg.grassReach;          case 15: return (float)cfg.morePads;
    case 16: return (float)cfg.buttonIcons;
    case 21: return (float)cfg.shadowRes;   case 22: return (float)cfg.smoke;
    case 17: return cfg.ssaa >= 4 ? 2.0f : cfg.ssaa >= 2 ? 1.0f : 0.0f;
    case 18: return DisplayBorderless() ? 1.0f : 0.0f;
    case 19: return cfg.padSens;
    case 23: return (float)cfg.grassBright;  case 24: return (float)cfg.taa;   case 25: return (float)cfg.taaSharp;
    case 26: return (float)cfg.vulkan;   case 27: return (float)cfg.hudEdges;   case 28: return (float)cfg.updateCheck;
    case 30: return cfg.frameRate != g_ownRate ? 1.0f : 0.0f;
    case 31: return RendererRestartPending() ? 1.0f : cfg.vulkan && RendererInUse() != 1 ? 2.0f : 0.0f;   // Vulkan: restart, or not available
    case 60: return (float)cfg.gyroMode;     case 61: return Clamp(floorf(cfg.gyroSens * 4 + .5f) - 1, 0, 39);       // the menu's steps: 0.25, 0.50 and so on
    case 62: return (float)cfg.gyroSpace;    case 63: return GyroCalState() == kCalRunning ? 1.0f : 0.0f;
    case 50: return SplitRunning() ? 1.0f : 0.0f;
    case 54: UpdateMenu(true); return 0;                                    // the title screen's main menu is open (menu/pause.py)
    case 55: UpdateMenu(false); return 0;                                   // something was chosen in it
    case 51: return ReticleSpotNow();
    case 52: { extern float WideHudExtra(); return WideHudExtra(); }        // the HUD movies (menu/build_wide.py): room at each side
    case 53: { extern float WideGameLayout(); return WideGameLayout(); }    // 1 when the game uses its wide layout, 0 its 4:3 one              // the HUD, every update: where the reticle goes now
    } return 0;
}
static void SetValue(int id, float v) {
    int b = v > 0.5f, i = (int)(v + 0.5f);
#ifdef BENCH
    Log("menu set %d = %g", id, v);
#endif
    switch (id) {
    case 1: if (i >= 0 && i < 7) cfg.frameRate = kRates[i]; break;
    case 2: cfg.showFps = b; break;    case 3: cfg.dof = b; break;        case 4: cfg.vignette = b; break;
    case 6: cfg.colorGrade = b; break; case 7: cfg.fog = b; break;
    case 9: if (i >= 0 && i < 5) cfg.anisotropy = kAniso[i]; break;
    case 10: cfg.bloomStrength = Clamp(v / 100, 0, 2); break;  case 11: cfg.shadowDistance = Clamp(v / 100, .5f, 3); break;
    case 12: cfg.drawDistance = Clamp(v / 100, .5f, 4); break; case 13: cfg.lodDistance = Clamp(v / 100, .5f, 4); break;
    case 14: cfg.grass = Clamp(v / 100, 0, 1); break;
    case 20: if (i >= 0 && i <= 3) cfg.grassReach = i; break;          case 15: cfg.morePads = b; break;
    case 16: if (i >= 0 && i <= 2) cfg.buttonIcons = i; break;
    case 21: if (i >= 0 && i <= 1) cfg.shadowRes = i; break;   case 22: cfg.smoke = b; break;
    case 17: if (i >= 0 && i <= 2) cfg.ssaa = i == 2 ? 4 : i == 1 ? 2 : 1; break;
    case 18: DisplaySetBorderless(b); break;
    case 19: cfg.padSens = Clamp(v, 3, 12); break;
    case 23: cfg.grassBright = (int)Clamp(v + 0.5f, 20, 100); break;   case 24: cfg.taa = b; break;
    case 25: cfg.taaSharp = (int)Clamp(v + 0.5f, 0, 100); break;
    case 26: cfg.vulkan = b; break;      case 27: cfg.hudEdges = b; break;
    case 28: cfg.updateCheck = b; if (b) UpdateCheckNow(); break;
    case 40: ApplyPreset(i); SaveSettings(); break;
    case 41: SaveSettings(); break;
    case 60: if (i >= 0 && i <= 2) cfg.gyroMode = i; break;
    case 61: cfg.gyroSens = Clamp((float)(i + 1) / 4, .1f, 10); break;
    case 62: if (i >= 0 && i <= 3) cfg.gyroSpace = i; break;
    case 63: if (b) GyroCalibrate(); break;
    case 50: SplitMenuPressed(); break;
    }
}
#ifdef BENCH
void BenchSetValue(int id, float v) { SetValue(id, v); }
#endif
static int __cdecl Hook_SetFov(void* L) { if (l_gettop(L) != 2) return o_SetFov(L); SetValue((int)l_tonumber(L, 2), l_tonumber(L, 1)); return 0; }
static int __cdecl Hook_GetFov(void* L) { if (l_gettop(L) != 1) return o_GetFov(L); l_pushnumber(L, GetValue((int)l_tonumber(L, 1))); return 1; }

// ------------------------------------------------------------ zlib inflate (RFC 1951)
struct Inf { const uint8_t* s; size_t n, p; uint32_t bits; int cnt; uint8_t* d; size_t cap, o; bool bad; };
static int Bits(Inf& z, int n) { while (z.cnt < n) { if (z.p >= z.n) { z.bad = true; return 0; } z.bits |= (uint32_t)z.s[z.p++] << z.cnt; z.cnt += 8; } int v = z.bits & ((1u << n) - 1); z.bits >>= n; z.cnt -= n; return v; }
struct Huff { short count[16], sym[288]; };
static void Build(Huff& h, const uint8_t* len, int n) { short of[16]; memset(h.count, 0, sizeof h.count); for (int i = 0; i < n; i++) h.count[len[i]]++; h.count[0] = 0; of[1] = 0; for (int i = 1; i < 15; i++) of[i + 1] = of[i] + h.count[i]; for (int i = 0; i < n; i++) if (len[i]) h.sym[of[len[i]]++] = (short)i; }
static int Sym(Inf& z, const Huff& h) { int code = 0, first = 0, idx = 0; for (int l = 1; l <= 15 && !z.bad; l++) { code |= Bits(z, 1); int c = h.count[l]; if (code - c < first) return h.sym[idx + (code - first)]; idx += c; first += c; first <<= 1; code <<= 1; } z.bad = true; return 256; }
static size_t Inflate(const uint8_t* s, size_t n, uint8_t* d, size_t cap) {      // returns the unpacked size, 0 on error
    static const short lb[] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 }, le[] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static const short db[] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 }, de[] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    Inf z = { s, n, 2, 0, 0, d, cap, 0, false }; int last;
    do { last = Bits(z, 1); int t = Bits(z, 2);
        if (t == 0) { z.bits = 0; z.cnt = 0; if (z.p + 4 > n) return 0; size_t l = z.s[z.p] | z.s[z.p + 1] << 8; z.p += 4; if (z.p + l > n || z.o + l > cap) return 0; memcpy(d + z.o, s + z.p, l); z.o += l; z.p += l; continue; }
        if (t == 3) return 0;
        uint8_t L[320]; Huff hl, hd;
        if (t == 1) { int i = 0; for (; i < 144; i++) L[i] = 8; for (; i < 256; i++) L[i] = 9; for (; i < 280; i++) L[i] = 7; for (; i < 288; i++) L[i] = 8; Build(hl, L, 288); for (i = 0; i < 30; i++) L[i] = 5; Build(hd, L, 30); }
        else { static const uint8_t ord[] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 }; int nl = Bits(z, 5) + 257, nd = Bits(z, 5) + 1, nc = Bits(z, 4) + 4, i = 0; if (nl > 286 || nd > 30) return 0;
            memset(L, 0, sizeof L); for (; i < nc; i++) L[ord[i]] = (uint8_t)Bits(z, 3); Build(hl, L, 19); uint8_t T[320]; memset(T, 0, sizeof T);
            for (i = 0; i < nl + nd && !z.bad;) { int y = Sym(z, hl); if (y < 16) T[i++] = (uint8_t)y; else { int v = 0, r; if (y == 16) { if (!i) return 0; v = T[i - 1]; r = 3 + Bits(z, 2); } else if (y == 17) r = 3 + Bits(z, 3); else r = 11 + Bits(z, 7); if (i + r > nl + nd) return 0; while (r--) T[i++] = (uint8_t)v; } }
            Build(hl, T, nl); Build(hd, T + nl, nd); }
        for (;;) { int y = Sym(z, hl); if (z.bad) return 0; if (y == 256) break;
            if (y < 256) { if (z.o >= cap) return 0; d[z.o++] = (uint8_t)y; continue; }
            y -= 257; if (y >= 29) return 0; int l = lb[y] + Bits(z, le[y]); int q = Sym(z, hd); if (q >= 30) return 0; size_t D = db[q] + Bits(z, de[q]); if (D > z.o || z.o + l > cap) return 0; while (l--) { d[z.o] = d[z.o - D]; z.o++; } }
    } while (!last && !z.bad);
    return z.bad ? 0 : z.o;
}

size_t InflateZ(const uint8_t* s, size_t n, uint8_t* d, size_t cap) { return Inflate(s, n, d, cap); }

// ------------------------------------------------------------ splice
static uint16_t U16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t U32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t Fnv(const uint8_t* p, size_t n) { uint32_t h = 2166136261u; while (n--) h = (h ^ *p++) * 16777619u; return h; }
struct Out { uint8_t* b; size_t n; void put(const void* p, size_t k) { memcpy(b + n, p, k); n += k; } void u32(uint32_t v) { put(&v, 4); } void u16(uint16_t v) { put(&v, 2); } };
struct Tag { size_t at, data, len; int code; };
static bool Next(const uint8_t* b, size_t end, size_t p, Tag& t) { if (p + 2 > end) return false; uint16_t h = U16(b + p); t.at = p; t.code = h >> 6; t.len = h & 63; t.data = p + 2; if (t.len == 63) { if (p + 6 > end) return false; t.len = U32(b + p + 2); t.data = p + 6; } return t.data + t.len <= end; }
static bool Into(Out& o, const uint8_t* b, const Tag& t, const uint8_t* add, size_t n) {      // put `add` before the sprite's first ShowFrame
    Tag k; for (size_t p = t.data + 4; Next(b, t.data + t.len, p, k); p = k.data + k.len) if (k.code == 1) {
        o.u16(39 << 6 | 63); o.u32((uint32_t)(t.len + n)); o.put(b + t.data, k.at - t.data); o.put(add, n); o.put(b + k.at, t.data + t.len - k.at); return true; }
    return false;
}
static char s_gfx[MAX_PATH];
static bool BuildMenu(const char* src) {
    char path[MAX_PATH * 2]; GetModuleFileNameA(nullptr, path, MAX_PATH); if (char* c = strrchr(path, '\\')) strcpy(c + 1, src);      // next to the game, whatever the current folder is
    FILE* f = fopen(path, "rb"); if (!f) { Log("Options.gfx not found: use F10 instead"); return false; }
    fseek(f, 0, SEEK_END); size_t n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* in = (uint8_t*)malloc(n + 1); n = fread(in, 1, n, f); fclose(f);
    size_t full = n > 8 ? U32(in + 4) : 0; if (full < 64 || full > (16u << 20)) { free(in); return false; }
    size_t cap = full + 65536, body = 0; uint8_t* b = (uint8_t*)malloc(cap); bool ok = false;   // the stored size can be a little short
    if (!memcmp(in, "CFX", 3)) ok = (body = Inflate(in + 8, n - 8, b, cap)) > 64; else if (!memcmp(in, "GFX", 3) && n - 8 <= cap) { memcpy(b, in + 8, body = n - 8); ok = true; }
    uint8_t ver = in[3]; free(in); uint32_t sum = ok ? Fnv(b, body) : 0;
    if (!ok || sum != MENU_SUM) { Log("Options screen is a version I do not know (%08x): use F10 instead", (unsigned)sum); free(b); return false; }
    // The game's sliders let the handle be dragged to x 223 but turn its position into a value on a 230-wide scale (and
    // place it on one capped at 225), so dragging to the right end stopped at 97% of the range: 389 of 400. Both are made
    // 223 (Options.Slider frameHandler and positionSlider), so the right end is the maximum.
    static const struct { uint32_t at, was, now; } kSliderEnd[] = { { 54976, 230, 223 }, { 55138, 230, 223 }, { 55147, 225, 223 } };
    for (const auto& s : kSliderEnd) if (b[s.at] == 7 && U32(b + s.at + 1) == s.was) memcpy(b + s.at + 1, &s.now, 4);
    Out o = { (uint8_t*)malloc(body + 32768), 0 }; size_t hdr = (5 + 4 * (b[0] >> 3) + 7) / 8 + 4; int done = 0;
    o.put("GFX", 3); o.put(&ver, 1); o.u32(0); o.put(b, hdr); Tag t;
    for (size_t p = hdr; p < body && Next(b, body, p, t); p = t.data + t.len) {
        int id = t.len >= 2 ? U16(b + t.data) : -1;
        if (t.code == 39 && id == 88) { o.put(kMenuPanel, sizeof kMenuPanel); done += Into(o, b, t, kMenuPage3, sizeof kMenuPage3); }   // the shared background first
        else if (t.code == 39 && id == 98) done += Into(o, b, t, kMenuPage1, sizeof kMenuPage1);
        else if (t.code == 39 && id == 134) { o.put(kMenuPages, sizeof kMenuPages); done += Into(o, b, t, kMenuPlaces, sizeof kMenuPlaces); }
        else o.put(b + t.at, t.data + t.len - t.at);
        if (t.code == 59 && id == 162) { o.put(kMenuScript, sizeof kMenuScript); done++; }
    }
    *(uint32_t*)(o.b + 4) = (uint32_t)o.n; ok = false;
    if (done == 4) { char tmp[MAX_PATH]; GetTempPathA(sizeof tmp, tmp); snprintf(s_gfx, sizeof s_gfx, "%sIronBrigadeReborn_Options.gfx", tmp); if (FILE* w = fopen(s_gfx, "wb")) { ok = fwrite(o.b, 1, o.n, w) == o.n; ok = fclose(w) == 0 && ok; } }
    free(o.b); free(b); Log(ok ? "Native option pages added" : "Native option pages could not be added: use F10 instead"); g_nativeMenu = ok; return ok;
}
bool g_nativeMenu = false;
static bool EndsWith(const char* p, const char* want) { size_t n = p ? strlen(p) : 0; size_t k = strlen(want); if (n < k) return false; p += n - k; for (; *want; want++, p++) { char c = *p == '/' ? '\\' : (char)(*p | ((*p >= 'A' && *p <= 'Z') ? 32 : 0)); if (c != *want) return false; } return true; }
static bool IsOptions(const char* p) { return EndsWith(p, "options\\opt\\options.gfx"); }
// A game movie with one sprite of our own added right after one of its classes (menu/build_pause.py): PauseMenu.gfx gets
// "Split screen" in the title screen's main menu and "End split screen" in Help & Options (player 1's copy only), and
// HUD.gfx moves the trench's reticle with the FOV. The copy goes to the temp folder; the game's file is never written.
static bool BuildWithScript(const char* rel, uint32_t want, int after, const uint8_t* script, size_t scriptLen, const char* outName, char* outPath, const char* what,
                            const uint8_t* frame = nullptr, size_t frameLen = 0) {     // frame: a script tag for the movie's first frame
    char path[MAX_PATH * 2]; GetModuleFileNameA(nullptr, path, MAX_PATH); if (char* c = strrchr(path, '\\')) strcpy(c + 1, rel);
    FILE* f = fopen(path, "rb"); if (!f) return false;
    fseek(f, 0, SEEK_END); size_t n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* in = (uint8_t*)malloc(n + 1); n = fread(in, 1, n, f); fclose(f);
    size_t full = n > 8 ? U32(in + 4) : 0; if (full < 64 || full > (16u << 20)) { free(in); return false; }
    size_t cap = full + 65536, body = 0; uint8_t* b = (uint8_t*)malloc(cap); bool ok = false;
    if (!memcmp(in, "CFX", 3)) ok = (body = Inflate(in + 8, n - 8, b, cap)) > 64; else if (!memcmp(in, "GFX", 3) && n - 8 <= cap) { memcpy(b, in + 8, body = n - 8); ok = true; }
    uint8_t ver = in[3]; free(in); uint32_t sum = ok ? Fnv(b, body) : 0;
    if (!ok || sum != want) { Log("%s: a version of %s I do not know (%08x)", what, rel, (unsigned)sum); free(b); return false; }
    Out o = { (uint8_t*)malloc(body + scriptLen + frameLen + 64), 0 }; size_t hdr = (5 + 4 * (b[0] >> 3) + 7) / 8 + 4; int done = 0, want2 = (script ? 1 : 0) + (frame ? 1 : 0);
    o.put("GFX", 3); o.put(&ver, 1); o.u32(0); o.put(b, hdr); Tag t; bool shown = false;
    for (size_t p = hdr; p < body && Next(b, body, p, t); p = t.data + t.len) {
        if (t.code == 1 && frame && !shown) { o.put(frame, frameLen); done++; }      // after the frame's own scripts
        if (t.code == 1) shown = true;
        o.put(b + t.at, t.data + t.len - t.at);
        if (script && t.code == 59 && t.len >= 2 && U16(b + t.data) == after) { o.put(script, scriptLen); done++; }
    }
    *(uint32_t*)(o.b + 4) = (uint32_t)o.n; ok = false;
    if (done == want2) { char tmp[MAX_PATH]; GetTempPathA(sizeof tmp, tmp); snprintf(outPath, MAX_PATH, "%s%s", tmp, outName); if (FILE* w = fopen(outPath, "wb")) { ok = fwrite(o.b, 1, o.n, w) == o.n; ok = fclose(w) == 0 && ok; } }
    free(o.b); free(b); Log(ok ? "%s: added" : "%s: could not be added", what); return ok;
}
#include "wide_data.h"
static char s_pause[MAX_PATH], s_hud[MAX_PATH], s_wide[sizeof kWideMovies / sizeof *kWideMovies][MAX_PATH];
static const WideMovie* WideFor(const char* name) { for (const auto& w : kWideMovies) if (!strcmp(w.name, name)) return &w; return nullptr; }
static bool BuildPause() {
    return BuildWithScript("Data\\UI\\PauseMenu\\Opt\\PauseMenu.gfx", PAUSE_SUM, PAUSE_AFTER, kPauseScript, sizeof kPauseScript, "IronBrigadeReborn_PauseMenu.gfx", s_pause, "Split Screen in the main menu");
}
static bool BuildHud() {             // every copy of the game (split screen) writes its own
    char name[64]; snprintf(name, sizeof name, "IronBrigadeReborn_HUD%d.gfx", g_player > 1 ? g_player : 1);
    const WideMovie* w = WideFor("HUD");
    return BuildWithScript("Data\\UI\\HUD\\Opt\\HUD.gfx", HUD_SUM, HUD_AFTER, kHudScript, sizeof kHudScript, name, s_hud, "Reticle that follows the FOV, HUD at the edges of wide screens", w->script, w->len);
}
// The other HUD movies with side elements (menu/build_wide.py): only the frame script that moves them on wide screens.
static bool BuildWide(int i) {
    const WideMovie& w = kWideMovies[i]; char rel[96], name[96], what[96];
    snprintf(rel, sizeof rel, "Data\\UI\\%s\\Opt\\%s.gfx", w.name, w.name); snprintf(name, sizeof name, "IronBrigadeReborn_%s%d.gfx", w.name, g_player > 1 ? g_player : 1);
    snprintf(what, sizeof what, "%s at the edges of wide screens", w.name);
    return BuildWithScript(rel, w.sum, -1, nullptr, 0, name, s_wide[i], what, w.script, w.len);
}
// The game's menu loader asks one object to open files, and that object looks inside the data packs. For this one screen
// it gets the engine's own "file on disk" object instead, pointing at the prepared copy.
typedef void* (__fastcall *Open_t)(void*, int, const char*); static Open_t o_Open;
static void* (__stdcall *g_alloc)(size_t);   // (the game's allocator takes its argument off the stack itself)
static void* (__fastcall *g_diskFile)(void*, int, const char*, int, int);
static void* __fastcall Hook_Open(void* self, int, const char* p) {
    if (IsOptions(p)) {
#ifdef BENCH
        Log("open %s", p); if (GetFileAttributesA("Z:\\tmp\\raw.gfx") != INVALID_FILE_ATTRIBUTES) if (void* m = g_alloc(0x18)) { ((uint32_t*)m)[1] = 0x56471e89; ((uint32_t*)m)[2] = 0x9fe1234a; void* f = g_diskFile(m, 0, "Z:\\tmp\\raw.gfx", 1, 0x1ff); g_nativeMenu = true; void** v = *(void***)f; Log("served raw, valid %d len %d", ((bool(__fastcall*)(void*))v[2])(f), ((int(__fastcall*)(void*))v[5])(f)); return f; }
#endif
        static int tried = 0; if (!tried) tried = BuildMenu("Data\\UI\\Options\\Opt\\Options.gfx") ? 1 : -1;
        if (tried == 1) if (void* m = g_alloc(0x18)) { ((uint32_t*)m)[1] = 0x56471e89; ((uint32_t*)m)[2] = 0x9fe1234a; return g_diskFile(m, 0, s_gfx, 1, 0x1ff); }
    }
    if (EndsWith(p, "hud\\opt\\hud.gfx")) {
        static int tried = 0; if (!tried) tried = BuildHud() ? 1 : -1;
        if (tried == 1) if (void* m = g_alloc(0x18)) { ((uint32_t*)m)[1] = 0x56471e89; ((uint32_t*)m)[2] = 0x9fe1234a; return g_diskFile(m, 0, s_hud, 1, 0x1ff); }
    }
    for (int i = 0; i < (int)(sizeof kWideMovies / sizeof *kWideMovies); i++) {
        const WideMovie& w = kWideMovies[i]; if (!strcmp(w.name, "HUD")) continue;
        char want[96]; snprintf(want, sizeof want, "%s\\opt\\%s.gfx", w.name, w.name); for (char* c = want; *c; c++) *c = (char)tolower(*c);
        if (!EndsWith(p, want)) continue;
        static int tried[16]; if (!tried[i]) tried[i] = BuildWide(i) ? 1 : -1;
        if (tried[i] == 1) if (void* m = g_alloc(0x18)) { ((uint32_t*)m)[1] = 0x56471e89; ((uint32_t*)m)[2] = 0x9fe1234a; return g_diskFile(m, 0, s_wide[i], 1, 0x1ff); }
        break;
    }
    if (!SplitGuest() && EndsWith(p, "pausemenu\\opt\\pausemenu.gfx")) {
        static int tried = 0; if (!tried) tried = BuildPause() ? 1 : -1;
        if (tried == 1) if (void* m = g_alloc(0x18)) { ((uint32_t*)m)[1] = 0x56471e89; ((uint32_t*)m)[2] = 0x9fe1234a; return g_diskFile(m, 0, s_pause, 1, 0x1ff); }
    }
    return o_Open(self, 0, p);
}
bool g_menuReady = false;
void InstallMenu(HMODULE exe) {          // September 2015 build only: addresses are that build's own
    auto ptr = [](uintptr_t a) { return *(uintptr_t*)(a + g_delta); }; const uintptr_t setAt = 0xb6a266, getAt = 0xb6a2a6;
    if (ptr(setAt) != 0x706880 + g_delta || ptr(getAt) != 0x7068e0 + g_delta) { Log("Native option pages unavailable"); return; }
    l_gettop = (decltype(l_gettop))(0x8f8aa0 + g_delta); l_tonumber = (decltype(l_tonumber))(0x8f8dc0 + g_delta); l_pushnumber = (decltype(l_pushnumber))(0x8f9060 + g_delta);
    o_SetFov = (decltype(o_SetFov))(0x706880 + g_delta); o_GetFov = (decltype(o_GetFov))(0x7068e0 + g_delta);
    PokePtr(setAt + g_delta, (void*)Hook_SetFov); PokePtr(getAt + g_delta, (void*)Hook_GetFov);
    const uintptr_t slot = 0xc1b4ec; if (ptr(slot) != 0x889b20 + g_delta) { Log("Native option pages unavailable"); return; }
    o_Open = (Open_t)(0x889b20 + g_delta); g_alloc = (decltype(g_alloc))(0x90f8c0 + g_delta); g_diskFile = (decltype(g_diskFile))(0x92a420 + g_delta);
    g_menuReady = PokePtr(slot + g_delta, (void*)Hook_Open);
}

// Screens wider than 16:9 (ultrawide). September 2015 build only.
// The game lays out every menu and HUD for a 1280 x 720 stage and shows it "no border": scaled to the screen's width
// and cut off at the top and bottom when the screen is wider than 16:9. On such a screen the movies are shown whole
// instead ("show all", splitview.cpp: at the screen's height, centred), and:
//  - the HUD's side elements move out to the screen's edges (the movies' own scripts do it, menu/build_wide.py; they
//    ask WideHudExtra how far), unless the HUD is set to stay in the middle;
//  - markers the game places over the world (the HUDAnnotations and HUD3DSpace movies) go where the world point is on
//    the screen: the game turned a spot on the screen into the stage's units as if the stage covered exactly the screen
//    (or a 4:3 screen), so on a wider screen they bunched up towards the middle.
// The 3D picture itself already widens (the game keeps the vertical field of view).
#include "common.h"

bool SplitFitMenus();                 // splitview.cpp: split screen shows every menu whole

// The size of the picture the game draws (its back buffer).
static bool BackBuffer(int* w, int* h) {
    uint8_t* dev = *(uint8_t**)VA(0xd470d4); uint8_t* bb = dev ? *(uint8_t**)(dev + 0xdc) : nullptr;
    if (!bb) return false;
    *w = *(uint16_t*)(bb + 0x20); *h = *(uint16_t*)(bb + 0x22); return *w > 0 && *h > 0;
}
// Wider than 16:9, with a little room for screen sizes that are 16:9 rounded (1366 x 768).
bool WideShape(int w, int h) { return w > 0 && h > 0 && (double)w * 9.0 > (double)h * 16.0 * 1.005; }

// Room at each side of the 16:9 stage, in its units (720 for the screen's height): where the HUD's side elements go.
float WideHudExtra() {
    int w, h; if (!cfg.hudEdges || SplitFitMenus() || !BackBuffer(&w, &h) || !WideShape(w, h)) return 0;
    return (float)((720.0 * w / h - 1280.0) / 2.0);
}
// The game's own test for its wide layout: the display mode is at least 1.4 times as wide as it is high.
float WideGameLayout() { return g_build == 9 ? (float)((char(__cdecl*)())(0x6b05b0 + g_delta))() : 1.0f; }

// ------------------------------------------------------------ markers over the world
// Two routines turn a spot on the screen (0..1 across and down) into the stage's units. For 16:9 and wider they used
// x * 1280, for narrower screens (the 4:3 layout) x * 960 + 160. Both now take the narrow screens' form with values that
// fit the screen: x * width + left, where width is how much of the stage shows across the screen (720 times the
// screen's shape) and left where it starts. That is the game's own 1280 / 0 at 16:9 and 960 / 160 at 4:3.
extern "C" { float g_stageW = 1280.0f, g_stageX0 = 0.0f; }
static bool s_markers;
void WideUpdate() {                    // the game's thread, every main-loop pass
    if (!s_markers) return;
    int w, h; if (!BackBuffer(&w, &h)) return;
    double a = (double)w / h; bool whole = WideShape(w, h) || SplitFitMenus();
    float sw = 1280.0f, x0 = 0.0f;
    if (!whole || a >= 16.0 / 9.0) { sw = (float)(720.0 * a); x0 = (float)(640.0 - 360.0 * a); }
    // (shown whole and narrower than 16:9, a split screen part side by side: the stage fills the width, the game's own)
    if (sw != g_stageW || x0 != g_stageX0) {
        g_stageW = sw; g_stageX0 = x0;
        static float logged = -1; if (fabsf(logged - sw) > 1) { logged = sw; Log("Screen shape %.3f: the HUD's markers are placed across %.0f of the stage's units, from %.0f", a, sw, x0); }
    }
}
static void PatchMarkers() {
    struct Site { uintptr_t jne, mul, add; } sites[] = { { 0x59b988, 0x59b98a, 0x59b992 }, { 0x718598, 0x71859a, 0x7185a2 } };
    for (auto& s : sites) {
        uint8_t* j = (uint8_t*)(s.jne + g_delta); uint8_t* m = (uint8_t*)(s.mul + g_delta); uint8_t* a = (uint8_t*)(s.add + g_delta);
        static const uint8_t mul[4] = { 0xf3, 0x0f, 0x59, 0x05 }, add[4] = { 0xf3, 0x0f, 0x58, 0x05 };
        if (j[0] != 0x75 || j[1] != 0x2e || memcmp(m, mul, 4) || memcmp(a, add, 4) || *(uint32_t*)(m + 4) != 0xc03878 + g_delta || *(uint32_t*)(a + 4) != 0xc1ec6c + g_delta) {
            Log("Markers over the world left as they were (code does not match)"); return; }
    }
    for (auto& s : sites) {
        static const uint8_t nop2[2] = { 0x90, 0x90 }; float* pw = &g_stageW; float* px = &g_stageX0;
        PokeBytes(s.jne + g_delta, nop2, 2); PokeBytes(s.mul + 4 + g_delta, &pw, 4); PokeBytes(s.add + 4 + g_delta, &px, 4);
    }
    s_markers = true;
}
void InstallWide() {
    if (g_build != 9) return;
    PatchMarkers();
}

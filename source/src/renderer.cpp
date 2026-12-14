// Which Direct3D 9 the game draws with: DXVK, which runs Direct3D 9 on Vulkan, while the Vulkan setting is on (the
// default), or Windows' own when it is off. DXVK's 32-bit d3d9.dll ships in the dxvk folder next to the game; the mod loads it from there
// itself, so nothing in the game folder has to be swapped. The choice is made when the game starts: the game creates
// its Direct3D device once, so switching takes a restart. If DXVK is missing, or the PC has no Vulkan driver, or DXVK
// finds no graphics card it can use, the game simply starts on Windows' Direct3D 9.
#include "common.h"
#include <d3d9.h>
#include <string.h>

static int s_wanted = -1;       // the Vulkan setting when the game started
static int s_inUse = 0;         // 0 Windows' Direct3D 9, 1 DXVK, 2 a d3d9.dll put in the game folder by hand
static char s_problem[160];     // why Vulkan was asked for but not used
static char s_gpu[128];

static void DxvkPath(char* p, size_t n) { snprintf(p, n, "%s\\dxvk\\d3d9.dll", ModDir()); }
bool RendererDxvkFound() { char p[MAX_PATH]; DxvkPath(p, sizeof p); return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }
int RendererInUse() { return s_inUse; }
const char* RendererProblem() { return s_problem; }
const char* RendererGpu() { return s_gpu; }
bool RendererRestartPending() { return s_wanted >= 0 && (cfg.vulkan != 0) != (s_wanted != 0); }

// The Goldberg Steam emulator's steam_api.dll (which some copies of the game run with) has an overlay in some builds that
// hooks both Direct3D 9 and Vulkan. Under DXVK one frame goes through both hooks, the overlay locks its own lock twice
// and the game ends with "This application has requested the Runtime to terminate it in an unusual way". The emulator's
// own setting turns that overlay off: steam_settings\disable_overlay.txt next to steam_api.dll, read when the game
// starts (after this mod is loaded). The mod writes it while Vulkan is on and takes it away again when Vulkan is off;
// a file of that name the player made is left alone.
static const char kOverlayNote[] = "Iron Brigade Reborn: the Steam emulator's overlay is off while Vulkan (DXVK) is on.\r\n";
static bool HasText(HMODULE m, const char* a, const char* b) {
    auto* base = (uint8_t*)m; auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto* s = IMAGE_FIRST_SECTION(nt); bool fa = false, fb = false; size_t la = strlen(a), lb = strlen(b);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_READ) || (s->Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
        size_t n = s->Misc.VirtualSize < s->SizeOfRawData ? s->Misc.VirtualSize : s->SizeOfRawData; const uint8_t* p = base + s->VirtualAddress;
        for (size_t k = 0; k + lb <= n && !(fa && fb); k++) { if (!fa && k + la <= n && !memcmp(p + k, a, la)) fa = true; if (!fb && !memcmp(p + k, b, lb)) fb = true; }
    }
    return fa && fb;
}
static void EmuOverlay(bool off) {
    HMODULE emu = GetModuleHandleA("steam_api.dll"); if (!emu) return;
    char dir[MAX_PATH], file[MAX_PATH]; GetModuleFileNameA(emu, dir, sizeof dir); if (char* s = strrchr(dir, '\\')) *s = 0; else return;
    strncat(dir, "\\steam_settings", sizeof dir - strlen(dir) - 1); snprintf(file, sizeof file, "%s\\disable_overlay.txt", dir);
    char head[sizeof kOverlayNote] = ""; bool ours = false, there = GetFileAttributesA(file) != INVALID_FILE_ATTRIBUTES;
    if (there) if (FILE* f = fopen(file, "rb")) { size_t n = fread(head, 1, sizeof head - 1, f); fclose(f); head[n] = 0; ours = !strcmp(head, kOverlayNote); }
    if (off) {
        if (there || !HasText(emu, "disable_overlay.txt", "imgui_impl_vulkan")) return;   // not the emulator, or a build without that overlay
        CreateDirectoryA(dir, nullptr);
        if (FILE* f = fopen(file, "wb")) { fwrite(kOverlayNote, 1, sizeof kOverlayNote - 1, f); fclose(f); Log("Vulkan: turned the Steam emulator's overlay off (%s), it crashes the game under DXVK", file); }
        else Log("Vulkan: could not write %s; the Steam emulator's overlay may crash the game under DXVK", file);
    } else if (ours) {
        DeleteFileA(file); RemoveDirectoryA(dir);      // the folder only goes if nothing else is in it
        Log("Vulkan off: the Steam emulator's overlay is back on (removed %s)", file);
    }
}

void RendererEarly() {          // DllMain, after the settings are read and before the game starts Steam
    s_wanted = cfg.vulkan;
    EmuOverlay(cfg.vulkan && RendererDxvkFound());
}

static IDirect3D9* TryDxvk(UINT sdk) {
    char path[MAX_PATH]; DxvkPath(path, sizeof path);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) { snprintf(s_problem, sizeof s_problem, "DXVK is not in the game folder (dxvk\\d3d9.dll)."); return nullptr; }
    if (!LoadLibraryA("vulkan-1.dll")) { snprintf(s_problem, sizeof s_problem, "This PC has no Vulkan driver."); return nullptr; }
    char env[8]; if (!GetEnvironmentVariableA("DXVK_LOG_PATH", env, sizeof env)) SetEnvironmentVariableA("DXVK_LOG_PATH", ModDir());   // its log next to the mod's
    if (SplitGuest() && !GetEnvironmentVariableA("DXVK_LOG_LEVEL", env, sizeof env)) SetEnvironmentVariableA("DXVK_LOG_LEVEL", "none");   // split screen: player 1's copy keeps the one log
    // A full path loads DXVK as a module of its own, beside the Windows d3d9.dll the game already has loaded.
    HMODULE m = LoadLibraryExA(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    auto create = m ? (IDirect3D9*(WINAPI*)(UINT))GetProcAddress(m, "Direct3DCreate9") : nullptr;
    if (!create) { snprintf(s_problem, sizeof s_problem, "DXVK could not be loaded (error %lu).", GetLastError()); return nullptr; }
    IDirect3D9* o = create(sdk);
    if (!o) { snprintf(s_problem, sizeof s_problem, "DXVK could not start Vulkan on this PC."); return nullptr; }
    if (!o->GetAdapterCount()) { o->Release(); snprintf(s_problem, sizeof s_problem, "DXVK found no graphics card it can use (it needs Vulkan 1.3)."); return nullptr; }
    D3DADAPTER_IDENTIFIER9 id = {}; if (SUCCEEDED(o->GetAdapterIdentifier(0, 0, &id))) strncpy(s_gpu, id.Description, sizeof s_gpu - 1);
    return o;
}

IDirect3D9* RendererCreate(UINT sdk) {
    if (s_wanted < 0) s_wanted = cfg.vulkan;
    if (s_wanted) {
        if (IDirect3D9* o = TryDxvk(sdk)) {
            s_inUse = 1;
            Log("Renderer: Vulkan through DXVK (dxvk\\d3d9.dll) on %s", s_gpu[0] ? s_gpu : "the graphics card");
#ifdef DIAG
            { extern void DiagWatchAbort(HMODULE); char p[MAX_PATH]; DxvkPath(p, sizeof p); DiagWatchAbort(GetModuleHandleA(p)); }
#endif
            return o;
        }
        Log("Renderer: Vulkan is on, but %s Starting on Direct3D 9 instead.", s_problem);
    }
    HMODULE sys = LoadLibraryA("d3d9.dll");       // the one the game itself loaded
    auto create = sys ? (IDirect3D9*(WINAPI*)(UINT))GetProcAddress(sys, "Direct3DCreate9") : nullptr;
    char p[MAX_PATH] = "", here[MAX_PATH]; if (sys) GetModuleFileNameA(sys, p, sizeof p);
    snprintf(here, sizeof here, "%s\\", ModDir()); s_inUse = !_strnicmp(p, here, strlen(here)) ? 2 : 0;
    Log(s_inUse == 2 ? "Renderer: the d3d9.dll in the game folder (%s)" : "Renderer: Direct3D 9 (%s)", p);
#ifdef DIAG
    { extern void DiagWatchAbort(HMODULE); DiagWatchAbort(sys); }
#endif
    return create ? create(sdk) : nullptr;
}

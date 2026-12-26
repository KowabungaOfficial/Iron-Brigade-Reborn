// Updates. A few seconds after the game starts, a thread asks GitHub for the mod's latest release. If it is newer than
// this one, the title screen's main menu shows, once per start of the game, a question: Yes, No or Never Show Again.
// Nothing is downloaded or changed before the player answers Yes. Then:
//   * the release's zip is downloaded over HTTPS into memory, and its size and SHA-256 are compared with what GitHub lists;
//   * every file in it is unpacked and checked (CRC-32) and written next to the one it replaces, as NAME.ibr-new;
//   * only when all of them are there, the old files are renamed to NAME.ibr-old (Windows allows that for a dll in use)
//     and the new ones take their names. If any step fails, the old files get their names back;
//   * the game is started again with the same command line, and this one closes. The next start deletes the old files.
// Settings (IronBrigadeReborn.ini) and saves are never touched. "Never Show Again" is the setting Check for Updates
// (Graphics Options > More Options, or F10), and turns the check itself off.
#include "common.h"
#include "imgui.h"
#include "json.h"
#include <winhttp.h>
#include <string.h>
#include <stdlib.h>
#include <float.h>

#define RELEASES L"https://api.github.com/repos/KowabungaOfficial/Iron-Brigade-Reborn/releases/latest"
static const char kList[] = "IronBrigadeReborn.update";      // the replaced files the next start deletes
HWND SplitGameWindow(); WORD PadsPressed();

enum { uNone, uAsk, uDownload, uInstall, uRestart, uFailed, uInstalled };
static volatile LONG s_state;                                // what is on the screen
static volatile LONG s_found, s_checked, s_cancel, s_menu;   // checked: 1 under way, 2 done, 3 failed; menu: the main menu is open
static char s_new[24], s_why[200]; static wchar_t s_url[600]; static DWORD s_size; static char s_sha[65];
static volatile LONG s_got; static bool s_asked; static DWORD s_openedAt, s_menuAt; static int s_sel; static float s_mx = -1, s_my = -1; static volatile LONG s_click;

// ------------------------------------------------------------ version numbers
static bool Version(const char* s, int v[4]) {               // "v3.5.6", "3.6"
    memset(v, 0, 16); while (*s && (*s < '0' || *s > '9')) s++; if (!*s) return false;
    for (int i = 0; i < 4; i++) { v[i] = atoi(s); while (*s >= '0' && *s <= '9') s++; if (*s != '.') break; s++; } return true;
}
static bool Newer(const char* a, const char* b) { int x[4], y[4]; if (!Version(a, x) || !Version(b, y)) return false; for (int i = 0; i < 4; i++) if (x[i] != y[i]) return x[i] > y[i]; return false; }

// ------------------------------------------------------------ SHA-256 and CRC-32
static void Sha256(const uint8_t* d, size_t n, char hex[65]) {
    static const uint32_t K[64] = { 0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
    uint32_t h[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    auto rot = [](uint32_t x, int k) { return x >> k | x << (32 - k); };
    size_t full = n / 64, total = (n + 9 + 63) / 64;
    for (size_t b = 0; b < total; b++) {
        uint8_t t[64]; const uint8_t* p = d + b * 64;
        if (b >= full) { memset(t, 0, 64); size_t at = b * 64; if (at < n) memcpy(t, d + at, n - at); if (n >= at && n < at + 64) t[n - at] = 0x80; if (b == total - 1) for (int i = 0; i < 8; i++) t[63 - i] = (uint8_t)((uint64_t)n * 8 >> (i * 8)); p = t; }
        uint32_t w[64]; for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (rot(w[i - 15], 7) ^ rot(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (rot(w[i - 2], 17) ^ rot(w[i - 2], 19) ^ w[i - 2] >> 10);
        uint32_t v[8]; memcpy(v, h, 32);
        for (int i = 0; i < 64; i++) { uint32_t t1 = v[7] + (rot(v[4], 6) ^ rot(v[4], 11) ^ rot(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i], t2 = (rot(v[0], 2) ^ rot(v[0], 13) ^ rot(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            v[7] = v[6]; v[6] = v[5]; v[5] = v[4]; v[4] = v[3] + t1; v[3] = v[2]; v[2] = v[1]; v[1] = v[0]; v[0] = t1 + t2; }
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
    for (int i = 0; i < 8; i++) snprintf(hex + i * 8, 9, "%08x", h[i]);
}
static uint32_t Crc32(const uint8_t* d, size_t n) {
    static uint32_t t[256]; if (!t[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ c >> 1 : c >> 1; t[i] = c; }
    uint32_t c = ~0u; while (n--) c = t[(c ^ *d++) & 255] ^ c >> 8; return ~c;
}

// ------------------------------------------------------------ HTTPS (Windows' own WinHTTP, loaded only when needed)
#define HTTP(F) F(WinHttpOpen) F(WinHttpCrackUrl) F(WinHttpConnect) F(WinHttpOpenRequest) F(WinHttpSendRequest) F(WinHttpReceiveResponse) F(WinHttpQueryHeaders) F(WinHttpReadData) F(WinHttpCloseHandle) F(WinHttpSetTimeouts) F(WinHttpSetOption)
static struct {
#define F(n) decltype(&::n) n;
    HTTP(F)
#undef F
} H;
static bool HttpReady() {
    static int ok; if (ok) return ok > 0; HMODULE m = LoadLibraryA("winhttp.dll"); ok = m ? 1 : -1;
#define F(n) if (m && !(H.n = (decltype(&::n))GetProcAddress(m, #n))) ok = -1;
    HTTP(F)
#undef F
    return ok > 0;
}
// The whole answer in memory (freed by the caller; one zero byte follows it), or null with the reason in `why`.
static uint8_t* Get(const wchar_t* url, size_t most, size_t* n, char* why, size_t whyCap, volatile LONG* got, volatile LONG* cancel) {
    *n = 0; if (!HttpReady()) { snprintf(why, whyCap, "Windows' HTTP library is missing"); return nullptr; }
    URL_COMPONENTS u = {}; wchar_t host[256], path[1024]; u.dwStructSize = sizeof u; u.lpszHostName = host; u.dwHostNameLength = 256; u.lpszUrlPath = path; u.dwUrlPathLength = 1024;
    if (!H.WinHttpCrackUrl(url, 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) { snprintf(why, whyCap, "not an HTTPS address"); return nullptr; }
    const wchar_t* agent = L"IronBrigadeReborn/" IBR_VERSIONW;
    HINTERNET s = H.WinHttpOpen(agent, 4 /* the system's proxy settings (Windows 8.1 on) */, nullptr, nullptr, 0), c = nullptr, r = nullptr; if (!s) s = H.WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    uint8_t* b = nullptr; size_t len = 0, cap = 0; DWORD st = 0, k = sizeof st; bool ok = false; const char* step = "";
    if (s) {
        DWORD tls = 0x800 | 0x2000; if (!H.WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls)) { tls = 0x800; H.WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls); }   // TLS 1.2 and 1.3
        H.WinHttpSetTimeouts(s, 10000, 10000, 15000, 30000); step = "no connection to GitHub";
        c = H.WinHttpConnect(s, host, u.nPort, 0); if (c) r = H.WinHttpOpenRequest(c, L"GET", path, nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE);
        if (r && H.WinHttpSendRequest(r, L"Accept: application/vnd.github+json, application/octet-stream\r\n", (DWORD)-1, nullptr, 0, 0, 0) && H.WinHttpReceiveResponse(r, nullptr)) {
            H.WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &st, &k, nullptr);
            if (st == 200) for (step = "the connection broke off";;) {
                if (cancel && *cancel) break;
                if (cap - len < 65536 + 1) { cap = cap ? cap * 2 : 1 << 18; if (uint8_t* x = (uint8_t*)realloc(b, cap)) b = x; else { step = "not enough memory"; break; } }
                DWORD in = 0; if (!H.WinHttpReadData(r, b + len, 65536, &in)) break;
                if (!in) { ok = true; break; } len += in; if (got) *got = (LONG)len; if (len > most) { step = "more data than expected"; break; }
            }
        }
    }
    DWORD err = GetLastError(); if (r) H.WinHttpCloseHandle(r); if (c) H.WinHttpCloseHandle(c); if (s) H.WinHttpCloseHandle(s);
    if (ok) { b[len] = 0; *n = len; return b; }
    free(b); if (st && st != 200) snprintf(why, whyCap, "GitHub answered with error %lu", (unsigned long)st); else snprintf(why, whyCap, "%s (%lu)", step, (unsigned long)err); return nullptr;
}

// ------------------------------------------------------------ the check
static void DeleteOld() {                                    // what the last update replaced
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\%s", ModDir(), kList); FILE* f = fopen(p, "rb"); if (!f) return;
    char line[260]; bool all = true; while (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; size_t n = strlen(line); if (n < 9 || strstr(line, "..") || strchr(line, ':') || strncmp(line + n - 8, ".ibr-old", 8)) continue;
        char o[MAX_PATH]; snprintf(o, sizeof o, "%s\\%s", ModDir(), line); if (!DeleteFileA(o) && GetLastError() != ERROR_FILE_NOT_FOUND) all = false; }
    fclose(f); if (all) { DeleteFileA(p); Log("Update: the replaced files are deleted"); }
}
static DWORD WINAPI Check(void*) {
    Sleep(4000); DeleteOld(); if (!cfg.updateCheck) { InterlockedExchange(&s_checked, 0); return 0; }
    char why[160] = ""; size_t n = 0; uint8_t* t = Get(RELEASES, 1 << 21, &n, why, sizeof why, nullptr, nullptr);
    if (!t) { Log("Update check: %s", why); InterlockedExchange(&s_checked, 3); return 0; }
    JVal v; bool ok = JsonParse((const char*)t, v); const char* tag = v.S("tag_name"); int num[4];
    if (!ok || !Version(tag, num)) { Log("Update check: GitHub's answer was not understood"); InterlockedExchange(&s_checked, 3); }
    else if (!Newer(tag, IBR_VERSION)) { Log("Update check: %s is the latest version", IBR_VERSION); InterlockedExchange(&s_checked, 2); }
    else {
        const JVal *as = v.Get("assets"), *zip = nullptr; for (int i = 0; as && i < as->n; i++) { const char* nm = as->kids[i].S("name"); size_t l = strlen(nm); if (l > 4 && !_stricmp(nm + l - 4, ".zip") && (!zip || !_strnicmp(nm, "Iron-Brigade-Reborn", 19))) zip = &as->kids[i]; }
        const char* url = zip ? zip->S("browser_download_url") : ""; const char* dg = zip ? zip->S("digest") : "";
        if (strncmp(url, "https://github.com/KowabungaOfficial/Iron-Brigade-Reborn/", 57) || strlen(url) >= 590) { Log("Update check: version %s has no download yet", tag); InterlockedExchange(&s_checked, 2); }
        else {
            snprintf(s_new, sizeof s_new, num[3] ? "%d.%d.%d.%d" : "%d.%d.%d", num[0], num[1], num[2], num[3]); size_t i = 0; for (; url[i]; i++) s_url[i] = (wchar_t)(unsigned char)url[i]; s_url[i] = 0;
            s_size = (DWORD)zip->N("size"); s_sha[0] = 0; if (!strncmp(dg, "sha256:", 7) && strlen(dg) == 71) strcpy(s_sha, dg + 7);
            Log("Update check: version %s is available (this is %s)", s_new, IBR_VERSION); InterlockedExchange(&s_checked, 2); InterlockedExchange(&s_found, 1);
        }
    }
    v.Free(); free(t); return 0;
}
void UpdateCheckNow() {                                      // at the start, and when the setting is turned back on
    if (SplitGuest() || !g_exeOk) return; if (InterlockedCompareExchange(&s_checked, 1, 0) != 0) return;
    if (HANDLE h = CreateThread(nullptr, 0, Check, nullptr, 0, nullptr)) CloseHandle(h);
}
const char* UpdateStatus() {
    static char t[160];
    if (s_found) snprintf(t, sizeof t, "This is version %s. Version %s is available: the main menu offers it when the game starts.", IBR_VERSION, s_new);
    else snprintf(t, sizeof t, "This is version %s.%s", IBR_VERSION, s_checked == 2 ? " It is the latest one." : s_checked == 3 ? " GitHub could not be reached to look for a newer one." : "");
    return t;
}

// ------------------------------------------------------------ unpacking and installing
struct Item { char name[160]; const uint8_t* data; uint32_t packed, size, crc; int method; bool same, moved, placed; char old[176]; };
static uint32_t U32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t U16(const uint8_t* p) { return p[0] | p[1] << 8; }
static bool SafeName(const char* s) {                        // inside the game folder, and nothing the player or the game owns
    if (!*s || *s == '/' || strstr(s, "..")) return false;
    for (const char* p = s; *p; p++) if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr(" ._-()/", *p))) return false;
    const char* e = strrchr(s, '.'); static const char* no[] = { ".ini", ".exe", ".sav", ".cmd", ".bat", ".ibr-old", ".ibr-new" }; for (auto x : no) if (e && !_stricmp(e, x)) return false;
    return true;
}
static Item* ReadZip(const uint8_t* z, size_t n, int* count, char* why, size_t cap) {
    *count = 0; size_t e = n < 22 ? 0 : n - 22; while (e && U32(z + e) != 0x06054b50) e--;
    if (n < 22 || U32(z + e) != 0x06054b50) { snprintf(why, cap, "the download is not a zip file"); return nullptr; }
    int total = U16(z + e + 10); size_t at = U32(z + e + 16); Item* it = (Item*)calloc(total ? total : 1, sizeof(Item)); if (!it) return nullptr; int k = 0; bool bad = total > 500;
    for (int i = 0; i < total && !bad; i++) {
        if (at + 46 > n || U32(z + at) != 0x02014b50) { bad = true; break; } const uint8_t* c = z + at; uint32_t ln = U16(c + 28), lh = U32(c + 42); if (at + 46 + ln > n) { bad = true; break; }
        Item& x = it[k]; x.method = U16(c + 10); x.crc = U32(c + 16); x.packed = U32(c + 20); x.size = U32(c + 24); at += 46 + ln + U16(c + 30) + U16(c + 32);
        if (ln && c[46 + ln - 1] == '/') continue;           // a folder
        if (ln >= sizeof x.name - 10 || lh + 30 > n || U32(z + lh) != 0x04034b50) { bad = true; break; }
        memcpy(x.name, c + 46, ln); x.name[ln] = 0; size_t d = (size_t)lh + 30 + U16(z + lh + 26) + U16(z + lh + 28); if (d + x.packed > n || x.size > 200u << 20 || (x.method != 0 && x.method != 8)) { bad = true; break; } x.data = z + d; k++;
    }
    if (bad || !k) { snprintf(why, cap, "the zip file is damaged"); free(it); return nullptr; }
    // everything is in one folder ("Iron Brigade Reborn"): the files go into the game folder without it
    const char* s0 = strchr(it[0].name, '/'); size_t pre = s0 ? s0 - it[0].name + 1 : 0; for (int i = 1; i < k && pre; i++) if (strncmp(it[i].name, it[0].name, pre)) pre = 0;
    bool mod = false; for (int i = 0; i < k; i++) { if (pre) memmove(it[i].name, it[i].name + pre, strlen(it[i].name + pre) + 1); if (!strcmp(it[i].name, "dinput8.dll")) mod = true; }
    int m = 0; for (int i = 0; i < k; i++) if (SafeName(it[i].name)) { if (m != i) it[m] = it[i]; m++; } else Log("Update: %s in the zip is left out", it[i].name);
    if (!mod) { snprintf(why, cap, "the zip file is not this mod"); free(it); return nullptr; }
    *count = m; return it;
}
static uint8_t* Unpack(const Item& x) {
    uint8_t* o = (uint8_t*)malloc(x.size + 1); if (!o) return nullptr; bool ok;
    if (x.method == 0) { ok = x.packed == x.size; if (ok) memcpy(o, x.data, x.size); } else ok = InflateZ(x.data - 2, x.packed + 2, o, x.size) == x.size;     // no zlib header here: it skips two bytes
    if (!ok || Crc32(o, x.size) != x.crc) { free(o); return nullptr; } return o;
}
static void PathOf(const char* name, const char* end, char* out) { snprintf(out, MAX_PATH, "%s\\%s%s", ModDir(), name, end); for (char* p = out + strlen(ModDir()); *p; p++) if (*p == '/') *p = '\\'; }
static bool SameFile(const char* path, const uint8_t* d, uint32_t n) {
    FILE* f = fopen(path, "rb"); if (!f) return false; fseek(f, 0, SEEK_END); bool same = (uint32_t)ftell(f) == n; fseek(f, 0, SEEK_SET); static uint8_t b[65536]; uint32_t at = 0;
    while (same && at < n) { size_t k = fread(b, 1, sizeof b, f); if (!k || at + k > n || memcmp(b, d + at, k)) same = false; at += (uint32_t)k; } fclose(f); return same;
}
#ifdef DIAG
int g_updFail = -1;                                          // test builds: the file that can't be put in place
#endif
static bool Install(const uint8_t* z, size_t n, char* why, size_t cap) {
    int k = 0; Item* it = ReadZip(z, n, &k, why, cap); if (!it) return false; bool ok = true; char a[MAX_PATH], b[MAX_PATH];
    // 1: all new files, next to the old ones
    for (int i = 0; i < k && ok; i++) {
        uint8_t* d = Unpack(it[i]); if (!d) { snprintf(why, cap, "a file in the download is damaged (%s)", it[i].name); ok = false; break; }
        PathOf(it[i].name, "", a); PathOf(it[i].name, ".ibr-new", b);
        if (SameFile(a, d, it[i].size)) it[i].same = true;
        else {
            for (char* s = a + strlen(ModDir()) + 1; (s = strchr(s, '\\')); s++) { *s = 0; CreateDirectoryA(a, nullptr); *s = '\\'; }
            FILE* f = fopen(b, "wb"); bool w = f && fwrite(d, 1, it[i].size, f) == it[i].size; if (f && fclose(f)) w = false;
            if (!w || !SameFile(b, d, it[i].size)) { snprintf(why, cap, "the game folder can't be written to (%s)", it[i].name); ok = false; }
        }
        free(d);
    }
    // 2: they change places
    for (int i = 0; i < k && ok; i++) {
        if (it[i].same) continue; PathOf(it[i].name, "", a);
        if (GetFileAttributesA(a) != INVALID_FILE_ATTRIBUTES) {
            SetFileAttributesA(a, FILE_ATTRIBUTE_NORMAL); int q = 0;                     // an older .ibr-old may still be in use by a game that has not closed
            for (; q < 9 && !it[i].moved; q++) { snprintf(it[i].old, sizeof it[i].old, q ? "%s.%d.ibr-old" : "%s.ibr-old", it[i].name, q); PathOf(it[i].old, "", b); it[i].moved = MoveFileExA(a, b, MOVEFILE_REPLACE_EXISTING) != 0; }
            if (!it[i].moved) { snprintf(why, cap, "a file could not be replaced: %s (error %lu)", it[i].name, (unsigned long)GetLastError()); ok = false; break; }
        }
        PathOf(it[i].name, ".ibr-new", b);
#ifdef DIAG
        if (g_updFail == i) { SetLastError(ERROR_ACCESS_DENIED); snprintf(why, cap, "a file could not be put in place: %s (test)", it[i].name); ok = false; break; }
#endif
        it[i].placed = MoveFileA(b, a) != 0; if (!it[i].placed) { snprintf(why, cap, "a file could not be put in place: %s (error %lu)", it[i].name, (unsigned long)GetLastError()); ok = false; }
    }
    if (!ok) {                                               // back to how it was
        for (int i = k - 1; i >= 0; i--) { PathOf(it[i].name, "", a);
            if (it[i].placed) DeleteFileA(a); if (it[i].moved) { PathOf(it[i].old, "", b); if (!MoveFileExA(b, a, MOVEFILE_REPLACE_EXISTING)) Log("Update: %s could not get its name back (%lu)", it[i].old, (unsigned long)GetLastError()); }
            PathOf(it[i].name, ".ibr-new", b); DeleteFileA(b); }
    } else {
        PathOf(kList, "", a); FILE* f = fopen(a, "ab"); int c = 0; for (int i = 0; i < k; i++) { if (it[i].moved && f) fprintf(f, "%s\r\n", it[i].old); c += !it[i].same; } if (f) fclose(f);
        Log("Update: version %s installed, %d of %d files changed", s_new, c, k);
    }
    free(it); return ok;
}

// ------------------------------------------------------------ starting the game again
// The new copy waits for the old one to be gone (it is told which one that is), so the two never use the saves at once.
void UpdateWaitForOld() {
    char b[16]; if (!GetEnvironmentVariableA("IBR_AFTER", b, sizeof b)) return; SetEnvironmentVariableA("IBR_AFTER", nullptr);
    if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, strtoul(b, nullptr, 10))) { WaitForSingleObject(h, 8000); CloseHandle(h); }
}
static bool Restart() {
    char exe[MAX_PATH], b[16]; GetModuleFileNameA(nullptr, exe, sizeof exe); char* cmd = _strdup(GetCommandLineA()); snprintf(b, sizeof b, "%lu", (unsigned long)GetCurrentProcessId()); SetEnvironmentVariableA("IBR_AFTER", b);
    STARTUPINFOA si = { sizeof si }; PROCESS_INFORMATION pi = {}; bool ok = CreateProcessA(exe, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi) != 0; free(cmd); SetEnvironmentVariableA("IBR_AFTER", nullptr);
    if (!ok) { Log("Update: the game could not be started again (%lu)", (unsigned long)GetLastError()); return false; }
    AllowSetForegroundWindow(pi.dwProcessId); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); Log("Update: starting the game again"); return true;
}
static void CloseGame() { if (HWND w = SplitGameWindow()) PostMessageA(w, WM_CLOSE, 0, 0); Sleep(3000); TerminateProcess(GetCurrentProcess(), 0); }

static DWORD WINAPI Fetch(void*) {
    size_t n = 0; char why[160] = "", hex[65]; Log("Update: downloading version %s", s_new);
    uint8_t* z = Get(s_url, s_size ? s_size : 100u << 20, &n, why, sizeof why, &s_got, &s_cancel); bool ok = z != nullptr;
    if (s_cancel) { free(z); Log("Update: cancelled"); InterlockedExchange(&s_state, uNone); return 0; }
    if (ok && s_size && n != s_size) { snprintf(why, sizeof why, "the download is not complete"); ok = false; }
    if (ok && s_sha[0]) { Sha256(z, n, hex); if (_stricmp(hex, s_sha)) { snprintf(why, sizeof why, "the download does not match the one GitHub lists"); ok = false; } }
    if (ok && InterlockedCompareExchange(&s_state, uInstall, uDownload) == uDownload) { Log("Update: %u bytes, SHA-256 %s", (unsigned)n, s_sha[0] ? "as GitHub lists it" : "not listed"); ok = Install(z, n, why, sizeof why); }
    free(z);
    if (!ok) { Log("Update: failed, %s; nothing was changed", why); snprintf(s_why, sizeof s_why, "%c%s.", why[0] >= 'a' && why[0] <= 'z' ? why[0] - 32 : why[0], why + 1); s_sel = 0; InterlockedExchange(&s_state, uFailed); return 0; }
    InterlockedExchange(&s_state, uRestart); Sleep(700);
    if (Restart()) CloseGame(); else InterlockedExchange(&s_state, uInstalled);
    return 0;
}

// ------------------------------------------------------------ the question (main thread)
bool UpdateOpen() { return s_state != uNone; }
void UpdateMenu(bool open) { InterlockedExchange(&s_menu, open); if (open) s_menuAt = GetTickCount(); }      // the title screen's main menu says so (menu/pause.py)
static int Buttons() { return s_state == uAsk ? 3 : s_state == uFailed || s_state == uInstalled ? 1 : 0; }
static void Choose(int i) {
    if (s_state == uAsk) {
        if (i == 0) { Log("Update: the player chose Yes"); InterlockedExchange(&s_cancel, 0); InterlockedExchange(&s_got, 0); InterlockedExchange(&s_state, uDownload);
            if (HANDLE h = CreateThread(nullptr, 0, Fetch, nullptr, 0, nullptr)) CloseHandle(h); else InterlockedExchange(&s_state, uNone); return; }
        if (i == 2) { cfg.updateCheck = 0; SaveSettings(); } Log(i == 2 ? "Update: Never Show Again" : "Update: No"); InterlockedExchange(&s_state, uNone);
    } else if (s_state == uFailed) InterlockedExchange(&s_state, uNone);
    else if (s_state == uInstalled) { InterlockedExchange(&s_state, uRestart); if (HWND w = SplitGameWindow()) PostMessageA(w, WM_CLOSE, 0, 0); }
}
static void Back() { if (s_state == uAsk) Choose(1); else if (s_state == uDownload) InterlockedExchange(&s_cancel, 1); else if (s_state == uFailed) Choose(0); }
static bool Early() { return GetTickCount() - s_openedAt < 700; }     // the key press that opened the main menu must not answer the question
bool UpdateMessage(HWND h, UINT m, WPARAM w, LPARAM l) {     // true: the game does not get it
    if (s_state == uNone) return false;
    if (m == WM_MOUSEMOVE || m == WM_LBUTTONDOWN) { static LPARAM last; RECT c; if (m == WM_MOUSEMOVE && l == last) return true; last = l;      // Windows also sends moves for a mouse that lies still
        if (GetClientRect(h, &c) && c.right > 0 && c.bottom > 0) { s_mx = (float)(short)LOWORD(l) / c.right; s_my = (float)(short)HIWORD(l) / c.bottom; } if (m == WM_LBUTTONDOWN && !Early()) InterlockedExchange(&s_click, 1); return true; }
    if (m == WM_KEYDOWN && !(l & 0x40000000) && !Early()) { int n = Buttons();
        if (w == VK_ESCAPE || w == VK_BACK) Back(); else if (n && (w == VK_RETURN || w == VK_SPACE)) Choose(s_sel);
        else if (n && (w == VK_RIGHT || w == VK_DOWN || w == VK_TAB || w == 'D' || w == 'S')) s_sel = (s_sel + 1) % n; else if (n && (w == VK_LEFT || w == VK_UP || w == 'A' || w == 'W')) s_sel = (s_sel + n - 1) % n;
        s_mx = s_my = -1; return true; }
    if (m == WM_KEYUP || m == WM_SYSKEYUP || m == WM_LBUTTONUP || m == WM_RBUTTONUP || m == WM_MBUTTONUP) return false;      // releases reach the game, so nothing sticks
    return m == WM_KEYDOWN || m == WM_CHAR || (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST);
}
static struct { float x0, y0, x1, y1; } s_btn[3];            // the buttons as drawn, in parts of the screen
void UpdatePump() {                                          // every pass of the game's loop
    if (SplitGuest()) return;
    if (s_state == uNone) {
        if (s_found && !s_asked && s_menu && cfg.updateCheck && GetTickCount() - s_menuAt > 300 && !InputBlocked() && !SplitRunning()) {
            s_asked = true; s_sel = 0; s_mx = s_my = -1; s_openedAt = GetTickCount(); PadsPressed(); InterlockedExchange(&s_click, 0); InterlockedExchange(&s_state, uAsk); Log("Update: asking (%s, %s)", IBR_VERSION, s_new); }
        return;
    }
    int n = Buttons(), over = -1; for (int i = 0; i < n; i++) if (s_mx >= s_btn[i].x0 && s_mx < s_btn[i].x1 && s_my >= s_btn[i].y0 && s_my < s_btn[i].y1) over = i;
    if (over >= 0) s_sel = over; if (s_sel >= n) s_sel = 0;
    if (InterlockedExchange(&s_click, 0) && over >= 0) { Choose(over); return; }
    WORD b = PadsPressed(); if (Early() || !b) return; if (b & 0x000f) s_mx = s_my = -1;
    if (b & 0x2000) Back(); else if (n && (b & 0x1010)) Choose(s_sel); else if (n && (b & (8 | 2))) s_sel = (s_sel + 1) % n; else if (n && (b & (4 | 1))) s_sel = (s_sel + n - 1) % n;
}

// ------------------------------------------------------------ and how it looks (render thread, inside an ImGui frame)
void UpdateDraw(float w, float h) {
    LONG st = s_state; if (st == uNone) return;
    ImGui::SetNextWindowPos(ImVec2(0, 0)); ImGui::SetNextWindowSize(ImVec2(w, h)); ImGui::SetNextWindowBgAlpha(.6f);
    const ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing;
    if (!ImGui::Begin("##update", nullptr, fl)) { ImGui::End(); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList(); ImFont* f = ImGui::GetFont(); float u = h / 1080.f; if (u < .5f) u = .5f; if (u > w / 1100.f) u = w / 1100.f;
    const ImU32 kText = IM_COL32(240, 232, 200, 255), kDim = IM_COL32(170, 160, 130, 255), kGold = IM_COL32(232, 190, 70, 255), kRed = IM_COL32(200, 70, 50, 255), kDark = IM_COL32(26, 26, 20, 255);
    auto text = [&](float size, float x, float y, ImU32 col, const char* s) { ImVec2 sz = f->CalcTextSizeA(size, FLT_MAX, 0, s); dl->AddText(f, size, ImVec2(x - sz.x * .5f, y), col, s); };
    float cx = w * .5f, pw = 1000 * u, ph = 400 * u, x0 = cx - pw * .5f, y0 = h * .5f - ph * .5f; char t[260];
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + pw, y0 + ph), IM_COL32(38, 38, 28, 245), 6 * u); dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + pw, y0 + ph), kGold, 6 * u, 0, 3 * u);
    const char* labels[3] = { "YES", "NO", "NEVER SHOW AGAIN" }; int n = 0; const char* hint = nullptr;
    if (st == uAsk) {
        snprintf(t, sizeof t, "Update Available (%s \xe2\x86\x92 %s)", IBR_VERSION, s_new); text(48 * u, cx, y0 + 44 * u, kRed, t);
        text(30 * u, cx, y0 + 128 * u, kText, "Would you like to download and install the latest update?");
        text(21 * u, cx, y0 + 176 * u, kDim, "The game restarts when it is done. Your settings and saves stay as they are.");
        text(21 * u, cx, y0 + 336 * u, kDim, "Never Show Again can be undone: Graphics Options > More Options > Check for Updates."); n = 3; hint = "ENTER or A: choose        ESC or B: no";
    } else if (st == uDownload) {
        snprintf(t, sizeof t, "Downloading %s", s_new); text(48 * u, cx, y0 + 60 * u, kRed, t); float p = s_size ? (float)s_got / s_size : 0; if (p > 1) p = 1;
        ImVec2 a(x0 + 90 * u, y0 + 180 * u), b(x0 + pw - 90 * u, y0 + 216 * u); dl->AddRectFilled(a, b, kDark, 4 * u); dl->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * p, b.y), kGold, 4 * u); dl->AddRect(a, b, kDim, 4 * u, 0, 2 * u);
        snprintf(t, sizeof t, "%.1f of %.1f MB", s_got / 1048576.f, s_size / 1048576.f); text(26 * u, cx, y0 + 244 * u, kText, t); hint = s_cancel ? "Cancelling..." : "ESC or B: cancel";
    } else if (st == uInstall || st == uRestart) {
        snprintf(t, sizeof t, st == uInstall ? "Installing %s" : "Version %s is installed", s_new); text(48 * u, cx, y0 + 110 * u, kRed, t); text(30 * u, cx, y0 + 210 * u, kText, st == uInstall ? "One moment..." : "Restarting the game...");
    } else if (st == uFailed) {
        text(48 * u, cx, y0 + 44 * u, kRed, "The update was not installed"); text(28 * u, cx, y0 + 128 * u, kText, s_why); text(24 * u, cx, y0 + 176 * u, kDim, "Nothing was changed. The game asks again the next time it starts."); labels[0] = "OK"; n = 1; hint = "ENTER or A: OK";
    } else if (st == uInstalled) {
        snprintf(t, sizeof t, "Version %s is installed", s_new); text(48 * u, cx, y0 + 60 * u, kRed, t); text(28 * u, cx, y0 + 150 * u, kText, "The game could not restart itself: start it again to use the new version."); labels[0] = "CLOSE THE GAME"; n = 1; hint = "ENTER or A: close the game";
    }
    const float bw[3] = { 200 * u, 200 * u, 380 * u }, bh = 66 * u, gap = 30 * u, by = y0 + 240 * u; float all = 0; for (int i = 0; i < n; i++) all += (n == 1 ? bw[2] : bw[i]) + (i ? gap : 0);
    float x = cx - all * .5f; for (int i = 0; i < n; i++) { float wd = n == 1 ? bw[2] : bw[i]; bool on = i == s_sel; ImVec2 a(x, by), b(x + wd, by + bh);
        dl->AddRectFilled(a, b, on ? kGold : IM_COL32(60, 58, 42, 255), 5 * u); dl->AddRect(a, b, on ? kText : kDim, 5 * u, 0, 2 * u); text(30 * u, x + wd * .5f, by + 16 * u, on ? kDark : kText, labels[i]);
        s_btn[i] = { a.x / w, a.y / h, b.x / w, b.y / h }; x += wd + gap; }
    if (hint) text(24 * u, cx, y0 + ph + 24 * u, kGold, hint);
    if (s_mx >= 0 && n) { ImGuiIO& io = ImGui::GetIO(); io.AddMousePosEvent(s_mx * w, s_my * h); }
    ImGui::End();
}

// Online play through the mod's own network (as in Decksplash Revived): the host's game is the server.
//
// Iron Brigade plays co-op through Steam: a lobby that players join, then Steam's player-to-player messages. With the
// network setting on Internet, P2P or Your Network (LAN), the game still makes those same calls, but they are
// answered here:
//   * The player whose game made the lobby is the server: the others connect to it over TCP, and every lobby change and
//     every message between players goes through it (a listen server).
//   * Internet: the host's router is asked to open the port (UPnP); players connect straight to it. If that can't
//     work they connect through P2P. P2P: no ports needed; the connection goes through both routers or, behind strict
//     firewalls and carrier-grade NAT, through a relay (iroh, in ibr_net.dll; the same library as Decksplash
//     Revived's, with Iron Brigade's own tags). LAN: only this network.
//   * Finding a game: the world match list (public games, through Nostr relays, in ibr_net.dll), invite codes, games
//     on this network (a UDP broadcast) and a typed address (IP or name, and port). The game's own matchmaking reads
//     the same list, so its own menus work too.
// With the setting on Steam the game uses Steam exactly as it always did.
#include "common.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <oleauto.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
#include "steamnet.h"
#include "json.h"
#include "imgui.h"
#include <netfw.h>

bool SplitNetOn();
bool SplitRunning();

static const char* kProto = "ibr-online-1";       // games only see and join games of the same protocol
enum { kLanPort = 28651, kMaxM = 4, kMaxFound = 32, kMaxClients = 8, kMaxPkt = 64 << 10 };
static const SteamId kLobbyMark = 0x0186000000000000ULL;     // a chat-type ID (lobby) of our own
static const SteamId kUserMark = 0x0110000100000000ULL;      // an individual user ID

// ------------------------------------------------------------ small helpers
static CRITICAL_SECTION s_lk; static bool s_lkInit;
struct Guard { Guard() { EnterCriticalSection(&s_lk); } ~Guard() { LeaveCriticalSection(&s_lk); } };
static char* Dup(const char* s) { size_t n = strlen(s ? s : "") + 1; char* d = (char*)malloc(n); memcpy(d, s ? s : "", n); return d; }
static uint32_t Rnd32() { static uint32_t x; if (!x) { LARGE_INTEGER t; QueryPerformanceCounter(&t); x = (uint32_t)t.QuadPart ^ GetCurrentProcessId() * 2654435761u ^ GetTickCount(); }
    x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
struct KVs {
    int n = 0; char* k[64]; char* v[64];
    void Clear() { for (int i = 0; i < n; i++) { free(k[i]); free(v[i]); } n = 0; }
    int Find(const char* key) const { for (int i = 0; i < n; i++) if (!strcmp(k[i], key)) return i; return -1; }
    const char* Get(const char* key) const { int i = key ? Find(key) : -1; return i >= 0 ? v[i] : ""; }
    bool Set(const char* key, const char* val) { int i = Find(key); if (i >= 0) { if (!strcmp(v[i], val)) return false; free(v[i]); v[i] = Dup(val); return true; }
        if (n >= 64) return false; k[n] = Dup(key); v[n] = Dup(val); n++; return true; }
    bool Del(const char* key) { int i = Find(key); if (i < 0) return false; free(k[i]); free(v[i]); k[i] = k[n - 1]; v[i] = v[n - 1]; n--; return true; }
    void Copy(const KVs& o) { Clear(); for (int i = 0; i < o.n; i++) Set(o.k[i], o.v[i]); }
};

// ------------------------------------------------------------ settings and who this player is
static const char* kModes[] = { "Internet", "P2P", "Your Network (LAN)", "Steam" };
bool OnlineActive() { return cfg.netMode != 3 && !SplitNetOn() && !SplitRunning(); }
static SteamId s_me; static char s_myName[64];
static void* s_realUser; static void* s_realFriends;
bool SplitGuest();
// Who this player is: the Steam account's own ID, which Steam gives even in its offline mode. It also names the folder
// the game keeps the player's progress in, so the game always sees the real one. Another player's copy on this PC
// shares the account: it is the player split screen makes of it (whose save folder starts as a copy of player 1's).
// Only with no Steam at all is the ID one of our own, kept in the settings.
static SteamId MyId() {
    if (s_me) return s_me;
    if (SplitGuest()) return s_me = 0x0110000100000000ULL + 0x49420000u + (SteamId)g_player;
    if (s_realUser) { void** vt = *(void***)s_realUser; SteamId id = 0; ((SteamId*(TC*)(void*, SteamId*))vt[2])(s_realUser, &id); if (id) return s_me = id; }
    if (!cfg.netKey) { cfg.netKey = Rnd32() | 1; SaveSettings(); }
    return s_me = kUserMark | (uint32_t)cfg.netKey;
}
static const char* MyName() {
    if (s_myName[0]) return s_myName;
    if (SplitGuest()) { snprintf(s_myName, sizeof s_myName, "Player %d", g_player); return s_myName; }
    if (s_realFriends) { void** vt = *(void***)s_realFriends; const char* n = ((const char*(TC*)(void*))vt[0])(s_realFriends); if (n && *n) { strncpy(s_myName, n, 63); return s_myName; } }
    DWORD sz = sizeof s_myName; if (!GetUserNameA(s_myName, &sz) || !s_myName[0]) strcpy(s_myName, "Player");
    return s_myName;
}

// ------------------------------------------------------------ the lobby this player is in (hosting or joined)
struct Member { SteamId id; char name[64]; KVs md; };
struct OLobby { SteamId id = 0, owner = 0; int type = 0, limit = kMaxM; bool joinable = true; int n = 0; Member m[kMaxM]; KVs data; };
static OLobby s_lob;
static int s_role;                               // 0 none, 1 host, 2 client
static int MemberIx(SteamId id) { for (int i = 0; i < s_lob.n; i++) if (s_lob.m[i].id == id) return i; return -1; }
static const char* NameOf(SteamId id) { int i = MemberIx(id); return i >= 0 ? s_lob.m[i].name : nullptr; }
// Every player's game must update at the same rate, tick for tick. With other players in the game, every game updates
// at the shared rate below, whatever each player's frame rate is; each player still sees their own frame rate, the
// frames between updates smoothed (smooth.cpp). Alone, a game runs at the player's own rate as always.
// The rate only changes while a level loads: things in a level keep the speeds they were made with. So the host's ship
// keeps the host's rate until the next load (a mission) after someone joins; the host's game says which rate it runs
// at in the lobby ("ibr_rate"), and a player who joins takes that rate at once (joining loads the host's ship).
static const int kSharedRate = 60;
static bool s_joinLoad, s_sawLoad;               // a player who joined: until the load into the host's ship is over
int OnlineTargetRate(bool* now) {                // the game's thread
    *now = false; if (!OnlineActive()) return 0;
    Guard g; if (!s_role) return 0;
    if (s_role == 2) {
        int host = atoi(s_lob.data.Get("ibr_rate"));
        if (host < 30 || host > 240) return 0;   // a host from before 3.5.3: everyone keeps their own rate
        if (s_joinLoad) { *now = true; return host; }
    }
    return s_lob.n > 1 ? kSharedRate : 0;
}
bool OnlineTogether() { Guard g; return OnlineActive() && (s_role == 2 || (s_role == 1 && s_lob.n > 1)); }
void OnlineWorldSeen(bool between) {             // the game's thread: is a level loading (no world) right now?
    if (!s_joinLoad) return;
    if (between) s_sawLoad = true; else if (s_sawLoad) { s_joinLoad = s_sawLoad = false; }
}
static void HostData(const char* k, const char* v, bool del);
void OnlineRateChanged(int rate) {               // the game's thread: the host tells its players
    Guard g; if (s_role != 1) return; char v[16]; snprintf(v, sizeof v, "%d", rate);
    if (s_lob.data.Set("ibr_rate", v)) HostData("ibr_rate", v, false);
}
static void ClearLobby() { for (int i = 0; i < kMaxM; i++) s_lob.m[i].md.Clear(); s_lob.data.Clear(); s_lob.id = s_lob.owner = 0; s_lob.n = 0; s_role = 0; }

// games found (the world list, this network, an invite code or a typed address)
struct Found { SteamId id, owner; char host[64]; int members, limit, type; bool joinable; KVs data; char direct[4][64]; int nDirect; char peer[96]; char* addrs; int where; DWORD seen; };
enum { kWhereLan = 0, kWhereNet = 1, kWhereP2P = 2, kWhereAddr = 3 };
static Found s_found[kMaxFound]; static int s_nFound;
static Found* FoundOf(SteamId id) { for (int i = 0; i < s_nFound; i++) if (s_found[i].id == id) return &s_found[i]; return nullptr; }
static Found* FoundAdd(SteamId id) {
    if (Found* f = FoundOf(id)) return f;
    if (s_nFound == kMaxFound) { int o = 0; for (int i = 1; i < s_nFound; i++) if ((LONG)(s_found[i].seen - s_found[o].seen) < 0) o = i; s_found[o].data.Clear(); free(s_found[o].addrs); s_found[o] = s_found[--s_nFound]; }
    Found& f = s_found[s_nFound++]; memset((void*)&f, 0, sizeof f); new (&f.data) KVs(); f.id = id; return &f;
}

// ------------------------------------------------------------ events for the game (delivered on its thread)
struct Ev { int id, size; uint8_t body[40]; };
static Ev s_ev[256]; static int s_evN;
static void Post(int id, const void* body, int size) { if (s_evN < 256) { s_ev[s_evN].id = id; s_ev[s_evN].size = size; memcpy(s_ev[s_evN].body, body, size); s_evN++; } }
static void PostChat(SteamId changed, uint32_t state) { LobbyChatUpdate_t u = { s_lob.id, changed, changed, state, 0 }; Post(CB_LobbyChat, &u, sizeof u); }
static void PostData(SteamId lobby, SteamId member) { LobbyDataUpdate_t u = {}; u.lobby = lobby; u.member = member; u.success = 1; Post(CB_LobbyData, &u, sizeof u); }

// packets that arrived for this player
struct Pkt { Pkt* next; SteamId from; int channel; uint32_t len; DWORD arrived; uint8_t data[1]; };
static Pkt *s_pHead, *s_pTail; static int s_pCount; static SteamId s_asked[16]; static int s_nAsked;
static DWORD s_lastMissionSend;
static void Deliver(SteamId from, int ch, const uint8_t* d, uint32_t n) {
    Pkt* p = (Pkt*)malloc(sizeof(Pkt) + n); if (!p) return;
    p->next = nullptr; p->from = from; p->channel = ch; p->len = n; p->arrived = GetTickCount(); memcpy(p->data, d, n);
    if (s_pTail) s_pTail->next = p; else s_pHead = p; s_pTail = p; s_pCount++;
    bool asked = false; for (int i = 0; i < s_nAsked; i++) if (s_asked[i] == from) asked = true;
    if (!asked && s_nAsked < 16) { s_asked[s_nAsked++] = from; P2PRequest_t q = { from }; Post(CB_P2PRequest, &q, sizeof q); }
}
static void DropPackets() { while (s_pHead) { Pkt* p = s_pHead; s_pHead = p->next; free(p); } s_pTail = nullptr; s_pCount = 0; s_nAsked = 0; }
// The same hold as split screen's: a mission packet that comes before this player's own mission started waits a moment.
static bool Waits(Pkt* p) {
    if (p->channel < 0 || p->channel >= 4 || GetTickCount() - p->arrived >= 8000) return false;
    return !s_lastMissionSend || (LONG)(p->arrived - s_lastMissionSend) > 1500;
}

// ------------------------------------------------------------ messages between the games (TCP, framed)
// frame: u32 length (of type + body), u8 type, body
enum { M_Hello = 1, M_Welcome, M_Refuse, M_Joined, M_Left, M_Data, M_MData, M_Config, M_Packet, M_Ping, M_Bye, M_Info };
struct W { uint8_t* b = nullptr; size_t n = 0, cap = 0; ~W() { free(b); }
    void Raw(const void* p, size_t k) { if (n + k > cap) { cap = (n + k) * 2 + 64; b = (uint8_t*)realloc(b, cap); } memcpy(b + n, p, k); n += k; }
    void U8(uint8_t v) { Raw(&v, 1); } void U16(uint16_t v) { Raw(&v, 2); } void U32(uint32_t v) { Raw(&v, 4); } void U64(uint64_t v) { Raw(&v, 8); }
    void S(const char* s) { size_t k = strlen(s ? s : ""); if (k > 65000) k = 65000; U16((uint16_t)k); Raw(s ? s : "", k); }
    void KV(const KVs& kv) { U16((uint16_t)kv.n); for (int i = 0; i < kv.n; i++) { S(kv.k[i]); S(kv.v[i]); } } };
struct R { const uint8_t* p; size_t n; bool bad = false;
    bool Need(size_t k) { if (n < k) { bad = true; n = 0; return false; } return true; }
    uint8_t U8() { if (!Need(1)) return 0; uint8_t v = *p; p++; n--; return v; }
    uint16_t U16() { uint16_t v = 0; if (Need(2)) { memcpy(&v, p, 2); p += 2; n -= 2; } return v; }
    uint32_t U32() { uint32_t v = 0; if (Need(4)) { memcpy(&v, p, 4); p += 4; n -= 4; } return v; }
    uint64_t U64() { uint64_t v = 0; if (Need(8)) { memcpy(&v, p, 8); p += 8; n -= 8; } return v; }
    void S(char* out, size_t cap) { uint16_t k = U16(); if (!Need(k)) { if (cap) out[0] = 0; return; } size_t c = k < cap - 1 ? k : cap - 1; memcpy(out, p, c); out[c] = 0; p += k; n -= k; }
    char* SDup() { uint16_t k = U16(); if (!Need(k)) return Dup(""); char* d = (char*)malloc(k + 1); memcpy(d, p, k); d[k] = 0; p += k; n -= k; return d; }
    void KV(KVs& kv) { kv.Clear(); int c = U16(); for (int i = 0; i < c && !bad; i++) { char* k = SDup(); char* v = SDup(); kv.Set(k, v); free(k); free(v); } } };

struct Conn { SOCKET s = INVALID_SOCKET; SteamId who = 0; uint8_t* in = nullptr; size_t inN = 0, inCap = 0; uint8_t* out = nullptr; size_t outN = 0, outCap = 0;
    bool hello = false; DWORD last = 0, pinged = 0; bool connecting = false; int purpose = 0; char name[64] = ""; bool tunnel = false; };
static void Queue(Conn& c, uint8_t type, const W& w) {
    if (c.s == INVALID_SOCKET) return; uint32_t len = (uint32_t)w.n + 1;
    if (c.outN + len + 4 > c.outCap) { c.outCap = (c.outN + len + 4) * 2 + 256; c.out = (uint8_t*)realloc(c.out, c.outCap); }
    memcpy(c.out + c.outN, &len, 4); c.out[c.outN + 4] = type; if (w.n) memcpy(c.out + c.outN + 5, w.b, w.n); c.outN += len + 4;
}
static void Close(Conn& c) { if (c.s != INVALID_SOCKET) closesocket(c.s); c.s = INVALID_SOCKET; free(c.in); free(c.out); c = Conn(); }

static Conn s_cl[kMaxClients];          // the host's side: one per player connected
static Conn s_up;                       // a joining player's side: the connection to the host
static SOCKET s_listen = INVALID_SOCKET; static int s_port; static SOCKET s_lan = INVALID_SOCKET, s_lanAsk = INVALID_SOCKET;
static HANDLE s_thread; static volatile bool s_run;
static char s_status[200]; static DWORD s_statusAt;
static void Status(const char* fmt, ...) { va_list a; va_start(a, fmt); vsnprintf(s_status, sizeof s_status, fmt, a); va_end(a); s_statusAt = GetTickCount(); Log("Online: %s", s_status); }

// ------------------------------------------------------------ a Steam emulator that keeps the game on your network
// The Goldberg Steam emulator (a steam_api.dll some copies of the game run with) patches Winsock's connect so the game
// can only reach addresses on your own network, unless steam_settings\disable_lan_only.txt sits next to it. That blocks
// the world list, invite codes, P2P relays and joining by internet address, so the Online panel says so and offers to
// create the file (the emulator reads it when the game starts).
static char s_emuDir[MAX_PATH]; static int s_lanOnly; static DWORD s_lanOnlyAt; static bool s_allowSet;
static bool EmuLanOnly() {
    if (s_lanOnlyAt && GetTickCount() - s_lanOnlyAt < 3000) return s_lanOnly > 0;
    s_lanOnlyAt = GetTickCount() | 1; s_lanOnly = 0;
    HMODULE ws = GetModuleHandleA("ws2_32.dll"), emu = GetModuleHandleA("steam_api.dll");
    if (emu && !s_emuDir[0]) { char p[MAX_PATH]; GetModuleFileNameA(emu, p, sizeof p); char* sl = strrchr(p, '\\'); if (sl) *sl = 0; strncpy(s_emuDir, p, sizeof s_emuDir - 1); }
    unsigned char* b = ws && emu ? (unsigned char*)GetProcAddress(ws, "connect") : nullptr; if (!b) return false;
    unsigned char* t = nullptr;
    if (b[0] == 0xE9) t = b + 5 + *(int*)(b + 1);
    else if (b[0] == 0x8B && b[1] == 0xFF && b[2] == 0xE9) t = b + 7 + *(int*)(b + 3);
    else if (b[0] == 0xFF && b[1] == 0x25) t = **(unsigned char***)(b + 2);
    else if (b[0] == 0x68 && b[5] == 0xC3) t = *(unsigned char**)(b + 1);
    HMODULE m = nullptr;
    if (!t || !GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)t, &m) || m != emu) return false;
    char f[MAX_PATH]; snprintf(f, sizeof f, "%s\\steam_settings\\disable_lan_only.txt", s_emuDir);
    s_lanOnly = GetFileAttributesA(f) == INVALID_FILE_ATTRIBUTES ? 1 : 0;
    static bool told; if (s_lanOnly && !told) { told = true; Log("Online: the Steam emulator (steam_api.dll) only lets the game reach your own network: no world list, invite codes, P2P or internet addresses until steam_settings\\disable_lan_only.txt is next to it"); }
    return s_lanOnly > 0;
}
static bool AllowInternet() {
    if (!s_emuDir[0]) return false;
    char d[MAX_PATH], f[MAX_PATH]; snprintf(d, sizeof d, "%s\\steam_settings", s_emuDir); CreateDirectoryA(d, nullptr);
    snprintf(f, sizeof f, "%s\\disable_lan_only.txt", d);
    HANDLE h = CreateFileA(f, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool ok = h != INVALID_HANDLE_VALUE || GetLastError() == ERROR_FILE_EXISTS; if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    Log("Online: %s %s", ok ? "created" : "could not create", f); if (ok) s_allowSet = true; return ok;
}

// ------------------------------------------------------------ Windows Firewall
// Pressing Cancel when Windows asks whether the game may use the network leaves Block rules for IronBrigade.exe, and
// then nobody on your network or the internet can reach a game you host (P2P still works: it only goes out). The rules
// can be read without admin rights, so the Online panel says what to change.
static volatile LONG s_fwState;         // 0 not checked, 1 checking, 2 nothing blocks, 3 blocked
static DWORD WINAPI FwCheckThread(void*) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); LONG result = 2; int found = 0;
    wchar_t me[MAX_PATH]; GetModuleFileNameW(nullptr, me, MAX_PATH);
    static const GUID kClsidFw = { 0xE2B3C97F, 0x6AE1, 0x41AC, { 0x81, 0x7A, 0xF6, 0xF9, 0x21, 0x66, 0xD7, 0xDD } };
    INetFwPolicy2* pol = nullptr;
    if (SUCCEEDED(CoCreateInstance(kClsidFw, nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwPolicy2), (void**)&pol)) && pol) {
        long cur = 0; pol->get_CurrentProfileTypes(&cur); bool on = false;
        static const NET_FW_PROFILE_TYPE2 profs[3] = { NET_FW_PROFILE2_DOMAIN, NET_FW_PROFILE2_PRIVATE, NET_FW_PROFILE2_PUBLIC };
        for (auto pr : profs) if (cur & pr) { VARIANT_BOOL e = 0; pol->get_FirewallEnabled(pr, &e); if (e) on = true; }
        INetFwRules* rules = nullptr; IUnknown* u = nullptr; IEnumVARIANT* en = nullptr;
        if (on && SUCCEEDED(pol->get_Rules(&rules)) && rules && SUCCEEDED(rules->get__NewEnum(&u)) && u && SUCCEEDED(u->QueryInterface(IID_IEnumVARIANT, (void**)&en)) && en) {
            VARIANT v; ULONG got = 0;
            while (en->Next(1, &v, &got) == S_OK && got) {
                INetFwRule* r = nullptr;
                if (v.vt == VT_DISPATCH && v.pdispVal && SUCCEEDED(v.pdispVal->QueryInterface(__uuidof(INetFwRule), (void**)&r)) && r) {
                    BSTR app = nullptr; NET_FW_RULE_DIRECTION dir = NET_FW_RULE_DIR_OUT; NET_FW_ACTION act = NET_FW_ACTION_ALLOW; VARIANT_BOOL e = 0; long prof = 0;
                    r->get_ApplicationName(&app); r->get_Direction(&dir); r->get_Action(&act); r->get_Enabled(&e); r->get_Profiles(&prof);
                    if (app && e && dir == NET_FW_RULE_DIR_IN && act == NET_FW_ACTION_BLOCK && (prof & cur) && !_wcsicmp(app, me)) { result = 3; found++; }
                    if (app) SysFreeString(app); r->Release();
                }
                VariantClear(&v);
            }
        }
        if (en) en->Release(); if (u) u->Release(); if (rules) rules->Release(); pol->Release();
    }
    if (result == 3) Log("Online: Windows Firewall has %d Block rule%s for this game on this network: players can join you through P2P only", found, found == 1 ? "" : "s");
    InterlockedExchange(&s_fwState, result); CoUninitialize(); return 0;
}
static bool FirewallBlocks() {
    if (InterlockedCompareExchange(&s_fwState, 1, 0) == 0) { HANDLE h = CreateThread(nullptr, 0, FwCheckThread, nullptr, 0, nullptr); if (h) CloseHandle(h); else s_fwState = 2; }
    return s_fwState == 3;
}

// ------------------------------------------------------------ ibr_net.dll: world list, invite codes, P2P
typedef int (__cdecl* NetStart_t)(const char*); typedef int (__cdecl* NetCmd_t)(const char*); typedef int (__cdecl* NetPoll_t)(char*, int); typedef void (__cdecl* NetStop_t)();
static NetStart_t n_start; static NetCmd_t n_cmd; static NetPoll_t n_poll; static NetStop_t n_stop; static bool s_netTried, s_netUp; static char s_node[96];
static char s_external[64];             // this PC's internet address, as the relays see it (no port)
static bool NetLib() {
    if (s_netUp) return true; if (s_netTried) return false; s_netTried = true;
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\ibr_net.dll", ModDir());
    HMODULE m = LoadLibraryA(p);
    if (!m) { Log("Online: ibr_net.dll not found next to the game: the world list, invite codes and P2P are not available"); return false; }
    n_start = (NetStart_t)GetProcAddress(m, "ibr_net_start"); n_cmd = (NetCmd_t)GetProcAddress(m, "ibr_net_command"); n_poll = (NetPoll_t)GetProcAddress(m, "ibr_net_poll"); n_stop = (NetStop_t)GetProcAddress(m, "ibr_net_stop");
    if (!n_start || !n_cmd || !n_poll) { Log("Online: ibr_net.dll is not the right version"); return false; }
    JOut c; c.Raw("{\"version\":"); c.Str(kProto); c.Raw(",\"upnp\":true}");
    if (n_start(c.Text()) != 0) { Log("Online: the network library did not start"); return false; }
    s_netUp = true; Log("Online: network library started"); EmuLanOnly(); FirewallBlocks(); return true;
}
static void NetCommand(JOut& j) { if (s_netUp && n_cmd) n_cmd(j.Text()); }

// ------------------------------------------------------------ this PC's addresses on the local network
struct LanIf { uint32_t ip, bcast; };
static int LanIfs(LanIf* out, int max) {
    ULONG sz = 16 << 10; IP_ADAPTER_ADDRESSES* a = (IP_ADAPTER_ADDRESSES*)malloc(sz); int n = 0;
    if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, a, &sz) == ERROR_BUFFER_OVERFLOW) { a = (IP_ADAPTER_ADDRESSES*)realloc(a, sz); }
    if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, a, &sz) == NO_ERROR)
        for (IP_ADAPTER_ADDRESSES* x = a; x && n < max; x = x->Next) { if (x->OperStatus != IfOperStatusUp || x->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            for (IP_ADAPTER_UNICAST_ADDRESS* u = x->FirstUnicastAddress; u && n < max; u = u->Next) { sockaddr_in* s = (sockaddr_in*)u->Address.lpSockaddr; if (s->sin_family != AF_INET) continue;
                uint32_t ip = ntohl(s->sin_addr.s_addr), bits = u->OnLinkPrefixLength; if (bits > 32) bits = 24; uint32_t mask = bits ? 0xffffffffu << (32 - bits) : 0;
                out[n].ip = ip; out[n].bcast = (ip & mask) | ~mask; n++; } }
    free(a); return n;
}
static void IpText(uint32_t ip, char* o, size_t cap) { snprintf(o, cap, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255); }

// ------------------------------------------------------------ the host: published information about the game
static char s_code[16];                 // invite code while hosting (letters people type in)
static bool s_open;                     // the host lets players in (listening; on the lists the setting allows)
static void LanOpen();
static char s_upnpAddr[64]; static volatile LONG s_upnpBusy;
static void InfoJson(JOut& j) {        // what other games see about this one
    j.Raw("{\"lobby\":\""); char t[40]; snprintf(t, sizeof t, "%llx", (unsigned long long)s_lob.id); j.Raw(t); j.Raw("\",\"owner\":\"");
    snprintf(t, sizeof t, "%llx", (unsigned long long)s_lob.owner); j.Raw(t); j.Raw("\",\"name\":"); j.Str(MyName());
    j.Raw(",\"players\":"); j.Num(s_lob.n); j.Raw(",\"max\":"); j.Num(s_lob.limit); j.Raw(",\"type\":"); j.Num(s_lob.type); j.Raw(",\"open\":"); j.Raw(s_lob.joinable && s_lob.n < s_lob.limit ? "true" : "false");
    if (s_upnpAddr[0]) { j.Raw(",\"addr\":"); j.Str(s_upnpAddr); }
    j.Raw(",\"data\":{"); for (int i = 0; i < s_lob.data.n; i++) { if (i) j.Raw(","); j.Str(s_lob.data.k[i]); j.Raw(":"); j.Str(s_lob.data.v[i]); } j.Raw("}}");
}
static DWORD s_infoAt; static bool s_infoDirty;
static void Publish() {                 // (lock held) the world list / invite code entry
    if (s_role != 1 || !s_open || cfg.netMode > 1 || !NetLib()) return;
    JOut j; j.Raw("{\"cmd\":\"host\",\"public\":"); j.Raw(s_lob.type == 2 ? "true" : "false"); j.Raw(",\"invite\":"); j.Str(s_code);
    char port[16]; snprintf(port, sizeof port, "%d", s_port); j.Raw(",\"game_port\":"); j.Raw(port); j.Raw(",\"info\":"); InfoJson(j); j.Raw("}");
    NetCommand(j); s_infoAt = GetTickCount(); s_infoDirty = false;
}
static void InfoChanged() { s_infoDirty = true; }

// UPnP (Windows' own NAT traversal API): asks the router to send the game port to this PC.
static const GUID kClsidUPnPNAT = { 0xAE1E00AA, 0x3FD5, 0x403C, { 0x8A, 0x27, 0x2B, 0xBD, 0xC3, 0x0C, 0xD0, 0xE1 } };
static const GUID kIidUPnPNAT = { 0xB171C812, 0xCC76, 0x485A, { 0x94, 0xD8, 0xB6, 0xB3, 0xA2, 0x79, 0x4E, 0x99 } };
struct IStaticPortMapping_ : IDispatch { virtual HRESULT __stdcall get_ExternalIPAddress(BSTR*) = 0; };
struct IStaticPortMappingCollection_ : IDispatch { virtual HRESULT __stdcall get__NewEnum(IUnknown**) = 0; virtual HRESULT __stdcall get_Item(long, BSTR, IStaticPortMapping_**) = 0;
    virtual HRESULT __stdcall get_Count(long*) = 0; virtual HRESULT __stdcall Remove(long, BSTR) = 0; virtual HRESULT __stdcall Add(long, BSTR, long, BSTR, VARIANT_BOOL, BSTR, IStaticPortMapping_**) = 0; };
struct IUPnPNAT_ : IDispatch { virtual HRESULT __stdcall get_StaticPortMappingCollection(IStaticPortMappingCollection_**) = 0; };
static int s_upnpPort;
static DWORD WINAPI UpnpThread(void*) {
    int port = s_port; uint32_t lanIp = 0; LanIf ifs[8]; int n = LanIfs(ifs, 8); for (int i = 0; i < n && !lanIp; i++) lanIp = ifs[i].ip;
    char lan[32]; IpText(lanIp, lan, sizeof lan); wchar_t wlan[32]; MultiByteToWideChar(CP_ACP, 0, lan, -1, wlan, 32);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); bool ok = false; char ext[64] = "";
    IUPnPNAT_* nat = nullptr; IStaticPortMappingCollection_* col = nullptr;
    if (lanIp && SUCCEEDED(CoCreateInstance(kClsidUPnPNAT, nullptr, CLSCTX_ALL, kIidUPnPNAT, (void**)&nat)) && nat) {
        for (int tries = 0; tries < 3 && !col; tries++) { if (FAILED(nat->get_StaticPortMappingCollection(&col)) || !col) { col = nullptr; Sleep(1500); } }   // empty until the router answered
        if (col) { BSTR tcp = SysAllocString(L"TCP"), ip = SysAllocString(wlan), desc = SysAllocString(L"Iron Brigade Reborn"); IStaticPortMapping_* m = nullptr;
            col->Remove(port, tcp);
            if (SUCCEEDED(col->Add(port, tcp, port, ip, VARIANT_TRUE, desc, &m)) && m) { BSTR e = nullptr; if (SUCCEEDED(m->get_ExternalIPAddress(&e)) && e) { WideCharToMultiByte(CP_ACP, 0, e, -1, ext, sizeof ext, nullptr, nullptr); SysFreeString(e); } m->Release(); ok = ext[0] != 0; }
            SysFreeString(tcp); SysFreeString(ip); SysFreeString(desc); col->Release(); }
        nat->Release(); }
    CoUninitialize();
    { Guard g; if (ok && s_role == 1) { snprintf(s_upnpAddr, sizeof s_upnpAddr, "%s:%d", ext, port); s_upnpPort = port; InfoChanged(); Log("Online: the router forwards port %d (UPnP): players connect straight to %s", port, s_upnpAddr); }
        else if (!ok) Log("Online: the router did not open port %d (UPnP off or not supported): players connect through P2P", port); }
    InterlockedExchange(&s_upnpBusy, 0); return 0;
}
static void UpnpRemove() {
    if (!s_upnpPort) return; int port = s_upnpPort; s_upnpPort = 0; s_upnpAddr[0] = 0;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); IUPnPNAT_* nat = nullptr; IStaticPortMappingCollection_* col = nullptr;
    if (SUCCEEDED(CoCreateInstance(kClsidUPnPNAT, nullptr, CLSCTX_ALL, kIidUPnPNAT, (void**)&nat)) && nat) { if (SUCCEEDED(nat->get_StaticPortMappingCollection(&col)) && col) { BSTR tcp = SysAllocString(L"TCP"); col->Remove(port, tcp); SysFreeString(tcp); col->Release(); } nat->Release(); }
    CoUninitialize();
}

static DWORD WINAPI UpnpRemoveThread(void*) { UpnpRemove(); return 0; }

// ------------------------------------------------------------ the host: listening
static bool Listen() {
    if (s_listen != INVALID_SOCKET) return true;
    for (int k = 0; k < 10; k++) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); if (s == INVALID_SOCKET) return false;
        sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons((u_short)(cfg.netPort + k)); a.sin_addr.s_addr = INADDR_ANY;
        BOOL ex = TRUE; setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&ex, sizeof ex);
        if (bind(s, (sockaddr*)&a, sizeof a) == 0 && listen(s, 8) == 0) { u_long nb = 1; ioctlsocket(s, FIONBIO, &nb); s_listen = s; s_port = cfg.netPort + k; return true; }
        closesocket(s);
    }
    Log("Online: no port from %d to %d could be used", cfg.netPort, cfg.netPort + 9); return false;
}
static void OpenGame() {                // (lock held) the host lets players in
    if (s_role != 1 || s_open) return;
    if (!Listen()) { Status("Could not open a port for other players"); return; }
    s_open = true; LanOpen();
    if (!s_code[0]) { static const char al[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"; for (int i = 0; i < 8; i++) s_code[i] = al[Rnd32() % 32]; s_code[8] = 0; }
    if (cfg.netMode == 0 && !s_upnpBusy) { InterlockedExchange(&s_upnpBusy, 1); HANDLE h = CreateThread(nullptr, 0, UpnpThread, nullptr, 0, nullptr); if (h) CloseHandle(h); else s_upnpBusy = 0; }
    Publish();
    Log("Online: hosting on port %d (%s)%s", s_port, kModes[cfg.netMode], s_lob.type == 2 ? ", public" : ", invite only");
}
static void CloseGame() {               // (lock held) stop hosting: everyone out, off the lists, port closed
    for (auto& c : s_cl) if (c.s != INVALID_SOCKET) { W w; Queue(c, M_Bye, w); send(c.s, (const char*)c.out, (int)c.outN, 0); Close(c); }
    if (s_listen != INVALID_SOCKET) { closesocket(s_listen); s_listen = INVALID_SOCKET; }
    if (s_open && s_netUp) { JOut j; j.Raw("{\"cmd\":\"unhost\"}"); NetCommand(j); }
    s_open = false; s_code[0] = 0;
    if (s_upnpPort) { HANDLE h = CreateThread(nullptr, 0, UpnpRemoveThread, nullptr, 0, nullptr); if (h) CloseHandle(h); }
}

// ------------------------------------------------------------ the host: what clients send
static void Broadcast(uint8_t type, const W& w, SteamId skip = 0) { for (auto& c : s_cl) if (c.s != INVALID_SOCKET && c.hello && c.who != skip) Queue(c, type, w); }
static void SendWelcome(Conn& c) {
    W w; w.U64(s_lob.id); w.U64(s_lob.owner); w.U32(s_lob.type); w.U32(s_lob.limit); w.U8(s_lob.joinable); w.U8((uint8_t)s_lob.n);
    for (int i = 0; i < s_lob.n; i++) { w.U64(s_lob.m[i].id); w.S(s_lob.m[i].name); w.KV(s_lob.m[i].md); }
    w.KV(s_lob.data); Queue(c, M_Welcome, w);
}
static void SendInfo(Conn& c) { JOut j; InfoJson(j); W w; w.S(j.Text()); Queue(c, M_Info, w); }
static void HostDrop(Conn& c, uint32_t state) {
    SteamId who = c.who; bool was = c.hello; Close(c);
    if (!was || !who) return; int i = MemberIx(who); if (i < 0) return;
    s_lob.m[i].md.Clear(); for (int k = i; k + 1 < s_lob.n; k++) { s_lob.m[k].id = s_lob.m[k + 1].id; memcpy(s_lob.m[k].name, s_lob.m[k + 1].name, 64); s_lob.m[k].md.Copy(s_lob.m[k + 1].md); }
    s_lob.n--; s_lob.m[s_lob.n].md.Clear();
    W w; w.U64(who); w.U32(state); Broadcast(M_Left, w);
    PostChat(who, state); P2PFail_t f = {}; f.remote = who; f.err = 4; Post(CB_P2PFail, &f, sizeof f);
    for (int k = 0; k < s_nAsked; k++) if (s_asked[k] == who) s_asked[k] = s_asked[--s_nAsked];
    InfoChanged(); Log("Online: %s left the game", c.name[0] ? c.name : "a player");
}
static void HostFrame(Conn& c, uint8_t type, R& r) {
    if (type == M_Hello) {
        char magic[8] = ""; r.S(magic, sizeof magic); char proto[32]; r.S(proto, sizeof proto); SteamId id = r.U64(); r.S(c.name, sizeof c.name); c.purpose = r.U8();
        if (r.bad || strcmp(magic, "IBR") || strcmp(proto, kProto)) { W w; w.U32(kEnterError); w.S("This game runs a different version of Iron Brigade Reborn"); Queue(c, M_Refuse, w); return; }
        if (c.purpose == 1) { SendInfo(c); return; }
        if (s_role != 1) { W w; w.U32(kEnterGone); w.S("That game has ended"); Queue(c, M_Refuse, w); return; }
        if (!s_lob.joinable) { W w; w.U32(kEnterNotAllowed); w.S("That game is not taking players right now"); Queue(c, M_Refuse, w); return; }
        if (MemberIx(id) >= 0 || id == MyId()) { W w; w.U32(kEnterError); w.S("That player is already in the game"); Queue(c, M_Refuse, w); return; }
        if (s_lob.n >= s_lob.limit || s_lob.n >= kMaxM) { W w; w.U32(kEnterFull); w.S("That game is full"); Queue(c, M_Refuse, w); return; }
        c.who = id; c.hello = true; Member& m = s_lob.m[s_lob.n++]; m.id = id; strncpy(m.name, c.name[0] ? c.name : "Player", 63); m.name[63] = 0; m.md.Clear();
        SendWelcome(c);
        W w; w.U64(id); w.S(m.name); Broadcast(M_Joined, w, id);
        PostChat(id, kChatEntered); InfoChanged(); Log("Online: %s joined", m.name);
        return;
    }
    if (!c.hello) return;
    if (type == M_Packet) {
        SteamId from = r.U64(), to = r.U64(); int ch = (int)r.U32(); if (r.bad) return; (void)from;
        if (to == MyId()) Deliver(c.who, ch, r.p, (uint32_t)r.n);
        else for (auto& o : s_cl) if (o.s != INVALID_SOCKET && o.hello && o.who == to) { W w; w.U64(c.who); w.U64(to); w.U32(ch); w.Raw(r.p, r.n); Queue(o, M_Packet, w); }
    } else if (type == M_MData) {
        SteamId who = r.U64(); char* k = r.SDup(); char* v = r.SDup(); (void)who;
        int i = MemberIx(c.who); if (i >= 0 && !r.bad && s_lob.m[i].md.Set(k, v)) { W w; w.U64(c.who); w.S(k); w.S(v); Broadcast(M_MData, w, c.who); PostData(s_lob.id, c.who); }
        free(k); free(v);
    } else if (type == M_Bye) HostDrop(c, kChatLeft);
}

// ------------------------------------------------------------ a joining player: what the host sends
static SteamId s_joining; static SteamId s_joinCall; static DWORD s_joinAt; static int s_joinStep;
struct Target { char addr[64]; int tunnel; };    // where to try: an address, or a P2P tunnel (resolved to a local port)
static Target s_tgt[8]; static int s_nTgt, s_tgtAt; static char s_tunnelId[24]; static int s_tunnelPort;
static void JoinFailed(uint32_t response, const char* why) {
    if (s_joinCall) { LobbyEnter_t r = {}; r.lobby = s_joining; r.response = response; NetResult(s_joinCall, &r, sizeof r); }
    if (why) Status("%s", why);
    s_joinCall = 0; s_joining = 0; Close(s_up); s_nTgt = 0;
}
static void ClientLost(const char* why) {      // the host went away
    if (s_role != 2) { Close(s_up); return; }
    SteamId host = s_lob.owner; Close(s_up);
    // only this player is left: it keeps the lobby, as Steam would hand it to someone who stayed
    for (int i = 0; i < s_lob.n; ) if (s_lob.m[i].id != MyId()) { SteamId gone = s_lob.m[i].id; PostChat(gone, kChatDisconnected); P2PFail_t f = {}; f.remote = gone; f.err = 4; Post(CB_P2PFail, &f, sizeof f);
        s_lob.m[i].md.Clear(); for (int k = i; k + 1 < s_lob.n; k++) { s_lob.m[k].id = s_lob.m[k + 1].id; memcpy(s_lob.m[k].name, s_lob.m[k + 1].name, 64); s_lob.m[k].md.Copy(s_lob.m[k + 1].md); } s_lob.n--; s_lob.m[s_lob.n].md.Clear(); }
      else i++;
    (void)host; s_lob.owner = MyId(); s_role = 0; Status("%s", why);
}
static void ClientFrame(uint8_t type, R& r) {
    if (type == M_Welcome) {
        ClearLobby(); s_lob.id = r.U64(); s_lob.owner = r.U64(); s_lob.type = (int)r.U32(); s_lob.limit = (int)r.U32(); s_lob.joinable = r.U8() != 0; int n = r.U8();
        for (int i = 0; i < n && i < kMaxM; i++) { s_lob.m[i].id = r.U64(); r.S(s_lob.m[i].name, 64); r.KV(s_lob.m[i].md); } s_lob.n = n < kMaxM ? n : kMaxM;
        r.KV(s_lob.data);
        s_joinLoad = true; s_sawLoad = false;
        if (MemberIx(MyId()) < 0 && s_lob.n < kMaxM) { Member& m = s_lob.m[s_lob.n++]; m.id = MyId(); strncpy(m.name, MyName(), 63); m.md.Clear(); }
        s_role = 2; s_up.hello = true; DropPackets();
        LobbyEnter_t e = {}; e.lobby = s_lob.id; e.response = kEnterOk; if (s_joinCall) NetResult(s_joinCall, &e, sizeof e); else Post(CB_LobbyEnter, &e, sizeof e);
        s_joinCall = 0; s_joining = 0; s_nTgt = 0; Status("Joined %s's game", NameOf(s_lob.owner) ? NameOf(s_lob.owner) : "the host");
        { int host = atoi(s_lob.data.Get("ibr_rate")); if (host) Log("Online: the host's game updates %d times a second; this player draws up to %d", host, g_ownRate); else Log("Online: the host has an Iron Brigade Reborn from before 3.5.3"); }
    } else if (type == M_Refuse) {
        uint32_t why = r.U32(); char text[160]; r.S(text, sizeof text); JoinFailed(why ? why : kEnterError, text);
    } else if (type == M_Info) {
        char* j = r.SDup(); JVal v;
        if (JsonParse(j, v)) {
            SteamId id = strtoull(v.S("lobby"), nullptr, 16);
            if (id) { Found* f = FoundAdd(id); f->owner = strtoull(v.S("owner"), nullptr, 16); strncpy(f->host, v.S("name", "?"), 63); f->members = (int)v.N("players"); f->limit = (int)v.N("max", 4);
                f->type = (int)v.N("type"); f->joinable = v.B("open", true); f->seen = GetTickCount(); f->where = kWhereAddr;
                if (const JVal* d = v.Get("data")) for (int i = 0; i < d->n; i++) if (d->kids[i].type == JVal::Str) f->data.Set(d->kids[i].key, d->kids[i].str);
                if (s_tgtAt < s_nTgt) { f->nDirect = 1; strncpy(f->direct[0], s_tgt[s_tgtAt].addr, 63); }
                JoinRequested_t q = { id, f->owner }; Post(CB_JoinRequested, &q, sizeof q); Status("Joining %s's game", f->host); }
        }
        v.Free(); free(j); Close(s_up); s_nTgt = 0;
    } else if (s_role != 2) return;
    else if (type == M_Joined) { SteamId id = r.U64(); char name[64]; r.S(name, 64); if (MemberIx(id) < 0 && s_lob.n < kMaxM) { Member& m = s_lob.m[s_lob.n++]; m.id = id; strncpy(m.name, name, 63); m.md.Clear(); } PostChat(id, kChatEntered); }
    else if (type == M_Left) { SteamId id = r.U64(); uint32_t st = r.U32(); int i = MemberIx(id); if (i >= 0) { s_lob.m[i].md.Clear(); for (int k = i; k + 1 < s_lob.n; k++) { s_lob.m[k].id = s_lob.m[k + 1].id; memcpy(s_lob.m[k].name, s_lob.m[k + 1].name, 64); s_lob.m[k].md.Copy(s_lob.m[k + 1].md); } s_lob.n--; s_lob.m[s_lob.n].md.Clear(); }
        PostChat(id, st); P2PFail_t f = {}; f.remote = id; f.err = 4; Post(CB_P2PFail, &f, sizeof f); }
    else if (type == M_Data) { char* k = r.SDup(); char* v = r.SDup(); uint8_t del = r.U8(); if (!r.bad) { if (del) s_lob.data.Del(k); else s_lob.data.Set(k, v); PostData(s_lob.id, s_lob.id); } free(k); free(v); }
    else if (type == M_MData) { SteamId who = r.U64(); char* k = r.SDup(); char* v = r.SDup(); int i = MemberIx(who); if (i >= 0 && !r.bad) { s_lob.m[i].md.Set(k, v); PostData(s_lob.id, who); } free(k); free(v); }
    else if (type == M_Config) { s_lob.type = (int)r.U32(); s_lob.limit = (int)r.U32(); s_lob.joinable = r.U8() != 0; SteamId o = r.U64(); if (!r.bad && o) s_lob.owner = o; PostData(s_lob.id, s_lob.id); }
    else if (type == M_Packet) { SteamId from = r.U64(), to = r.U64(); int ch = (int)r.U32(); (void)to; if (!r.bad) Deliver(from, ch, r.p, (uint32_t)r.n); }
    else if (type == M_Bye) ClientLost("The host ended the game");
}

// ------------------------------------------------------------ connecting to a host (direct, or through a P2P tunnel)
static bool ParseAddr(const char* text, int defPort, sockaddr_in* out) {
    char host[128]; strncpy(host, text, 127); host[127] = 0; int port = defPort;
    char* c = strrchr(host, ':'); if (c) { port = atoi(c + 1); *c = 0; }
    for (char* p = host; *p; p++) if (*p == ' ') *p = 0;
    addrinfo hints = {}, *res = nullptr; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, nullptr, &hints, &res) != 0 || !res) return false;
    *out = *(sockaddr_in*)res->ai_addr; out->sin_port = htons((u_short)port); freeaddrinfo(res); return port > 0 && port < 65536;
}
static void TryNext();
static void StartConnect(const sockaddr_in& a, bool tunnel) {
    Close(s_up); SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); if (s == INVALID_SOCKET) { TryNext(); return; }
    u_long nb = 1; ioctlsocket(s, FIONBIO, &nb); BOOL nd = TRUE; setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nd, sizeof nd);
    connect(s, (const sockaddr*)&a, sizeof a); s_up.s = s; s_up.connecting = true; s_up.last = GetTickCount(); s_up.tunnel = tunnel;
}
static void TryNext() {                  // the next way to reach the host
    while (++s_tgtAt < s_nTgt) {
        Target& t = s_tgt[s_tgtAt];
        if (t.tunnel) {
            if (!NetLib()) continue;
            Found* f = FoundOf(s_joining); if (!f || !f->peer[0]) continue;
            snprintf(s_tunnelId, sizeof s_tunnelId, "t%u", Rnd32() % 100000); s_tunnelPort = 0;
            JOut j; j.Raw("{\"cmd\":\"join\",\"id\":"); j.Str(s_tunnelId); j.Raw(",\"peer\":"); j.Str(f->peer); j.Raw(",\"addrs\":"); j.Raw(f->addrs && *f->addrs ? f->addrs : "[]"); j.Raw(",\"target\":0}");
            NetCommand(j); s_up.last = GetTickCount(); Status("Connecting through P2P..."); return;   // continues when the tunnel's local port is ready
        }
        sockaddr_in a; if (!ParseAddr(t.addr, cfg.netPort, &a)) continue;
        StartConnect(a, false); Status("Connecting to %s...", t.addr); return;
    }
    if (s_nTgt) JoinFailed(kEnterError, "Could not reach that game. Check the address, or ask the host to use P2P.");
}
static void SendHello(int purpose) { W w; w.S("IBR"); w.S(kProto); w.U64(MyId()); w.S(MyName()); w.U8((uint8_t)purpose); Queue(s_up, M_Hello, w); s_up.purpose = purpose; }
static void BeginJoin(SteamId lobby, int purpose) {      // (lock held) purpose 0 join, 1 just ask what game is there
    Found* f = FoundOf(lobby); s_nTgt = 0; s_tgtAt = -1; s_joining = lobby;
    if (f) {
        for (int i = 0; i < f->nDirect && s_nTgt < 7; i++) { strncpy(s_tgt[s_nTgt].addr, f->direct[i], 63); s_tgt[s_nTgt].tunnel = 0; s_nTgt++; }
        if (f->peer[0] && cfg.netMode <= 1) { s_tgt[s_nTgt].addr[0] = 0; s_tgt[s_nTgt].tunnel = 1; s_nTgt++; }
    }
    s_up.purpose = purpose; s_joinStep = purpose;
    if (!s_nTgt) { JoinFailed(kEnterGone, "That game can't be reached any more"); return; }
    TryNext();
}

// ------------------------------------------------------------ games on this network (UDP broadcast)
static void LanOpen() {
    if (s_lanAsk == INVALID_SOCKET) { SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (s != INVALID_SOCKET) { BOOL b = TRUE; setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char*)&b, sizeof b);
        sockaddr_in a = {}; a.sin_family = AF_INET; bind(s, (sockaddr*)&a, sizeof a); u_long nb = 1; ioctlsocket(s, FIONBIO, &nb); s_lanAsk = s; } }
    if (s_lan == INVALID_SOCKET) { SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (s != INVALID_SOCKET) { BOOL b = TRUE; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&b, sizeof b); setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char*)&b, sizeof b);
        sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(kLanPort); if (bind(s, (sockaddr*)&a, sizeof a) != 0) { closesocket(s); s = INVALID_SOCKET; } else { u_long nb = 1; ioctlsocket(s, FIONBIO, &nb); s_lan = s; } } }
}
static uint32_t s_lanNonce;
static void LanAsk() {
    LanOpen(); if (s_lanAsk == INVALID_SOCKET) return; s_lanNonce = Rnd32();
    char q[16]; memcpy(q, "IBRQ", 4); memcpy(q + 4, &s_lanNonce, 4); int k = (int)strlen(kProto); memcpy(q + 8, &k, 1);
    sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(kLanPort); a.sin_addr.s_addr = INADDR_BROADCAST; sendto(s_lanAsk, q, 8, 0, (sockaddr*)&a, sizeof a);
    LanIf ifs[8]; int n = LanIfs(ifs, 8); for (int i = 0; i < n; i++) { a.sin_addr.s_addr = htonl(ifs[i].bcast); sendto(s_lanAsk, q, 8, 0, (sockaddr*)&a, sizeof a); }
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); sendto(s_lanAsk, q, 8, 0, (sockaddr*)&a, sizeof a);     // copies on this PC
}
static void LanPoll() {
    char b[8192]; sockaddr_in from; int fl;
    if (s_lan != INVALID_SOCKET) for (;;) { fl = sizeof from; int n = recvfrom(s_lan, b, sizeof b, 0, (sockaddr*)&from, &fl); if (n <= 0) break;
#ifdef DIAG
        if (n >= 8 && !memcmp(b, "IBRQ", 4)) { char ip[32]; IpText(ntohl(from.sin_addr.s_addr), ip, sizeof ip); Log("test online: LAN query from %s:%u (role %d open %d type %d)", ip, ntohs(from.sin_port), s_role, s_open, s_lob.type); }
#endif
        if (n >= 8 && !memcmp(b, "IBRQ", 4) && s_role == 1 && s_open && s_lob.type == 2) {   // a public game answers
            JOut j; InfoJson(j); char hdr[16]; memcpy(hdr, "IBRA", 4); memcpy(hdr + 4, b + 4, 4); uint16_t port = (uint16_t)s_port; memcpy(hdr + 8, &port, 2);
            W w; w.Raw(hdr, 10); w.S(kProto); w.S(j.Text()); if (w.n < sizeof b) sendto(s_lan, (const char*)w.b, (int)w.n, 0, (sockaddr*)&from, sizeof from); } }
    if (s_lanAsk != INVALID_SOCKET) for (;;) { fl = sizeof from; int n = recvfrom(s_lanAsk, b, sizeof b, 0, (sockaddr*)&from, &fl); if (n <= 0) break;
        if (n < 12 || memcmp(b, "IBRA", 4) || memcmp(b + 4, &s_lanNonce, 4)) continue;
#ifdef DIAG
        { char ip[32]; IpText(ntohl(from.sin_addr.s_addr), ip, sizeof ip); Log("test online: LAN answer from %s", ip); }
#endif
        uint16_t port; memcpy(&port, b + 8, 2); R r{ (const uint8_t*)b + 10, (size_t)n - 10 }; char proto[32]; r.S(proto, sizeof proto); char* js = r.SDup();
        JVal v; if (!r.bad && !strcmp(proto, kProto) && JsonParse(js, v)) { SteamId id = strtoull(v.S("lobby"), nullptr, 16);
            if (id && id != s_lob.id) { Found* f = FoundAdd(id); f->owner = strtoull(v.S("owner"), nullptr, 16); strncpy(f->host, v.S("name", "?"), 63); f->members = (int)v.N("players"); f->limit = (int)v.N("max", 4);
                f->type = (int)v.N("type"); f->joinable = v.B("open", true); f->seen = GetTickCount(); f->where = kWhereLan;
                if (const JVal* d = v.Get("data")) { f->data.Clear(); for (int i = 0; i < d->n; i++) if (d->kids[i].type == JVal::Str) f->data.Set(d->kids[i].key, d->kids[i].str); }
                char ip[32], a[64]; IpText(ntohl(from.sin_addr.s_addr), ip, sizeof ip); snprintf(a, sizeof a, "%s:%u", ip, port);   // every address it answered from, newest first
                int k = -1; for (int i = 0; i < f->nDirect; i++) if (!strcmp(f->direct[i], a)) k = i;
                if (k < 0) { if (f->nDirect == 4) f->nDirect = 3; memmove(f->direct[1], f->direct[0], 64 * f->nDirect); strcpy(f->direct[0], a); f->nDirect++; } } }
        v.Free(); free(js); }
}

// ------------------------------------------------------------ the world list, invite codes and tunnels: ibr_net's events
static bool s_searching; static DWORD s_searchAt; static char s_searchId[16]; static char s_inviteId[16];
static void FoundFromNet(const JVal& v, int where) {
    const JVal* info = v.Get("info"); if (!info) return; SteamId id = strtoull(info->S("lobby"), nullptr, 16); if (!id || id == s_lob.id) return;
    Found* f = FoundAdd(id); f->owner = strtoull(info->S("owner"), nullptr, 16); strncpy(f->host, info->S("name", "?"), 63); f->members = (int)info->N("players"); f->limit = (int)info->N("max", 4);
    f->type = (int)info->N("type"); f->joinable = info->B("open", true); f->seen = GetTickCount(); f->where = where;
    if (const JVal* d = info->Get("data")) { f->data.Clear(); for (int i = 0; i < d->n; i++) if (d->kids[i].type == JVal::Str) f->data.Set(d->kids[i].key, d->kids[i].str); }
    f->nDirect = 0; if (info->S("addr")[0] && cfg.netMode == 0) { strncpy(f->direct[0], info->S("addr"), 63); f->nDirect = 1; f->where = kWhereNet; }
    strncpy(f->peer, v.S("peer"), 95);
    JOut a; a.Raw("["); if (const JVal* ar = v.Get("addrs")) for (int i = 0; i < ar->n; i++) if (ar->kids[i].type == JVal::Str) { if (i) a.Raw(","); a.Str(ar->kids[i].str); } a.Raw("]");
    free(f->addrs); f->addrs = Dup(a.Text());
}
static void NetEvents() {
    if (!s_netUp || !n_poll) return; char buf[16384];
    for (int k = 0; k < 64; k++) {
        int n = n_poll(buf, sizeof buf - 1); if (n <= 0) break; buf[n] = 0; JVal v; if (!JsonParse(buf, v)) continue;
        const char* ev = v.S("ev");
#ifdef DIAG
        if (strcmp(ev, "match") && strcmp(ev, "log")) Log("ibr_net event: %.300s", buf);
#endif
        if (!strcmp(ev, "started")) { strncpy(s_node, v.S("peer"), 95); }
        else if (!strcmp(ev, "external")) { strncpy(s_external, v.S("addr"), 63); char* c = strrchr(s_external, ':'); if (c) *c = 0; }
        else if (!strcmp(ev, "match")) FoundFromNet(v, kWhereP2P);
        else if (!strcmp(ev, "search_done")) { if (!strcmp(v.S("search"), s_searchId)) s_searching = false; }
        else if (!strcmp(ev, "invite_found") && !strcmp(v.S("search"), s_inviteId)) {
            FoundFromNet(v, kWhereP2P); s_inviteId[0] = 0;
            if (const JVal* info = v.Get("info")) { SteamId id = strtoull(info->S("lobby"), nullptr, 16); if (Found* f = FoundOf(id)) { JoinRequested_t q = { id, f->owner }; Post(CB_JoinRequested, &q, sizeof q); Status("Joining %s's game", f->host); } }
        }
        else if (!strcmp(ev, "invite_done") && !strcmp(v.S("search"), s_inviteId)) { s_inviteId[0] = 0; Status("No game has that invite code (the host may have left)"); }
        else if (!strcmp(ev, "tunnel") && !strcmp(v.S("id"), s_tunnelId)) {
            s_tunnelPort = (int)v.N("port"); sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons((u_short)s_tunnelPort); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            StartConnect(a, true); Status(v.B("direct") ? "Connected through P2P (direct)" : "Connected through P2P (relay)");
        }
        else if (!strcmp(ev, "error") && !strcmp(v.S("id"), s_tunnelId) && s_tunnelId[0]) { Log("Online: P2P connection failed: %s", v.S("msg")); s_tunnelId[0] = 0; TryNext(); }
        else if (!strcmp(ev, "log")) Log("ibr_net: %s", v.S("msg"));
        v.Free();
    }
}

// ------------------------------------------------------------ the network thread
static void Pump(Conn& c, bool host) {      // read and write one connection (lock held)
    if (c.s == INVALID_SOCKET) return;
    if (c.connecting) return;
    for (;;) {
        if (c.inN + 65536 > c.inCap) { c.inCap = c.inN + 65536 * 2; c.in = (uint8_t*)realloc(c.in, c.inCap); }
        int n = recv(c.s, (char*)c.in + c.inN, (int)(c.inCap - c.inN), 0);
        if (n == 0 || (n < 0 && WSAGetLastError() != WSAEWOULDBLOCK)) { if (host) HostDrop(c, kChatDisconnected); else if (s_role == 2) ClientLost("Lost the connection to the host"); else { Close(c); TryNext(); } return; }
        if (n < 0) break; c.inN += n; c.last = GetTickCount();
    }
    size_t at = 0;
    while (c.inN - at >= 5) { uint32_t len; memcpy(&len, c.in + at, 4); if (len < 1 || len > kMaxPkt + 64) { if (host) HostDrop(c, kChatDisconnected); else ClientLost("The host sent something unreadable"); return; }
        if (c.inN - at < 4 + len) break; uint8_t type = c.in[at + 4]; R r{ c.in + at + 5, len - 1 };
        if (type != M_Ping) { if (host) HostFrame(c, type, r); else ClientFrame(type, r); }
        if (c.s == INVALID_SOCKET) return; at += 4 + len; }
    if (at) { memmove(c.in, c.in + at, c.inN - at); c.inN -= at; }
    if (c.outN) { int n = send(c.s, (const char*)c.out, (int)c.outN, 0); if (n > 0) { memmove(c.out, c.out + n, c.outN - n); c.outN -= n; } else if (WSAGetLastError() != WSAEWOULDBLOCK) { if (host) HostDrop(c, kChatDisconnected); else ClientLost("Lost the connection to the host"); return; } }
    DWORD now = GetTickCount();
    if (now - c.pinged > 2000) { c.pinged = now; W w; Queue(c, M_Ping, w); }
    if (now - c.last > 20000) { if (host) HostDrop(c, kChatDisconnected); else ClientLost("The host stopped answering"); }
}
static DWORD WINAPI NetThread(void*) {
    while (s_run) {
        fd_set rd, wr; FD_ZERO(&rd); FD_ZERO(&wr); int cnt = 0;
        { Guard g;
          if (s_listen != INVALID_SOCKET) { FD_SET(s_listen, &rd); cnt++; }
          for (auto& c : s_cl) if (c.s != INVALID_SOCKET) { FD_SET(c.s, &rd); if (c.outN) FD_SET(c.s, &wr); cnt++; }
          if (s_up.s != INVALID_SOCKET) { if (s_up.connecting) FD_SET(s_up.s, &wr); else { FD_SET(s_up.s, &rd); if (s_up.outN) FD_SET(s_up.s, &wr); } cnt++; }
          if (s_lan != INVALID_SOCKET) { FD_SET(s_lan, &rd); cnt++; } if (s_lanAsk != INVALID_SOCKET) { FD_SET(s_lanAsk, &rd); cnt++; } }
        timeval tv = { 0, 8000 };
        if (cnt) select(0, &rd, &wr, nullptr, &tv); else Sleep(8);
        Guard g;
        if (s_listen != INVALID_SOCKET) for (;;) { SOCKET a = accept(s_listen, nullptr, nullptr); if (a == INVALID_SOCKET) break;
            u_long nb = 1; ioctlsocket(a, FIONBIO, &nb); BOOL nd = TRUE; setsockopt(a, IPPROTO_TCP, TCP_NODELAY, (const char*)&nd, sizeof nd);
            bool placed = false; for (auto& c : s_cl) if (c.s == INVALID_SOCKET) { c = Conn(); c.s = a; c.last = GetTickCount(); placed = true; break; }
            if (!placed) closesocket(a); }
        for (auto& c : s_cl) Pump(c, true);
        if (s_up.s != INVALID_SOCKET && s_up.connecting) {
            fd_set w1, e1; FD_ZERO(&w1); FD_ZERO(&e1); FD_SET(s_up.s, &w1); FD_SET(s_up.s, &e1); timeval z = { 0, 0 };
            if (select(0, nullptr, &w1, &e1, &z) > 0) { if (FD_ISSET(s_up.s, &e1)) { Close(s_up); TryNext(); } else { s_up.connecting = false; s_up.last = GetTickCount(); SendHello(s_joinStep); } }
            else if (GetTickCount() - s_up.last > (s_up.tunnel ? 12000u : 4000u)) { Close(s_up); TryNext(); }
        } else if (s_up.s == INVALID_SOCKET && s_tgtAt >= 0 && s_tgtAt < s_nTgt && s_tgt[s_tgtAt].tunnel && s_tunnelId[0] && GetTickCount() - s_up.last > 30000) { s_tunnelId[0] = 0; TryNext(); }
        Pump(s_up, false);
        LanPoll(); NetEvents();
        if (s_role == 1 && s_open && s_infoDirty && GetTickCount() - s_infoAt > 3000) Publish();
    }
    return 0;
}

// ------------------------------------------------------------ ISteamMatchmaking, answered here
static void TC MM_Nop0(Proxy*) {}
static int TC MM_FavCount(Proxy*) { return 0; }
static bool TC MM_FavGet(Proxy*, int, void*, void*, void*, void*, void*, void*) { return false; }
static int TC MM_FavAdd(Proxy*, int, int, int, int, int, int) { return 0; }
static bool TC MM_FavRemove(Proxy*, int, int, int, int, int) { return false; }
struct Filter { char key[64], val[256]; int cmp, num; bool isNum; };
static Filter s_filt[16]; static int s_nFilt, s_slots, s_maxResults = 50; static SteamId s_list[kMaxFound]; static int s_nList; static SteamId s_listCall; static DWORD s_listAt;
static bool Passes(const Found& f) {
    if (!f.joinable || (f.limit && f.members >= f.limit)) return false;
    if (s_slots > 0 && f.limit - f.members < s_slots) return false;
    for (int i = 0; i < s_nFilt; i++) { const Filter& q = s_filt[i]; const char* v = f.data.Get(q.key);
        if (q.isNum) { int a = atoi(v), b = q.num; bool ok = q.cmp == -2 ? a <= b : q.cmp == -1 ? a < b : q.cmp == 0 ? a == b : q.cmp == 1 ? a > b : q.cmp == 2 ? a >= b : a != b; if (!ok) return false; }
        else { int c = strcmp(v, q.val); bool ok = q.cmp == 0 ? c == 0 : q.cmp == 3 ? c != 0 : q.cmp == -1 ? c < 0 : q.cmp == -2 ? c <= 0 : q.cmp == 1 ? c > 0 : q.cmp == 2 ? c >= 0 : true; if (!ok) return false; } }
    return true;
}
static void StartSearch() {              // (lock held) this network now; the world list if the setting allows
    DWORD now = GetTickCount(); for (int i = 0; i < s_nFound; ) if (now - s_found[i].seen > 120000 && s_found[i].where != kWhereAddr) { s_found[i].data.Clear(); free(s_found[i].addrs); s_found[i] = s_found[--s_nFound]; } else i++;
    LanAsk();
    if (cfg.netMode <= 1 && NetLib()) { snprintf(s_searchId, sizeof s_searchId, "s%u", Rnd32() % 100000); JOut j; j.Raw("{\"cmd\":\"search\",\"id\":"); j.Str(s_searchId); j.Raw("}"); NetCommand(j); s_searching = true; }
    s_searchAt = now;
}
static SteamId TC MM_RequestList(Proxy*) {
    Guard g; SteamId h = NetNewCall(); s_listCall = h; s_listAt = GetTickCount(); StartSearch(); return h;
}
static void FinishList() {               // (lock held) the result, a few seconds after the request
    s_nList = 0; for (int i = 0; i < s_nFound && s_nList < s_maxResults && s_nList < kMaxFound; i++) if (Passes(s_found[i])) s_list[s_nList++] = s_found[i].id;
    LobbyMatchList_t r = { (uint32_t)s_nList }; NetResult(s_listCall, &r, sizeof r); s_listCall = 0; s_nFilt = 0; s_slots = 0; s_maxResults = 50;
}
static void TC MM_StrFilter(Proxy*, const char* k, const char* v, int cmp) { Guard g; if (s_nFilt < 16 && k && v) { Filter& f = s_filt[s_nFilt++]; strncpy(f.key, k, 63); strncpy(f.val, v, 255); f.cmp = cmp; f.isNum = false; } }
static void TC MM_NumFilter(Proxy*, const char* k, int v, int cmp) { Guard g; if (s_nFilt < 16 && k) { Filter& f = s_filt[s_nFilt++]; strncpy(f.key, k, 63); f.num = v; f.cmp = cmp; f.isNum = true; } }
static void TC MM_NearFilter(Proxy*, const char*, int) {}
static void TC MM_SlotsFilter(Proxy*, int n) { s_slots = n; }
static void TC MM_DistFilter(Proxy*, int) {}
static void TC MM_CountFilter(Proxy*, int n) { if (n > 0) s_maxResults = n; }
static void TC MM_CompatFilter(Proxy*, uint32_t, uint32_t) {}
static SteamId* TC MM_ByIndex(Proxy*, SteamId* ret, int i) { Guard g; *ret = i >= 0 && i < s_nList ? s_list[i] : 0; return ret; }
static SteamId TC MM_Create(Proxy*, int type, int max) {
    Guard g; SteamId h = NetNewCall(); LobbyCreated_t r = {}; s_joinLoad = false;
    if (s_role == 1) CloseGame(); else if (s_role == 2) { W w; Queue(s_up, M_Bye, w); if (s_up.s != INVALID_SOCKET) send(s_up.s, (const char*)s_up.out, (int)s_up.outN, 0); Close(s_up); }
    ClearLobby(); DropPackets();
    s_lob.id = kLobbyMark | ((SteamId)Rnd32() << 8 & 0xffffffffffffULL) | 1; s_lob.owner = MyId(); s_lob.type = type; s_lob.limit = max > 0 && max <= kMaxM ? max : kMaxM; s_lob.joinable = true;
    s_lob.n = 1; s_lob.m[0].id = MyId(); strncpy(s_lob.m[0].name, MyName(), 63); s_role = 1;
    { char v[16]; snprintf(v, sizeof v, "%d", g_activeRate); s_lob.data.Set("ibr_rate", v); }      // the rate this game runs at
    r.result = 1; r.lobby = s_lob.id; NetResult(h, &r, sizeof r);
    if (type == 2) OpenGame();          // a public game opens at once; others when the player asks for an invite code
    return h;
}
static SteamId TC MM_Join(Proxy*, uint32_t lo, uint32_t hi) {
    Guard g; SteamId h = NetNewCall(), id = MakeId(lo, hi);
    if (s_role && s_lob.id == id) { LobbyEnter_t r = {}; r.lobby = id; r.response = kEnterOk; NetResult(h, &r, sizeof r); return h; }
    if (s_role == 1) CloseGame(); else if (s_role == 2) { Close(s_up); }
    ClearLobby(); DropPackets();
    s_joinCall = h; s_joinAt = GetTickCount(); BeginJoin(id, 0); return h;
}
static void TC MM_Leave(Proxy*, uint32_t lo, uint32_t hi) {
    Guard g; if (MakeId(lo, hi) != s_lob.id || !s_role) return;
    s_joinLoad = false;
    if (s_role == 1) CloseGame(); else { W w; Queue(s_up, M_Bye, w); if (s_up.s != INVALID_SOCKET) send(s_up.s, (const char*)s_up.out, (int)s_up.outN, 0); Close(s_up); }
    ClearLobby(); DropPackets();
}
static bool TC MM_Invite(Proxy*, uint32_t, uint32_t, uint32_t, uint32_t) { Guard g; if (s_role == 1) OpenGame(); Status("Share your invite code: it's in the F10 panel under Online"); return false; }
static int TC MM_NumMembers(Proxy*, uint32_t lo, uint32_t hi) { Guard g; SteamId id = MakeId(lo, hi); if (id == s_lob.id) return s_lob.n; Found* f = FoundOf(id); return f ? f->members : 0; }
static SteamId* TC MM_Member(Proxy*, SteamId* ret, uint32_t lo, uint32_t hi, int i) { Guard g; *ret = MakeId(lo, hi) == s_lob.id && i >= 0 && i < s_lob.n ? s_lob.m[i].id : 0; return ret; }
static const char* TC MM_GetData(Proxy*, uint32_t lo, uint32_t hi, const char* key) {
    Guard g; SteamId id = MakeId(lo, hi); if (!key) return ""; if (id == s_lob.id && s_lob.id) return NetKeep(s_lob.data.Get(key)); Found* f = FoundOf(id); return NetKeep(f ? f->data.Get(key) : "");
}
static void HostData(const char* k, const char* v, bool del) { W w; w.S(k); w.S(v); w.U8(del); Broadcast(M_Data, w); PostData(s_lob.id, s_lob.id); InfoChanged(); }
static bool TC MM_SetData(Proxy*, uint32_t lo, uint32_t hi, const char* key, const char* val) {
    Guard g; if (!key || !val || MakeId(lo, hi) != s_lob.id || s_role != 1) return false;
    if (s_lob.data.Set(key, val)) HostData(key, val, false); return true;
}
static int TC MM_DataCount(Proxy*, uint32_t lo, uint32_t hi) { Guard g; SteamId id = MakeId(lo, hi); if (id == s_lob.id) return s_lob.data.n; Found* f = FoundOf(id); return f ? f->data.n : 0; }
static bool TC MM_DataByIndex(Proxy*, uint32_t lo, uint32_t hi, int i, char* k, int ck, char* v, int cv) {
    Guard g; SteamId id = MakeId(lo, hi); const KVs* kv = id == s_lob.id ? &s_lob.data : FoundOf(id) ? &FoundOf(id)->data : nullptr;
    if (!kv || i < 0 || i >= kv->n) return false;
    if (k && ck > 0) { strncpy(k, kv->k[i], ck - 1); k[ck - 1] = 0; } if (v && cv > 0) { strncpy(v, kv->v[i], cv - 1); v[cv - 1] = 0; } return true;
}
static bool TC MM_DeleteData(Proxy*, uint32_t lo, uint32_t hi, const char* key) { Guard g; if (!key || MakeId(lo, hi) != s_lob.id || s_role != 1) return false; if (s_lob.data.Del(key)) HostData(key, "", true); return true; }
static const char* TC MM_GetMemberData(Proxy*, uint32_t lo, uint32_t hi, uint32_t ulo, uint32_t uhi, const char* key) {
    Guard g; if (MakeId(lo, hi) != s_lob.id || !key) return ""; int i = MemberIx(MakeId(ulo, uhi)); return NetKeep(i >= 0 ? s_lob.m[i].md.Get(key) : "");
}
static void TC MM_SetMemberData(Proxy*, uint32_t lo, uint32_t hi, const char* key, const char* val) {
    Guard g; if (!key || !val || MakeId(lo, hi) != s_lob.id) return; int i = MemberIx(MyId()); if (i < 0 || !s_lob.m[i].md.Set(key, val)) return;
    W w; w.U64(MyId()); w.S(key); w.S(val); if (s_role == 1) Broadcast(M_MData, w); else Queue(s_up, M_MData, w); PostData(s_lob.id, MyId());
}
static bool TC MM_ChatMsg(Proxy*, uint32_t, uint32_t, const void*, int) { return true; }
static int TC MM_ChatEntry(Proxy*, uint32_t, uint32_t, int, SteamId*, void*, int, int*) { return 0; }
static bool TC MM_RequestData(Proxy*, uint32_t lo, uint32_t hi) { Guard g; SteamId id = MakeId(lo, hi); bool ok = id == s_lob.id || FoundOf(id); if (ok) PostData(id, id); return ok; }
static void TC MM_SetServer(Proxy*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {}
static bool TC MM_GetServer(Proxy*, uint32_t, uint32_t, uint32_t*, uint16_t*, SteamId*) { return false; }
static void HostConfig() { W w; w.U32(s_lob.type); w.U32(s_lob.limit); w.U8(s_lob.joinable); w.U64(s_lob.owner); Broadcast(M_Config, w); InfoChanged(); }
static bool TC MM_SetLimit(Proxy*, uint32_t lo, uint32_t hi, int n) { Guard g; if (MakeId(lo, hi) != s_lob.id || s_role != 1) return false; s_lob.limit = n > 0 && n <= kMaxM ? n : kMaxM; HostConfig(); return true; }
static int TC MM_GetLimit(Proxy*, uint32_t lo, uint32_t hi) { Guard g; SteamId id = MakeId(lo, hi); if (id == s_lob.id) return s_lob.limit; Found* f = FoundOf(id); return f ? f->limit : 0; }
static bool TC MM_SetType(Proxy*, uint32_t lo, uint32_t hi, int t) {
    Guard g; if (MakeId(lo, hi) != s_lob.id || s_role != 1) return false; bool was = s_lob.type == 2; s_lob.type = t; HostConfig();
    if (t == 2 && !s_open) OpenGame(); else if (s_open && was != (t == 2)) Publish();
    return true;
}
static bool TC MM_SetJoinable(Proxy*, uint32_t lo, uint32_t hi, int j) { Guard g; if (MakeId(lo, hi) != s_lob.id || s_role != 1) return false; s_lob.joinable = (j & 0xff) != 0; HostConfig(); return true; }
static SteamId* TC MM_Owner(Proxy*, SteamId* ret, uint32_t lo, uint32_t hi) { Guard g; SteamId id = MakeId(lo, hi); *ret = id == s_lob.id ? s_lob.owner : FoundOf(id) ? FoundOf(id)->owner : 0; return ret; }
static bool TC MM_SetOwner(Proxy*, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }      // the host's game is the server: ownership stays
static bool TC MM_SetLinked(Proxy*, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
static void* s_mmVt[38] = {
    (void*)MM_FavCount, (void*)MM_FavGet, (void*)MM_FavAdd, (void*)MM_FavRemove, (void*)MM_RequestList, (void*)MM_StrFilter, (void*)MM_NumFilter, (void*)MM_NearFilter,
    (void*)MM_SlotsFilter, (void*)MM_DistFilter, (void*)MM_CountFilter, (void*)MM_CompatFilter, (void*)MM_ByIndex, (void*)MM_Create, (void*)MM_Join, (void*)MM_Leave,
    (void*)MM_Invite, (void*)MM_NumMembers, (void*)MM_Member, (void*)MM_GetData, (void*)MM_SetData, (void*)MM_DataCount, (void*)MM_DataByIndex, (void*)MM_DeleteData,
    (void*)MM_GetMemberData, (void*)MM_SetMemberData, (void*)MM_ChatMsg, (void*)MM_ChatEntry, (void*)MM_RequestData, (void*)MM_SetServer, (void*)MM_GetServer, (void*)MM_SetLimit,
    (void*)MM_GetLimit, (void*)MM_SetType, (void*)MM_SetJoinable, (void*)MM_Owner, (void*)MM_SetOwner, (void*)MM_SetLinked };

// ------------------------------------------------------------ ISteamNetworking: messages between players, through the host
static bool TC Net_Send(Proxy*, uint32_t lo, uint32_t hi, const void* data, uint32_t len, int, int channel) {
    SteamId to = MakeId(lo, hi); if (!data || to == MyId() || len > kMaxPkt) return false;
    Guard g; if (!s_role || MemberIx(to) < 0) return false;
    if (channel >= 0 && channel < 4) s_lastMissionSend = GetTickCount();
    W w; w.U64(MyId()); w.U64(to); w.U32(channel); w.Raw(data, len);
    if (s_role == 2) { Queue(s_up, M_Packet, w); return s_up.s != INVALID_SOCKET; }
    for (auto& c : s_cl) if (c.s != INVALID_SOCKET && c.hello && c.who == to) { Queue(c, M_Packet, w); return true; }
    return false;
}
static bool TC Net_Available(Proxy*, uint32_t* size, int channel) {
    Guard g; for (Pkt* p = s_pHead; p; p = p->next) if (p->channel == channel) { if (Waits(p)) break; if (size) *size = p->len; return true; }
    if (size) *size = 0; return false;
}
static bool TC Net_Read(Proxy*, void* dest, uint32_t cap, uint32_t* size, SteamId* remote, int channel) {
    Guard g; Pkt* prev = nullptr;
    for (Pkt* p = s_pHead; p; prev = p, p = p->next) if (p->channel == channel) {
        if (Waits(p)) break; uint32_t n = p->len < cap ? p->len : cap; if (dest) memcpy(dest, p->data, n); if (size) *size = n; if (remote) *remote = p->from;
        if (prev) prev->next = p->next; else s_pHead = p->next; if (s_pTail == p) s_pTail = prev; s_pCount--; free(p); return true; }
    return false;
}
static bool TC Net_Accept(Proxy*, uint32_t lo, uint32_t hi) { Guard g; return MemberIx(MakeId(lo, hi)) >= 0; }
static bool TC Net_Close(Proxy*, uint32_t lo, uint32_t hi) { Guard g; SteamId id = MakeId(lo, hi); for (int k = 0; k < s_nAsked; k++) if (s_asked[k] == id) s_asked[k] = s_asked[--s_nAsked]; return true; }
static bool TC Net_CloseChannel(Proxy*, uint32_t, uint32_t, int) { return true; }
static bool TC Net_State(Proxy*, uint32_t lo, uint32_t hi, P2PSessionState_t* st) {
    Guard g; bool alive = s_role && MemberIx(MakeId(lo, hi)) >= 0; if (st) { memset(st, 0, sizeof *st); st->active = alive; } return alive;
}
static bool TC Net_Relay(Proxy*, int) { return true; }
static uint32_t TC Net_Zero0(Proxy*) { return 0; }
static void* s_netVt[22];

// ------------------------------------------------------------ ISteamUser / ISteamFriends: Steam's own, plus the players in the game
static bool TC User_LoggedOn(Proxy* p) { void** vt = *(void***)p->real; bool on = ((bool(TC*)(void*))vt[1])(p->real); return on || cfg.netMode != 3; }   // online play works without Steam
static SteamId* TC User_SteamId(Proxy*, SteamId* ret) { *ret = MyId(); return ret; }   // the real one (see MyId)
static const char* TC Friends_MyName(Proxy*) { return NetKeep(MyName()); }
static int TC Friends_Relation(Proxy* p, uint32_t lo, uint32_t hi) { { Guard g; if (NameOf(MakeId(lo, hi))) return 3; } void** vt = *(void***)p->real; return ((int(TC*)(void*, uint32_t, uint32_t))vt[5])(p->real, lo, hi); }
static int TC Friends_State(Proxy* p, uint32_t lo, uint32_t hi) { { Guard g; if (NameOf(MakeId(lo, hi))) return 1; } void** vt = *(void***)p->real; return ((int(TC*)(void*, uint32_t, uint32_t))vt[6])(p->real, lo, hi); }
static const char* TC Friends_Name(Proxy* p, uint32_t lo, uint32_t hi) {
    { Guard g; if (const char* n = NameOf(MakeId(lo, hi))) return NetKeep(n); Found* f = nullptr; for (int i = 0; i < s_nFound; i++) if (s_found[i].owner == MakeId(lo, hi)) f = &s_found[i]; if (f) return NetKeep(f->host); }
    void** vt = *(void***)p->real; return ((const char*(TC*)(void*, uint32_t, uint32_t))vt[7])(p->real, lo, hi);
}
static void* s_userVt[64]; static void* s_friendsVt[96];
static Proxy s_pMM = { s_mmVt, nullptr }, s_pNet = { s_netVt, nullptr }, s_pUser = { s_userVt, nullptr }, s_pFriends = { s_friendsVt, nullptr };
static bool s_inst;

static bool StartThread() {
    if (s_thread) return true;
    WSADATA wd; if (WSAStartup(MAKEWORD(2, 2), &wd)) { Log("Online: Windows sockets unavailable"); return false; }
    s_run = true; s_thread = CreateThread(nullptr, 0, NetThread, nullptr, 0, nullptr); return s_thread != nullptr;
}
void* OnlineProxy(int which, void* real) {
    if (!s_inst || !OnlineActive()) return nullptr;
    if (which == 2) { s_realUser = real; s_pUser.real = real; return &s_pUser; }
    if (which == 3) { s_realFriends = real; s_pFriends.real = real; return &s_pFriends; }
    if (!StartThread()) return nullptr;
    if (which == 0) { s_pMM.real = real; return &s_pMM; }
    s_pNet.real = real; return &s_pNet;
}
// The game's thread, once per loop: callbacks for the game, and the list result when it's ready.
void OnlinePump() {
    SimRateSync();
    Ev evs[64]; int n = 0;
    { Guard g;
      if (s_listCall) { DWORD t = GetTickCount() - s_listAt; bool lanDone = t > 900; bool worldDone = !s_searching || t > 5000; if (lanDone && worldDone) FinishList(); }
      if (s_joinCall && GetTickCount() - s_joinAt > 45000) JoinFailed(kEnterError, "Joining took too long");
      n = s_evN < 64 ? s_evN : 64; memcpy(evs, s_ev, n * sizeof(Ev)); memmove(s_ev, s_ev + n, (s_evN - n) * sizeof(Ev)); s_evN -= n; }
    for (int i = 0; i < n; i++) NetFire(evs[i].id, evs[i].body);
}

// ------------------------------------------------------------ the panel (F10): network setting, invite code, joining
static char s_joinText[96]; static bool s_listShown; static DWORD s_refreshAt;
static void JoinTyped() {               // (lock held) an invite code or an address
    char t[96]; int k = 0; for (const char* p = s_joinText; *p && k < 95; p++) if (*p != ' ' && *p != '\t') t[k++] = *p; t[k] = 0; if (!k) return;
    bool code = !strchr(t, '.') && !strchr(t, ':') && strlen(t) >= 8 && strlen(t) <= 9;
    if (code) {
        if (cfg.netMode > 1) { Status("Invite codes work with Internet or P2P (Network above)"); return; }
        if (!NetLib()) { Status("Invite codes need ibr_net.dll next to the game"); return; }
        char sec[16]; int n = 0; for (char* p = t; *p && n < 15; p++) if (*p != '-') sec[n++] = (char)toupper((unsigned char)*p); sec[n] = 0;
        snprintf(s_inviteId, sizeof s_inviteId, "i%u", Rnd32() % 100000); JOut j; j.Raw("{\"cmd\":\"find_invite\",\"id\":"); j.Str(s_inviteId); j.Raw(",\"secret\":"); j.Str(sec); j.Raw("}");
        NetCommand(j); Status("Looking for the game with code %s...", sec); return;
    }
    // an address: ask that game what it is, then join it through the game's own menus
    SteamId tmp = kLobbyMark | 0xfffffeULL; Found* f = FoundAdd(tmp); f->nDirect = 1; strncpy(f->direct[0], t, 63); f->where = kWhereAddr; f->seen = GetTickCount();
    s_joinCall = 0; BeginJoin(tmp, 1);
}
void OnlinePanel() {
    if (!ImGui::CollapsingHeader("Online")) return;
    int m = cfg.netMode < 0 || cfg.netMode > 3 ? 0 : cfg.netMode;
    if (ImGui::BeginCombo("Network", kModes[m])) { for (int i = 0; i < 4; i++) if (ImGui::Selectable(kModes[i], i == m)) { if (cfg.netMode != i) { cfg.netMode = i; SaveSettings(); } } ImGui::EndCombo(); }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Internet: players connect straight to the host (the router is asked to open the port), or through P2P when it can't.\nP2P: no ports needed: through both routers, or a relay behind strict firewalls.\nYour Network (LAN): only players on your own network.\nSteam: the game's own Steam co-op (invites through Steam).");
    if (cfg.netMode == 3) { ImGui::TextDisabled("The game uses Steam for co-op, as it always did."); return; }
    if (!OnlineActive()) { ImGui::TextDisabled("Not while split screen is on."); return; }
    if (cfg.netMode <= 1 && EmuLanOnly()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26);
        ImGui::TextColored(ImVec4(1, .7f, .35f, 1), s_allowSet ? "Restart the game to play over the internet." :
            "The Steam emulator in the game folder (steam_api.dll) only lets the game reach your own network, so the world list, invite codes, P2P and internet addresses won't work.");
        ImGui::PopTextWrapPos();
        if (!s_allowSet) { if (ImGui::Button("Allow internet")) AllowInternet();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Creates steam_settings\\disable_lan_only.txt next to steam_api.dll (the emulator's own setting). Takes effect when the game starts again."); }
    }
    if (cfg.netMode <= 2 && FirewallBlocks()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26);
        ImGui::TextColored(ImVec4(1, .7f, .35f, 1), cfg.netMode == 2 ? "Windows Firewall blocks this game on this network, so other players can't reach a game you host." :
            "Windows Firewall blocks this game on this network: other players can join a game you host through P2P only.");
        ImGui::TextDisabled("To fix: Windows Security > Firewall & network protection > Allow an app through firewall > Change settings, and tick Private and Public for ironbrigade.exe (this folder's).");
        ImGui::PopTextWrapPos();
    }
    Guard g;
    if (s_role == 1) {
        ImGui::Text("You host this game (%d of %d players).", s_lob.n, s_lob.limit);
        bool pub = s_lob.type == 2;
        if (ImGui::Checkbox(cfg.netMode == 2 ? "Public: on your network's list" : "Public: on the world list", &pub)) { s_lob.type = pub ? 2 : 0; HostConfig(); if (!s_open) OpenGame(); else Publish(); }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Anyone can find and join your game. Off: players join with the invite code or your address.");
        if (!s_open) { if (ImGui::Button("Let other players join")) OpenGame(); ImGui::SameLine(); ImGui::TextDisabled("(an invite code, and your address)"); }
        else {
            if (cfg.netMode <= 1) { char c[16]; snprintf(c, sizeof c, "%.4s-%.4s", s_code, s_code + 4); ImGui::Text("Invite code:"); ImGui::SameLine(); ImGui::TextColored(ImVec4(1, .85f, .4f, 1), "%s", c);
                ImGui::SameLine(); if (ImGui::SmallButton("Copy")) ImGui::SetClipboardText(c); }
            LanIf ifs[4]; int n = LanIfs(ifs, 4); for (int i = 0; i < n; i++) { char ip[32]; IpText(ifs[i].ip, ip, sizeof ip); ImGui::Text("On your network: %s:%d", ip, s_port); }
            if (s_upnpAddr[0]) ImGui::Text("On the internet: %s", s_upnpAddr); else if (cfg.netMode == 0 && s_upnpBusy) ImGui::TextDisabled("Asking your router to open port %d...", s_port);
            ImGui::TextDisabled(s_lob.type == 2 ? "Public: on the world list and your network's list." : "Invite only: players join with the code or your address.");
        }
    } else if (s_role == 2) ImGui::Text("In %s's game (%d players).", NameOf(s_lob.owner) ? NameOf(s_lob.owner) : "the host", s_lob.n);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
    bool go = ImGui::InputTextWithHint("##join", "invite code or address", s_joinText, sizeof s_joinText, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(); if (ImGui::Button("Join") || go) JoinTyped();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("An invite code (like ABCD-EFGH), or an address such as 192.168.1.20 or 203.0.113.5:%d. Join from the ship.", cfg.netPort);
    if (ImGui::Button("Find games")) { StartSearch(); s_listShown = true; s_refreshAt = GetTickCount(); }
    if (s_listShown) {
        int shown = 0; static const char* where[] = { "your network", "Internet", "P2P", "address" };
        for (int i = 0; i < s_nFound; i++) { Found& f = s_found[i]; if (f.where == kWhereAddr || f.type != 2) continue; shown++;
            ImGui::PushID(i); ImGui::Text("%s  %d/%d  (%s)", f.host, f.members, f.limit, where[f.where & 3]); ImGui::SameLine();
            ImGui::BeginDisabled(!f.joinable || f.members >= f.limit); if (ImGui::SmallButton("Join")) { JoinRequested_t q = { f.id, f.owner }; Post(CB_JoinRequested, &q, sizeof q); Status("Joining %s's game", f.host); } ImGui::EndDisabled(); ImGui::PopID(); }
        if (!shown) ImGui::TextDisabled(GetTickCount() - s_refreshAt < 6000 ? "Looking..." : "No public games found right now.");
    }
    if (s_status[0] && GetTickCount() - s_statusAt < 20000) ImGui::TextColored(ImVec4(.6f, .85f, 1, 1), "%s", s_status);
}

#ifdef DIAG
// test builds: "online open|public|join TEXT|find|state|mode N|resolve HOST|tcp HOST PORT|fwcheck|lanonly|allownet|lanback"
void OnlineTest(const char* line) {
    char op[16] = "", arg[96] = ""; sscanf(line, "%*s %15s %95[^\r\n]", op, arg); Guard g;
    if (!strcmp(op, "open")) { OpenGame(); Log("test online: open, role %d, port %d, code %s", s_role, s_port, s_code); }
    else if (!strcmp(op, "public")) { if (s_role == 1) { s_lob.type = 2; HostConfig(); OpenGame(); Publish(); } Log("test online: public, role %d", s_role); }
    else if (!strcmp(op, "join")) { strncpy(s_joinText, arg, sizeof s_joinText - 1); JoinTyped(); }
    else if (!strcmp(op, "find")) { StartSearch(); s_listShown = true; Log("test online: searching"); }
    else if (!strcmp(op, "state")) { Log("test online: mode %d role %d lobby %llx owner %llx members %d open %d port %d code %s node %s ext %s upnp %s found %d",
        cfg.netMode, s_role, (unsigned long long)s_lob.id, (unsigned long long)s_lob.owner, s_lob.n, s_open, s_port, s_code, s_node, s_external, s_upnpAddr, s_nFound);
        for (int i = 0; i < s_lob.n; i++) Log("  member %llx %s", (unsigned long long)s_lob.m[i].id, s_lob.m[i].name);
        for (int i = 0; i < s_nFound; i++) Log("  found %llx %s %d/%d where %d type %d direct %s peer %.20s", (unsigned long long)s_found[i].id, s_found[i].host, s_found[i].members, s_found[i].limit, s_found[i].where, s_found[i].type, s_found[i].nDirect ? s_found[i].direct[0] : "-", s_found[i].peer); }
    else if (!strcmp(op, "mode")) { cfg.netMode = atoi(arg); Log("test online: mode %d", cfg.netMode); }
    else if (!strcmp(op, "resolve")) { addrinfo hints = {}, *res = nullptr; hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
        int e = getaddrinfo(arg, "443", &hints, &res); Log("test online: resolve %s -> %d", arg, e);
        for (addrinfo* r = res; r; r = r->ai_next) { char t[64] = ""; if (r->ai_family == AF_INET) inet_ntop(AF_INET, &((sockaddr_in*)r->ai_addr)->sin_addr, t, sizeof t); else if (r->ai_family == AF_INET6) inet_ntop(AF_INET6, &((sockaddr_in6*)r->ai_addr)->sin6_addr, t, sizeof t); Log("   %s", t); }
        if (res) freeaddrinfo(res); }
    else if (!strcmp(op, "tcp")) { char host[80] = ""; int port = 443; sscanf(arg, "%79s %d", host, &port); char ps[8]; snprintf(ps, sizeof ps, "%d", port);
        addrinfo hints = {}, *res = nullptr; hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
        int e = getaddrinfo(host, ps, &hints, &res); Log("test online: tcp %s:%d lookup %d", host, port, e);
        for (addrinfo* r = res; r; r = r->ai_next) { char t[64] = ""; if (r->ai_family == AF_INET) inet_ntop(AF_INET, &((sockaddr_in*)r->ai_addr)->sin_addr, t, sizeof t); else inet_ntop(AF_INET6, &((sockaddr_in6*)r->ai_addr)->sin6_addr, t, sizeof t);
            SOCKET s = socket(r->ai_family, SOCK_STREAM, IPPROTO_TCP); u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
            int c = connect(s, r->ai_addr, (int)r->ai_addrlen), err = c ? WSAGetLastError() : 0;
            if (err == WSAEWOULDBLOCK) { fd_set w, x; FD_ZERO(&w); FD_ZERO(&x); FD_SET(s, &w); FD_SET(s, &x); timeval tv = { 5, 0 };
                int n = select(0, nullptr, &w, &x, &tv); if (n == 0) err = WSAETIMEDOUT; else if (FD_ISSET(s, &x)) { int so = 0, l = sizeof so; getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&so, &l); err = so; } else err = 0; }
            Log("   %s -> %d", t, err); closesocket(s); }
        if (res) freeaddrinfo(res); }
    else if (!strcmp(op, "fwcheck")) Log("test online: firewall blocks %d (state %ld)", FirewallBlocks() ? 1 : 0, (long)s_fwState);
    else if (!strcmp(op, "lanonly")) Log("test online: emulator LAN only %d dir '%s'", EmuLanOnly() ? 1 : 0, s_emuDir);
    else if (!strcmp(op, "allownet")) { EmuLanOnly(); Log("test online: allow internet %d", AllowInternet() ? 1 : 0); }
    else if (!strcmp(op, "lanback")) { EmuLanOnly(); char d[MAX_PATH], f[MAX_PATH]; snprintf(d, sizeof d, "%s\\steam_settings", s_emuDir); snprintf(f, sizeof f, "%s\\disable_lan_only.txt", d);
        BOOL a = DeleteFileA(f), b = RemoveDirectoryA(d); Log("test online: removed %s %d, folder %d", f, a ? 1 : 0, b ? 1 : 0); }
}
#endif
void InstallOnline() {
    if (!s_lkInit) { InitializeCriticalSection(&s_lk); s_lkInit = true; }
    for (int i = 0; i < 22; i++) s_netVt[i] = (void*)Net_Zero0;
    s_netVt[0] = (void*)Net_Send; s_netVt[1] = (void*)Net_Available; s_netVt[2] = (void*)Net_Read; s_netVt[3] = (void*)Net_Accept; s_netVt[4] = (void*)Net_Close;
    s_netVt[5] = (void*)Net_CloseChannel; s_netVt[6] = (void*)Net_State; s_netVt[7] = (void*)Net_Relay;
    for (int i = 0; i < 64; i++) s_userVt[i] = NetThunk(i);
    for (int i = 0; i < 96; i++) s_friendsVt[i] = NetThunk(i);
    s_userVt[1] = (void*)User_LoggedOn; s_userVt[2] = (void*)User_SteamId;
    s_friendsVt[0] = (void*)Friends_MyName; s_friendsVt[5] = (void*)Friends_Relation; s_friendsVt[6] = (void*)Friends_State; s_friendsVt[7] = (void*)Friends_Name;
    s_inst = true;
    Log("Online play: %s%s", kModes[cfg.netMode < 0 || cfg.netMode > 3 ? 0 : cfg.netMode], cfg.netMode == 3 ? " (the game's own Steam co-op)" : "");
}
void OnlineShutdown() {
    if (!s_thread) return;
    { Guard g; if (s_role == 1) CloseGame(); else if (s_role == 2 && s_up.s != INVALID_SOCKET) { W w; Queue(s_up, M_Bye, w); send(s_up.s, (const char*)s_up.out, (int)s_up.outN, 0); } }
    s_run = false; WaitForSingleObject(s_thread, 2000);
    if (s_netUp && n_stop) n_stop();
}

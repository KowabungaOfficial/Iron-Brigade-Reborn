// Split screen: the local link between the copies of the game.
// Iron Brigade plays co-op through Steam: a lobby that the players join, then Steam's player-to-player connections.
// In split screen every copy still calls those same Steam functions, but they are answered here: the lobbies and the
// packets go between the copies on this PC through shared memory, and every copy has a player ID and name of its own
// (one Steam account cannot connect to itself). Outside split screen the game talks to Steam as always.
#include "common.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#define TC __attribute__((thiscall))
typedef uint64_t SteamId;
static const SteamId kUserBase = 0x0110000100000000ULL | 0x49420000u;      // player n is kUserBase + n
static const SteamId kLobbyBase = 0x0174000000000000ULL | 0x49425200u;     // a chat-type ID marked as a lobby
static const SteamId kCallBase = 0x4942000000000000ULL;                     // our own call handles
static inline SteamId PlayerId(int n) { return kUserBase + (SteamId)n; }
static inline int PlayerOf(SteamId id) { SteamId d = id - kUserBase; return d >= 1 && d <= 4 ? (int)d : 0; }
static inline SteamId Make(uint32_t lo, uint32_t hi) { return (SteamId)hi << 32 | lo; }

// ------------------------------------------------------------ shared memory
enum { kLobbies = 8, kData = 64, kMData = 64, kEvq = 256, kRing = 4 << 20, kMagic = 0x49425332 };
struct KV { char key[64]; char val[4096]; };      // the game's session_info is over 600 characters
struct MKV { SteamId member; char key[64]; char val[1024]; };
struct Lobby { SteamId id, owner, server; int type, joinable, limit, nMembers, nData, nMData; SteamId members[4]; uint32_t serverIp; uint32_t serverPort; KV data[kData]; MKV mdata[kMData]; };
struct Event { int id, size; uint8_t body[40]; };
struct Queue { LONG head, tail; Event ev[kEvq]; };
struct Ring { LONG head, tail; uint8_t buf[kRing]; };
struct Hub { uint32_t magic, size; DWORD pid[5]; DWORD beat[5]; char name[5][64]; LONG nextLobby;
    uint32_t hwnd[5];            // each copy's game window
    char device[5][256];         // what each player plays with: "keyboard", a controller's path, or empty (any)
    LONG mode;                   // what player 1 shows: 0 the split, 1 a video full screen, 2 a cutscene full screen
    LONG players;                // how many players the session was started for
    SplitIn in[5];               // each player's keyboard and mouse or controller, from player 1's copy
    Lobby lobby[kLobbies]; Queue q[5]; Ring ring[5]; };

static Hub* s_hub; static HANDLE s_map, s_mutex; static bool s_on;
static CRITICAL_SECTION s_cs; static bool s_csInit;
static void Lock() { if (s_mutex) WaitForSingleObject(s_mutex, 5000); }
static void Unlock() { if (s_mutex) ReleaseMutex(s_mutex); }
static void LocalLock() { EnterCriticalSection(&s_cs); }
static void LocalUnlock() { LeaveCriticalSection(&s_cs); }
static int Me() { return g_player; }
static SteamId MyId() { return PlayerId(g_player); }

#ifdef DIAG
static int s_logs;
#define NLOG(...) do { if (s_logs < 4000) { s_logs++; Log(__VA_ARGS__); } } while (0)
#define TRACE(name) do { static int c; if (c++ < 12) Log("net call %s (%d)", name, c); } while (0)
#else
#define NLOG(...) do {} while (0)
#define TRACE(name) do {} while (0)
#endif

bool SplitNetOpen(DWORD token, bool create) {
    if (s_hub) return true;
    if (!s_csInit) { InitializeCriticalSection(&s_cs); s_csInit = true; }
    char n[96]; snprintf(n, sizeof n, "Local\\IronBrigadeReborn.Split.%lu", (unsigned long)token);
    s_map = create ? CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Hub), n) : OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, n);
    if (!s_map) { Log("Split screen link could not be %s (error %lu)", create ? "made" : "opened", GetLastError()); return false; }
    s_hub = (Hub*)MapViewOfFile(s_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Hub));
    snprintf(n, sizeof n, "Local\\IronBrigadeReborn.Split.%lu.lock", (unsigned long)token);
    s_mutex = create ? CreateMutexA(nullptr, FALSE, n) : OpenMutexA(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, n);
    if (!s_hub || !s_mutex) { Log("Split screen link unusable"); return false; }
    Lock();
    if (create && s_hub->magic != kMagic) { memset(s_hub, 0, sizeof(Hub)); s_hub->magic = kMagic; s_hub->size = sizeof(Hub); }
    s_hub->pid[Me()] = GetCurrentProcessId(); s_hub->beat[Me()] = GetTickCount();
    if (!s_hub->name[Me()][0]) snprintf(s_hub->name[Me()], sizeof s_hub->name[0], "Player %d", Me());
    Unlock();
    Log("Split screen link %s (player %d)", create ? "made" : "joined", Me());
    return true;
}
void SplitNetSetName(int player, const char* name) { if (s_hub && player >= 1 && player <= 4 && name && *name) { Lock(); strncpy(s_hub->name[player], name, 63); Unlock(); } }
void SplitNetEnable(bool on) { s_on = on && s_hub; Log("Split screen link %s", s_on ? "in use: lobbies and connections stay on this PC" : "off: the game uses Steam again"); }
bool SplitNetOn() { return s_on; }

// ------------------------------------------------------------ events (callbacks) for another copy
static void Post(int to, int id, const void* body, int size) {     // hub locked by the caller
    if (to < 1 || to > 4 || !s_hub->pid[to]) return;
    Queue& q = s_hub->q[to]; if (q.head - q.tail >= kEvq) return;
    Event& e = q.ev[q.head % kEvq]; e.id = id; e.size = size; memcpy(e.body, body, size); q.head++;
}
#pragma pack(push, 4)
struct LobbyChatUpdate_t { SteamId lobby, changed, making; uint32_t state; uint32_t pad; };
struct LobbyDataUpdate_t { SteamId lobby, member; uint8_t success; uint8_t pad[7]; };
struct LobbyEnter_t { SteamId lobby; uint32_t perms; uint8_t locked; uint8_t pad[3]; uint32_t response; uint32_t pad2; };
struct LobbyCreated_t { uint32_t result, pad; SteamId lobby; };
struct LobbyMatchList_t { uint32_t count; };
struct JoinRequested_t { SteamId lobby, from; };
struct P2PRequest_t { SteamId remote; };
struct P2PFail_t { SteamId remote; uint8_t err; uint8_t pad[7]; };
struct P2PSessionState_t { uint8_t active, connecting, error, relay; int32_t queuedBytes, queuedPackets; uint32_t ip; uint16_t port; uint16_t pad; };
#pragma pack(pop)
enum { CB_JoinRequested = 333, CB_LobbyEnter = 504, CB_LobbyData = 505, CB_LobbyChat = 506, CB_LobbyMatchList = 510, CB_LobbyCreated = 513, CB_P2PRequest = 1202, CB_P2PFail = 1203 };

static Lobby* FindLobby(SteamId id) { for (auto& l : s_hub->lobby) if (l.id && l.id == id) return &l; return nullptr; }
static bool IsMember(const Lobby* l, SteamId who) { for (int i = 0; i < l->nMembers; i++) if (l->members[i] == who) return true; return false; }
static void ChatUpdate(Lobby* l, SteamId changed, SteamId making, uint32_t state, int skip) {
    LobbyChatUpdate_t u = { l->id, changed, making, state, 0 };
    for (int i = 0; i < l->nMembers; i++) { int p = PlayerOf(l->members[i]); if (p && p != skip) Post(p, CB_LobbyChat, &u, sizeof u); }
}
static void DataUpdate(Lobby* l, SteamId member) {
    LobbyDataUpdate_t u = {}; u.lobby = l->id; u.member = member; u.success = 1;
    for (int i = 0; i < l->nMembers; i++) if (int p = PlayerOf(l->members[i])) Post(p, CB_LobbyData, &u, sizeof u);
}
static void RemoveMember(Lobby* l, SteamId who, uint32_t state) {
    int k = -1; for (int i = 0; i < l->nMembers; i++) if (l->members[i] == who) k = i; if (k < 0) return;
    for (int i = k; i + 1 < l->nMembers; i++) l->members[i] = l->members[i + 1]; l->nMembers--;
    for (int i = 0; i < l->nMData; ) if (l->mdata[i].member == who) l->mdata[i] = l->mdata[--l->nMData]; else i++;
    if (!l->nMembers) { NLOG("net: lobby %llx closed", (unsigned long long)l->id); memset(l, 0, sizeof *l); return; }
    if (l->owner == who) { l->owner = l->members[0]; }
    ChatUpdate(l, who, who, state, 0);
    if (l->owner != who) DataUpdate(l, l->id);
}

// ------------------------------------------------------------ this copy's side: callbacks the game registered
struct CbReg { void* cb; int id; };
struct CrReg { void* cb; SteamId h; };
struct Pending { SteamId h; int size; uint8_t body[40]; };
static CbReg s_cbs[96]; static int s_nCbs;
static CrReg s_crs[64]; static int s_nCrs;
static Pending s_pend[64]; static int s_nPend;
static LONG s_callSeq;
static SteamId NewCall() { return kCallBase | (SteamId)(uint32_t)InterlockedIncrement(&s_callSeq); }
static void Result(SteamId h, const void* body, int size) { LocalLock(); if (s_nPend < 64) { s_pend[s_nPend].h = h; s_pend[s_nPend].size = size; memcpy(s_pend[s_nPend].body, body, size); s_nPend++; } LocalUnlock(); }

typedef void (TC* Run1_t)(void* self, void* param);
typedef void (TC* Run3_t)(void* self, void* param, int ioFailure, uint32_t lo, uint32_t hi);
static void Fire(int id, void* body) {                  // every callback object the game registered for this id
    void* list[16]; int n = 0;
    LocalLock(); for (int i = 0; i < s_nCbs && n < 16; i++) if (s_cbs[i].id == id) list[n++] = s_cbs[i].cb; LocalUnlock();
    for (int i = 0; i < n; i++) { void** vt = *(void***)list[i]; ((Run1_t)vt[1])(list[i], body); }
    NLOG("net: callback %d delivered to %d", id, n);
}

typedef void (__cdecl* RegCb_t)(void*, int); typedef void (__cdecl* UnregCb_t)(void*);
typedef void (__cdecl* RegCr_t)(void*, uint32_t, uint32_t); typedef void (__cdecl* UnregCr_t)(void*, uint32_t, uint32_t);
typedef void (__cdecl* RunCbs_t)();
static RegCb_t o_RegCb; static UnregCb_t o_UnregCb; static RegCr_t o_RegCr; static UnregCr_t o_UnregCr; static RunCbs_t o_RunCbs;
static void __cdecl Hook_RegCb(void* cb, int id) {
    LocalLock(); bool have = false; for (int i = 0; i < s_nCbs; i++) if (s_cbs[i].cb == cb) { s_cbs[i].id = id; have = true; }
    if (!have && s_nCbs < 96) { s_cbs[s_nCbs].cb = cb; s_cbs[s_nCbs].id = id; s_nCbs++; } LocalUnlock();
    if (o_RegCb) o_RegCb(cb, id);
}
static void __cdecl Hook_UnregCb(void* cb) {
    LocalLock(); for (int i = 0; i < s_nCbs; ) if (s_cbs[i].cb == cb) s_cbs[i] = s_cbs[--s_nCbs]; else i++; LocalUnlock();
    if (o_UnregCb) o_UnregCb(cb);
}
static void __cdecl Hook_RegCr(void* cb, uint32_t lo, uint32_t hi) {
    SteamId h = Make(lo, hi);
    if ((h >> 48) == (kCallBase >> 48)) { LocalLock(); if (s_nCrs < 64) { s_crs[s_nCrs].cb = cb; s_crs[s_nCrs].h = h; s_nCrs++; } LocalUnlock(); return; }
    if (o_RegCr) o_RegCr(cb, lo, hi);
}
static void __cdecl Hook_UnregCr(void* cb, uint32_t lo, uint32_t hi) {
    SteamId h = Make(lo, hi);
    if ((h >> 48) == (kCallBase >> 48)) { LocalLock(); for (int i = 0; i < s_nCrs; ) if (s_crs[i].cb == cb && s_crs[i].h == h) s_crs[i] = s_crs[--s_nCrs]; else i++; LocalUnlock(); return; }
    if (o_UnregCr) o_UnregCr(cb, lo, hi);
}

// ------------------------------------------------------------ packets that arrived for this copy
struct Pkt { Pkt* next; SteamId from; int channel; uint32_t len; DWORD arrived; bool waited; uint8_t data[1]; };
static Pkt *s_pktHead, *s_pktTail; static int s_pktCount;
static DWORD s_lastMissionSend;        // when this copy last sent on a mission channel (0-3); 0: never
#ifdef DIAG
static DWORD s_testLag;                // test builds: lobby packets (channels 8+) wait this long, to force the mission start race
static bool s_testNoWait;
void SplitNetTestLag(DWORD ms) { s_testLag = ms; Log("net: test lag %lu ms on lobby channels", ms); }
void SplitNetTestKeep(bool on) { s_testNoWait = !on; Log("net: holding early mission packets %s", on ? "on" : "off"); }
#endif
// A mission starts on every copy at about the same moment, and each copy's first mission message is its game
// options. On one PC the other copy's options can come a moment before this copy has started its side of the
// mission; the game then reads them too early, ignores them, and waits on the loading screen forever for options it
// already threw away. Over Steam they come late enough. So a mission packet that came while this copy was out of
// missions waits until this copy sends its own first mission message (never longer than 8 seconds). Packets from a
// mission just left, which arrive while this copy was still sending, are handed over at once as before.
static bool Waits(Pkt* p) {
#ifdef DIAG
    if (s_testLag && p->channel >= 8 && GetTickCount() - p->arrived < s_testLag) return true;
    if (s_testNoWait) return false;
#endif
    if (p->channel < 0 || p->channel >= 4 || GetTickCount() - p->arrived >= 8000) return false;
    bool wait = !s_lastMissionSend || (LONG)(p->arrived - s_lastMissionSend) > 1500;
#ifdef DIAG
    if (wait && !p->waited) { static int n; if (n++ < 20) Log("net: player %d's packet on channel %d came before this copy's mission started; it waits", PlayerOf(p->from), p->channel); }
#endif
    if (wait) p->waited = true;
    return wait;
}
static bool s_reqSent[5];             // a session request was posted to that player
static void RingRead(Ring& r, LONG at, void* to, uint32_t n) { uint32_t o = (uint32_t)at % kRing, a = kRing - o; if (a >= n) memcpy(to, r.buf + o, n); else { memcpy(to, r.buf + o, a); memcpy((uint8_t*)to + a, r.buf, n - a); } }
static void RingWrite(Ring& r, LONG at, const void* from, uint32_t n) { uint32_t o = (uint32_t)at % kRing, a = kRing - o; if (a >= n) memcpy(r.buf + o, from, n); else { memcpy(r.buf + o, from, a); memcpy(r.buf, (const uint8_t*)from + a, n - a); } }
struct PktHead { uint32_t len; int32_t channel; SteamId from; };
static void Drain() {                  // packets in the shared ring -> this copy's own list (hub locked)
    Ring& r = s_hub->ring[Me()];
    while (r.tail != r.head) {
        PktHead h; RingRead(r, r.tail, &h, sizeof h); uint32_t step = (sizeof h + h.len + 3) & ~3u;
        Pkt* p = (Pkt*)malloc(sizeof(Pkt) + h.len); if (p) { p->next = nullptr; p->from = h.from; p->channel = h.channel; p->len = h.len; p->arrived = GetTickCount(); p->waited = false; RingRead(r, r.tail + sizeof h, p->data, h.len);
            if (s_pktTail) s_pktTail->next = p; else s_pktHead = p; s_pktTail = p; s_pktCount++; }
        r.tail += step;
    }
}

// ------------------------------------------------------------ ISteamNetworking005, answered locally
struct Proxy { void** vt; void* real; };
#ifdef DIAG
// The game's own messages start with the session's 8-byte ID, then a type; dfdf 05 and 06 are its steady pings.
static bool NetInteresting(const uint8_t* d, uint32_t n) {       // the first few of each kind, so the rare ones show
    static volatile LONG seen[257]; int kind = n > 9 ? (d[8] == 0xdf ? 256 : d[8]) : (n <= 4 ? 255 : 254);
    if (n > 10 && d[8] == 0xdf && (d[10] == 5 || d[10] == 6)) return false;
    return InterlockedIncrement(&seen[kind]) <= 12;
}
static volatile LONG s_sentN[8], s_sentB[8], s_readN[8], s_availN[8];
static void NetStats() {               // test builds: packets per channel, every 5 seconds while they change
    static DWORD next; static LONG last; DWORD t = GetTickCount(); if ((LONG)(t - next) < 0) return; next = t + 5000;
    LONG sum = 0; for (int i = 0; i < 8; i++) sum += s_sentN[i] + s_readN[i]; if (sum == last) return; last = sum;
    char b[400]; int k = 0; for (int c = 0; c < 8; c++) if (s_sentN[c] || s_readN[c] || s_availN[c]) k += snprintf(b + k, sizeof b - k, " ch%d sent %ld (%ld B) read %ld polls %ld;", c, s_sentN[c], s_sentB[c], s_readN[c], s_availN[c]);
    Log("net stats:%s queued here %d", b, s_pktCount);
}
#endif
static bool TC Net_Send(Proxy*, uint32_t lo, uint32_t hi, const void* data, uint32_t len, int type, int channel) { TRACE("Net_Send");
#ifdef DIAG
    if (channel >= 0 && channel < 8) { InterlockedIncrement(&s_sentN[channel]); InterlockedExchangeAdd(&s_sentB[channel], (LONG)len); }
    if (data && (channel < 3 || NetInteresting((const uint8_t*)data, len))) { static int n; if (n++ < 600) { char h[200]; int k = 0; for (uint32_t i = 0; i < len && i < 48 && k < 190; i++) k += snprintf(h + k, sizeof h - k, "%02x", ((const uint8_t*)data)[i]);
        Log("net send ch%d %u B type %d: %s", channel, len, type, h); } }
#endif
    int to = PlayerOf(Make(lo, hi)); if (!to || to == Me() || !data) return false;
    if (channel >= 0 && channel < 4) s_lastMissionSend = GetTickCount();
    Lock(); bool ok = false;
    if (s_hub->pid[to]) {
        Ring& r = s_hub->ring[to]; uint32_t need = (sizeof(PktHead) + len + 3) & ~3u;
        if ((uint32_t)(r.head - r.tail) + need <= kRing) { PktHead h = { len, channel, MyId() }; RingWrite(r, r.head, &h, sizeof h); RingWrite(r, r.head + sizeof h, data, len); r.head += need; ok = true; }
        if (ok && !s_reqSent[to]) { P2PRequest_t q = { MyId() }; Post(to, CB_P2PRequest, &q, sizeof q); s_reqSent[to] = true; NLOG("net: first packet to player %d (channel %d, %u bytes)", to, channel, len); }
    }
    Unlock(); (void)type;
    static int drops; if (!ok && drops++ < 5) Log("Split screen: a packet to player %d could not be sent", to);
    return ok;
}
static bool TC Net_Available(Proxy*, uint32_t* size, int channel) { TRACE("Net_Available");
#ifdef DIAG
    if (channel >= 0 && channel < 8) InterlockedIncrement(&s_availN[channel]);
#endif
    Lock(); LocalLock(); Drain(); Unlock();
    for (Pkt* p = s_pktHead; p; p = p->next) if (p->channel == channel) { if (Waits(p)) break; if (size) *size = p->len; LocalUnlock(); return true; }
    LocalUnlock(); if (size) *size = 0; return false;
}
static bool TC Net_Read(Proxy*, void* dest, uint32_t cap, uint32_t* size, SteamId* remote, int channel) { TRACE("Net_Read");
    Lock(); LocalLock(); Drain(); Unlock();
    Pkt* prev = nullptr; for (Pkt* p = s_pktHead; p; prev = p, p = p->next) if (p->channel == channel) {
        if (Waits(p)) break;               // later packets on this channel wait behind it
        uint32_t n = p->len < cap ? p->len : cap; if (dest) memcpy(dest, p->data, n); if (size) *size = n; if (remote) *remote = p->from;
#ifdef DIAG
        if (channel < 3 || NetInteresting(p->data, p->len)) { static int rn; if (rn++ < 600) { char h[200]; int k = 0; for (uint32_t i = 0; i < p->len && i < 48 && k < 190; i++) k += snprintf(h + k, sizeof h - k, "%02x", p->data[i]);
            Log("net read ch%d %u B from %d: %s", channel, p->len, PlayerOf(p->from), h); } }
        if (channel >= 0 && channel < 8) InterlockedIncrement(&s_readN[channel]);
        if (p->len > cap) Log("net: a %u-byte packet on channel %d read into %u bytes", p->len, channel, cap);
#endif
        if (prev) prev->next = p->next; else s_pktHead = p->next; if (s_pktTail == p) s_pktTail = prev; s_pktCount--; free(p);
        LocalUnlock(); return true; }
    LocalUnlock(); return false;
}
static bool TC Net_Accept(Proxy*, uint32_t lo, uint32_t hi) { TRACE("Net_Accept"); NLOG("net: session with player %d accepted", PlayerOf(Make(lo, hi))); return PlayerOf(Make(lo, hi)) != 0; }
static bool TC Net_Close(Proxy*, uint32_t lo, uint32_t hi) { TRACE("Net_Close"); int p = PlayerOf(Make(lo, hi)); if (p) s_reqSent[p] = false; NLOG("net: session with player %d closed", p); return p != 0; }
static bool TC Net_CloseChannel(Proxy*, uint32_t lo, uint32_t hi, int) { TRACE("Net_CloseChannel"); return PlayerOf(Make(lo, hi)) != 0; }
static bool TC Net_State(Proxy*, uint32_t lo, uint32_t hi, P2PSessionState_t* st) { TRACE("Net_State");
    int p = PlayerOf(Make(lo, hi)); bool alive = p && s_hub->pid[p];
    if (st) { memset(st, 0, sizeof *st); st->active = alive; st->ip = 0x7f000001; } return alive;
}
static bool TC Net_Relay(Proxy*, int) { TRACE("Net_Relay"); return true; }
static uint32_t TC Net_Zero0(Proxy*) { TRACE("Net_Zero0"); return 0; }
static void* s_netVt[22];

// ------------------------------------------------------------ ISteamMatchmaking009, answered locally
static int TC MM_FavCount(Proxy*) { TRACE("MM_FavCount"); return 0; }
static bool TC MM_FavGet(Proxy*, int, void*, void*, void*, void*, void*, void*) { TRACE("MM_FavGet"); return false; }
static int TC MM_FavAdd(Proxy*, int, int, int, int, int, int) { TRACE("MM_FavAdd"); return 0; }
static bool TC MM_FavRemove(Proxy*, int, int, int, int, int) { TRACE("MM_FavRemove"); return false; }
struct Filter { char key[64], val[256]; int cmp; };
static Filter s_filt[8]; static int s_nFilt; static SteamId s_found[kLobbies]; static int s_nFound;
static SteamId TC MM_RequestList(Proxy*) { TRACE("MM_RequestList");
    SteamId h = NewCall(); LobbyMatchList_t r = {}; s_nFound = 0;
    Lock();
    for (auto& l : s_hub->lobby) {
        if (!l.id || IsMember(&l, MyId()) || !l.joinable || l.type == 0) continue;
        bool ok = true; for (int f = 0; f < s_nFilt && ok; f++) { const char* v = ""; for (int i = 0; i < l.nData; i++) if (!strcmp(l.data[i].key, s_filt[f].key)) v = l.data[i].val;
            ok = s_filt[f].cmp != 0 || !strcmp(v, s_filt[f].val); }
        if (ok) s_found[s_nFound++] = l.id;
    }
    Unlock(); s_nFilt = 0; r.count = s_nFound; Result(h, &r, sizeof r); NLOG("net: lobby list: %d found", s_nFound); return h;
}
static void TC MM_StrFilter(Proxy*, const char* k, const char* v, int cmp) { TRACE("MM_StrFilter"); if (s_nFilt < 8 && k && v) { strncpy(s_filt[s_nFilt].key, k, 63); strncpy(s_filt[s_nFilt].val, v, 255); s_filt[s_nFilt].cmp = cmp; s_nFilt++; } }
static void TC MM_NumFilter(Proxy*, const char*, int, int) { TRACE("MM_NumFilter");}
static void TC MM_NearFilter(Proxy*, const char*, int) { TRACE("MM_NearFilter");}
static void TC MM_SlotsFilter(Proxy*, int) { TRACE("MM_SlotsFilter");}
static void TC MM_DistFilter(Proxy*, int) { TRACE("MM_DistFilter");}
static void TC MM_CountFilter(Proxy*, int) { TRACE("MM_CountFilter");}
static void TC MM_CompatFilter(Proxy*, uint32_t, uint32_t) { TRACE("MM_CompatFilter");}
static SteamId* TC MM_ByIndex(Proxy*, SteamId* ret, int i) { TRACE("MM_ByIndex"); *ret = i >= 0 && i < s_nFound ? s_found[i] : 0; return ret; }
static bool s_madeOwn;
bool SplitNetMadeOwnLobby() { return s_madeOwn; }
static SteamId TC MM_Create(Proxy*, int type, int max) { s_madeOwn = true; TRACE("MM_Create");
    SteamId h = NewCall(); LobbyCreated_t r = {}; r.result = 2;
    Lock();
    for (auto& l : s_hub->lobby) if (!l.id) {
        memset(&l, 0, sizeof l); l.id = kLobbyBase + (SteamId)(uint32_t)InterlockedIncrement(&s_hub->nextLobby); l.owner = MyId(); l.type = type; l.joinable = 1;
        l.limit = max > 0 && max <= 4 ? max : 4; l.members[0] = MyId(); l.nMembers = 1; r.result = 1; r.lobby = l.id; break; }
    Unlock(); Result(h, &r, sizeof r); NLOG("net: lobby %llx made (type %d, %d players)", (unsigned long long)r.lobby, type, max); return h;
}
static SteamId TC MM_Join(Proxy*, uint32_t lo, uint32_t hi) { TRACE("MM_Join");
    SteamId h = NewCall(), id = Make(lo, hi); LobbyEnter_t r = {}; r.lobby = id; r.response = 2;
    Lock();
    if (Lobby* l = FindLobby(id)) {
        if (IsMember(l, MyId())) r.response = 1;
        else if (!l->joinable) r.response = 3;
        else if (l->nMembers >= l->limit || l->nMembers >= 4) r.response = 4;
        else { l->members[l->nMembers++] = MyId(); r.response = 1; ChatUpdate(l, MyId(), MyId(), 1, Me()); }
    }
    Unlock(); Result(h, &r, sizeof r); NLOG("net: join lobby %llx -> %u", (unsigned long long)id, r.response); return h;
}
static void TC MM_Leave(Proxy*, uint32_t lo, uint32_t hi) { TRACE("MM_Leave"); Lock(); if (Lobby* l = FindLobby(Make(lo, hi))) RemoveMember(l, MyId(), 2); Unlock(); NLOG("net: left lobby %llx", (unsigned long long)Make(lo, hi)); }
static bool TC MM_Invite(Proxy*, uint32_t lo, uint32_t hi, uint32_t ulo, uint32_t uhi) { TRACE("MM_Invite");
    int to = PlayerOf(Make(ulo, uhi)); if (!to) return false;
    JoinRequested_t j = { Make(lo, hi), MyId() }; Lock(); Post(to, CB_JoinRequested, &j, sizeof j); Unlock(); NLOG("net: invited player %d", to); return true;
}
static int TC MM_NumMembers(Proxy*, uint32_t lo, uint32_t hi) { TRACE("MM_NumMembers"); Lock(); Lobby* l = FindLobby(Make(lo, hi)); int n = l ? l->nMembers : 0; Unlock(); return n; }
static SteamId* TC MM_Member(Proxy*, SteamId* ret, uint32_t lo, uint32_t hi, int i) { TRACE("MM_Member"); Lock(); Lobby* l = FindLobby(Make(lo, hi)); *ret = l && i >= 0 && i < l->nMembers ? l->members[i] : 0; Unlock(); return ret; }
static char s_ret[8][4096]; static LONG s_retAt;    // returned strings stay valid for a while, as Steam's do
static const char* Keep(const char* v) { char* b = s_ret[InterlockedIncrement(&s_retAt) & 7]; strncpy(b, v ? v : "", 4095); b[4095] = 0; return b; }
static const char* TC MM_GetData(Proxy*, uint32_t lo, uint32_t hi, const char* key) { TRACE("MM_GetData");
    const char* v = ""; Lock(); Lobby* lf = FindLobby(Make(lo, hi)); if (Lobby* l = lf) for (int i = 0; i < l->nData && key; i++) if (!strcmp(l->data[i].key, key)) v = l->data[i].val;
    if (!lf) NLOG("net: get lobby data from unknown lobby %llx", (unsigned long long)Make(lo, hi));
    const char* r = Keep(v); Unlock(); NLOG("net: get lobby data %s = '%.150s'", key ? key : "?", r); return r;
}
static bool TC MM_SetData(Proxy*, uint32_t lo, uint32_t hi, const char* key, const char* val) { TRACE("MM_SetData");
    if (!key || !val) return false; bool ok = false; Lock();
    if (Lobby* l = FindLobby(Make(lo, hi))) if (l->owner == MyId()) {
        int k = -1; for (int i = 0; i < l->nData; i++) if (!strcmp(l->data[i].key, key)) k = i;
        if (k < 0 && l->nData < kData) { k = l->nData++; strncpy(l->data[k].key, key, 63); }
        if (k >= 0) { strncpy(l->data[k].val, val, sizeof l->data[k].val - 1); ok = true; DataUpdate(l, l->id); } }
    NLOG("net: set lobby data %s = '%.150s' (%d, %u chars)", key, val, ok, (unsigned)strlen(val));
    Unlock(); return ok;
}
static int TC MM_DataCount(Proxy*, uint32_t lo, uint32_t hi) { TRACE("MM_DataCount"); Lock(); Lobby* l = FindLobby(Make(lo, hi)); int n = l ? l->nData : 0; Unlock(); return n; }
static bool TC MM_DataByIndex(Proxy*, uint32_t lo, uint32_t hi, int i, char* k, int ck, char* v, int cv) { TRACE("MM_DataByIndex");
    bool ok = false; Lock(); if (Lobby* l = FindLobby(Make(lo, hi))) if (i >= 0 && i < l->nData) {
        if (k && ck > 0) { strncpy(k, l->data[i].key, ck - 1); k[ck - 1] = 0; } if (v && cv > 0) { strncpy(v, l->data[i].val, cv - 1); v[cv - 1] = 0; } ok = true; }
    Unlock(); return ok;
}
static bool TC MM_DeleteData(Proxy*, uint32_t lo, uint32_t hi, const char* key) { TRACE("MM_DeleteData");
    bool ok = false; Lock(); if (Lobby* l = FindLobby(Make(lo, hi))) for (int i = 0; i < l->nData && key; i++) if (!strcmp(l->data[i].key, key)) { l->data[i] = l->data[--l->nData]; ok = true; DataUpdate(l, l->id); break; }
    Unlock(); return ok;
}
static const char* TC MM_GetMemberData(Proxy*, uint32_t lo, uint32_t hi, uint32_t ulo, uint32_t uhi, const char* key) { TRACE("MM_GetMemberData");
    const char* v = ""; SteamId u = Make(ulo, uhi); Lock(); if (Lobby* l = FindLobby(Make(lo, hi))) for (int i = 0; i < l->nMData && key; i++) if (l->mdata[i].member == u && !strcmp(l->mdata[i].key, key)) v = l->mdata[i].val;
    const char* r = Keep(v); Unlock(); return r;
}
static void TC MM_SetMemberData(Proxy*, uint32_t lo, uint32_t hi, const char* key, const char* val) { TRACE("MM_SetMemberData");
    if (!key || !val) return; Lock();
    if (Lobby* l = FindLobby(Make(lo, hi))) { int k = -1; for (int i = 0; i < l->nMData; i++) if (l->mdata[i].member == MyId() && !strcmp(l->mdata[i].key, key)) k = i;
        if (k < 0 && l->nMData < kMData) { k = l->nMData++; l->mdata[k].member = MyId(); strncpy(l->mdata[k].key, key, 63); }
        if (k >= 0) { strncpy(l->mdata[k].val, val, sizeof l->mdata[k].val - 1); DataUpdate(l, MyId()); } }
    Unlock();
}
static bool TC MM_ChatMsg(Proxy*, uint32_t, uint32_t, const void*, int) { TRACE("MM_ChatMsg"); return true; }
static int TC MM_ChatEntry(Proxy*, uint32_t, uint32_t, int, SteamId*, void*, int, int*) { TRACE("MM_ChatEntry"); return 0; }
static bool TC MM_RequestData(Proxy*, uint32_t lo, uint32_t hi) { TRACE("MM_RequestData");
    SteamId id = Make(lo, hi); Lock(); bool ok = FindLobby(id) != nullptr;
    if (ok) { LobbyDataUpdate_t u = {}; u.lobby = id; u.member = id; u.success = 1; Post(Me(), CB_LobbyData, &u, sizeof u); }
    Unlock(); return ok;
}
static void TC MM_SetServer(Proxy*, uint32_t lo, uint32_t hi, uint32_t ip, uint32_t port, uint32_t slo, uint32_t shi) { TRACE("MM_SetServer"); Lock(); if (Lobby* l = FindLobby(Make(lo, hi))) { l->serverIp = ip; l->serverPort = port; l->server = Make(slo, shi); DataUpdate(l, l->id); } Unlock(); }
static bool TC MM_GetServer(Proxy*, uint32_t lo, uint32_t hi, uint32_t* ip, uint16_t* port, SteamId* server) { TRACE("MM_GetServer");
    bool ok = false; Lock(); if (Lobby* l = FindLobby(Make(lo, hi))) if (l->serverIp || l->server) { if (ip) *ip = l->serverIp; if (port) *port = (uint16_t)l->serverPort; if (server) *server = l->server; ok = true; }
    Unlock(); return ok;
}
static bool TC MM_SetLimit(Proxy*, uint32_t lo, uint32_t hi, int n) { TRACE("MM_SetLimit"); Lock(); Lobby* l = FindLobby(Make(lo, hi)); if (l) l->limit = n; Unlock(); return l != nullptr; }
static int TC MM_GetLimit(Proxy*, uint32_t lo, uint32_t hi) { TRACE("MM_GetLimit"); Lock(); Lobby* l = FindLobby(Make(lo, hi)); int n = l ? l->limit : 0; Unlock(); return n; }
static bool TC MM_SetType(Proxy*, uint32_t lo, uint32_t hi, int t) { TRACE("MM_SetType"); Lock(); Lobby* l = FindLobby(Make(lo, hi)); if (l) l->type = t; Unlock(); NLOG("net: lobby type %d", t); return l != nullptr; }
static bool TC MM_SetJoinable(Proxy*, uint32_t lo, uint32_t hi, int j) { TRACE("MM_SetJoinable"); Lock(); Lobby* l = FindLobby(Make(lo, hi)); if (l) l->joinable = (j & 0xff) != 0; Unlock(); NLOG("net: lobby joinable %d", j & 0xff); return l != nullptr; }
static SteamId* TC MM_Owner(Proxy*, SteamId* ret, uint32_t lo, uint32_t hi) { TRACE("MM_Owner"); Lock(); Lobby* l = FindLobby(Make(lo, hi)); *ret = l ? l->owner : 0; Unlock(); return ret; }
static bool TC MM_SetOwner(Proxy*, uint32_t lo, uint32_t hi, uint32_t ulo, uint32_t uhi) { TRACE("MM_SetOwner");
    bool ok = false; Lock(); if (Lobby* l = FindLobby(Make(lo, hi))) if (l->owner == MyId() && IsMember(l, Make(ulo, uhi))) { l->owner = Make(ulo, uhi); ok = true; DataUpdate(l, l->id); }
    Unlock(); return ok;
}
static bool TC MM_SetLinked(Proxy*, uint32_t, uint32_t, uint32_t, uint32_t) { TRACE("MM_SetLinked"); return false; }
static void* s_mmVt[38] = {
    (void*)MM_FavCount, (void*)MM_FavGet, (void*)MM_FavAdd, (void*)MM_FavRemove, (void*)MM_RequestList, (void*)MM_StrFilter, (void*)MM_NumFilter, (void*)MM_NearFilter,
    (void*)MM_SlotsFilter, (void*)MM_DistFilter, (void*)MM_CountFilter, (void*)MM_CompatFilter, (void*)MM_ByIndex, (void*)MM_Create, (void*)MM_Join, (void*)MM_Leave,
    (void*)MM_Invite, (void*)MM_NumMembers, (void*)MM_Member, (void*)MM_GetData, (void*)MM_SetData, (void*)MM_DataCount, (void*)MM_DataByIndex, (void*)MM_DeleteData,
    (void*)MM_GetMemberData, (void*)MM_SetMemberData, (void*)MM_ChatMsg, (void*)MM_ChatEntry, (void*)MM_RequestData, (void*)MM_SetServer, (void*)MM_GetServer, (void*)MM_SetLimit,
    (void*)MM_GetLimit, (void*)MM_SetType, (void*)MM_SetJoinable, (void*)MM_Owner, (void*)MM_SetOwner, (void*)MM_SetLinked };

// ------------------------------------------------------------ ISteamUser and ISteamFriends: Steam's own, except who this player is
static uint8_t* s_thunks;                // slot k: mov ecx,[ecx+4] / mov eax,[ecx] / jmp [eax+4k] (forward to the real interface)
static void* Thunk(int k) {
    if (!s_thunks) { s_thunks = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); if (!s_thunks) return nullptr;
        for (int i = 0; i < 128; i++) { uint8_t* t = s_thunks + i * 16; t[0] = 0x8b; t[1] = 0x49; t[2] = 0x04; t[3] = 0x8b; t[4] = 0x01; t[5] = 0xff; t[6] = 0xa0; *(int32_t*)(t + 7) = i * 4; } }
    return s_thunks + k * 16;
}
#ifdef DIAG
static bool s_testOffline;             // test builds: the game is told Steam is not signed in, as in Steam's offline mode
void SplitNetTestOffline(bool on) { s_testOffline = on; Log("net: Steam %s", on ? "reported offline (test)" : "reported as it is"); }
#else
static const bool s_testOffline = false;
#endif
static SteamId* TC User_SteamId(Proxy* p, SteamId* ret) { TRACE("User_SteamId");
    if (!s_on) { void** vt = *(void***)p->real; return ((SteamId*(TC*)(void*, SteamId*))vt[2])(p->real, ret); }
    *ret = MyId(); return ret;
}
// "Signed in to Steam?" Split screen never goes online, so it works the same when Steam is offline.
static bool TC User_LoggedOn(Proxy* p) { TRACE("User_LoggedOn");
    if (s_on) return true; if (s_testOffline) return false;
    void** vt = *(void***)p->real; return ((bool(TC*)(void*))vt[1])(p->real);
}
static const char* TC Friends_MyName(Proxy* p) { TRACE("Friends_MyName"); if (Me() == 1) { void** vt = *(void***)p->real; return ((const char*(TC*)(void*))vt[0])(p->real); } return Keep(s_hub->name[Me()]); }
static int TC Friends_Relation(Proxy* p, uint32_t lo, uint32_t hi) { TRACE("Friends_Relation"); if (PlayerOf(Make(lo, hi))) return 3; void** vt = *(void***)p->real; return ((int(TC*)(void*, uint32_t, uint32_t))vt[5])(p->real, lo, hi); }
static int TC Friends_State(Proxy* p, uint32_t lo, uint32_t hi) { TRACE("Friends_State"); if (PlayerOf(Make(lo, hi))) return 1; void** vt = *(void***)p->real; return ((int(TC*)(void*, uint32_t, uint32_t))vt[6])(p->real, lo, hi); }
static const char* TC Friends_Name(Proxy* p, uint32_t lo, uint32_t hi) { TRACE("Friends_Name");
    if (int n = PlayerOf(Make(lo, hi))) return Keep(s_hub->name[n]);
    void** vt = *(void***)p->real; return ((const char*(TC*)(void*, uint32_t, uint32_t))vt[7])(p->real, lo, hi);
}
static void* s_userVt[64]; static void* s_friendsVt[96];

// ------------------------------------------------------------ the game's Steam accessors
typedef void* (__cdecl* Acc_t)();
static Acc_t o_MM, o_Net, o_User, o_Friends;
static Proxy s_mm = { s_mmVt, nullptr }, s_net = { s_netVt, nullptr }, s_user = { s_userVt, nullptr }, s_friends = { s_friendsVt, nullptr };
static void* __cdecl Hook_MM() { void* r = o_MM ? o_MM() : nullptr; if (!s_on) return r; s_mm.real = r; return &s_mm; }
static void* __cdecl Hook_Net() { void* r = o_Net ? o_Net() : nullptr; if (!s_on) return r; s_net.real = r; return &s_net; }
static void* __cdecl Hook_User() { void* r = o_User ? o_User() : nullptr; if ((!s_on && !s_testOffline) || !r) return r; s_user.real = r; return &s_user; }
static void* __cdecl Hook_Friends() { void* r = o_Friends ? o_Friends() : nullptr; if (!s_on || !r) return r; s_friends.real = r; return &s_friends; }

// ------------------------------------------------------------ once per game loop (inside the game's SteamAPI_RunCallbacks)
static void Housekeeping() {             // copies that stopped answering leave the lobbies
    static DWORD last; DWORD now = GetTickCount(); if (now - last < 500) return; last = now;
    Lock(); s_hub->beat[Me()] = now;
    for (int p = 1; p <= 4; p++) if (p != Me() && s_hub->pid[p] && now - s_hub->beat[p] > 10000) {
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, s_hub->pid[p]); bool gone = !h || WaitForSingleObject(h, 0) == WAIT_OBJECT_0; if (h) CloseHandle(h);
        if (!gone) continue;
        Log("Split screen: player %d's copy has closed", p);
        for (auto& l : s_hub->lobby) if (l.id && IsMember(&l, PlayerId(p))) RemoveMember(&l, PlayerId(p), 4);
        P2PFail_t f = {}; f.remote = PlayerId(p); f.err = 4; for (int q = 1; q <= 4; q++) if (q != p) Post(q, CB_P2PFail, &f, sizeof f);
        s_hub->pid[p] = 0; s_hub->q[p].head = s_hub->q[p].tail = 0; s_hub->ring[p].head = s_hub->ring[p].tail = 0;
    }
    Unlock();
}
static void __cdecl Hook_RunCbs() {
    if (o_RunCbs) o_RunCbs();
    if (!s_hub) return;
    Housekeeping();
#ifdef DIAG
    if (s_on) NetStats();
#endif
    if (!s_on) return;
    // our own call results
    Pending done[16]; int nd = 0; void* who[16];
    LocalLock();
    for (int i = 0; i < s_nPend && nd < 16; ) {
        int k = -1; for (int j = 0; j < s_nCrs; j++) if (s_crs[j].h == s_pend[i].h) k = j;
        if (k < 0) { i++; continue; }
        done[nd] = s_pend[i]; who[nd] = s_crs[k].cb; nd++; s_crs[k] = s_crs[--s_nCrs]; s_pend[i] = s_pend[--s_nPend];
    }
    LocalUnlock();
    for (int i = 0; i < nd; i++) { void** vt = *(void***)who[i]; ((Run3_t)vt[0])(who[i], done[i].body, 0, (uint32_t)done[i].h, (uint32_t)(done[i].h >> 32)); NLOG("net: call result delivered"); }
    // callbacks other copies posted for this one
    Event evs[32]; int ne = 0;
    Lock(); Queue& q = s_hub->q[Me()]; while (q.tail != q.head && ne < 32) { evs[ne++] = q.ev[q.tail % kEvq]; q.tail++; } Unlock();
    for (int i = 0; i < ne; i++) Fire(evs[i].id, evs[i].body);
}

// ------------------------------------------------------------ split screen asks for these
SteamId SplitNetHostLobby() {                // the lobby player 1 owns, or 0
    if (!s_hub) return 0; SteamId r = 0; Lock(); for (auto& l : s_hub->lobby) if (l.id && l.owner == PlayerId(1) && l.joinable) { r = l.id; break; } Unlock(); return r;
}
bool SplitNetInLobby(SteamId lobby) { if (!s_hub || !lobby) return false; Lock(); Lobby* l = FindLobby(lobby); bool r = l && IsMember(l, MyId()); Unlock(); return r; }
void SplitNetAskToJoin(SteamId lobby) {      // as if this player accepted player 1's invitation in Steam
    if (!s_hub || !lobby) return; JoinRequested_t j = { lobby, PlayerId(1) }; Lock(); Post(Me(), CB_JoinRequested, &j, sizeof j); Unlock();
    Log("Split screen: player %d joins player 1's game", Me());
}
int SplitNetPlayers() { if (!s_hub) return 0; int n = 0; Lock(); for (int p = 1; p <= 4; p++) if (s_hub->pid[p]) n++; Unlock(); return n; }
void SplitNetSetWindow(HWND h) { if (s_hub) s_hub->hwnd[Me()] = (uint32_t)(uintptr_t)h; }
HWND SplitNetWindow(int p) { return s_hub && p >= 1 && p <= 4 && s_hub->pid[p] ? (HWND)(uintptr_t)s_hub->hwnd[p] : nullptr; }
bool SplitNetAlive(int p) { return s_hub && p >= 1 && p <= 4 && s_hub->pid[p]; }
void SplitNetSetDevice(int p, const char* d) { if (s_hub && p >= 1 && p <= 4) { Lock(); strncpy(s_hub->device[p], d ? d : "", 255); Unlock(); } }
bool SplitNetDevice(int p, char* out, size_t cap) { if (!s_hub || p < 1 || p > 4) return false; Lock(); strncpy(out, s_hub->device[p], cap - 1); out[cap - 1] = 0; Unlock(); return true; }
SplitIn* SplitNetInput(int p) { return s_hub && p >= 1 && p <= 4 ? &s_hub->in[p] : nullptr; }
void SplitNetSetMode(LONG m) { if (s_hub) InterlockedExchange(&s_hub->mode, m); }
LONG SplitNetMode() { return s_hub ? s_hub->mode : 0; }
void SplitNetSetPlayers(int n) { if (s_hub) InterlockedExchange(&s_hub->players, n); }
int SplitNetPlayerCount() { return s_hub ? s_hub->players : 0; }
void SplitNetLeave() { if (!s_hub) return; Lock(); s_hub->pid[Me()] = 0; for (auto& l : s_hub->lobby) if (l.id && IsMember(&l, MyId())) RemoveMember(&l, MyId(), 2); Unlock(); }

void InstallSplitNet(HMODULE exe) {
    if (!s_csInit) { InitializeCriticalSection(&s_cs); s_csInit = true; }
    for (int i = 0; i < 22; i++) s_netVt[i] = (void*)Net_Zero0;
    s_netVt[0] = (void*)Net_Send; s_netVt[1] = (void*)Net_Available; s_netVt[2] = (void*)Net_Read; s_netVt[3] = (void*)Net_Accept; s_netVt[4] = (void*)Net_Close;
    s_netVt[5] = (void*)Net_CloseChannel; s_netVt[6] = (void*)Net_State; s_netVt[7] = (void*)Net_Relay;
    // Net_Zero0 is right only for calls without arguments; the socket calls (8-21) are never used by the game.
    for (int i = 0; i < 64; i++) s_userVt[i] = Thunk(i);
    for (int i = 0; i < 96; i++) s_friendsVt[i] = Thunk(i);
    s_userVt[1] = (void*)User_LoggedOn; s_userVt[2] = (void*)User_SteamId;
    s_friendsVt[0] = (void*)Friends_MyName; s_friendsVt[5] = (void*)Friends_Relation; s_friendsVt[6] = (void*)Friends_State; s_friendsVt[7] = (void*)Friends_Name;
    bool ok = HookImport(exe, "steam_api.dll", "SteamMatchmaking", (void*)Hook_MM, (void**)&o_MM)
            & HookImport(exe, "steam_api.dll", "SteamNetworking", (void*)Hook_Net, (void**)&o_Net)
            & HookImport(exe, "steam_api.dll", "SteamUser", (void*)Hook_User, (void**)&o_User)
            & HookImport(exe, "steam_api.dll", "SteamFriends", (void*)Hook_Friends, (void**)&o_Friends)
            & HookImport(exe, "steam_api.dll", "SteamAPI_RegisterCallback", (void*)Hook_RegCb, (void**)&o_RegCb)
            & HookImport(exe, "steam_api.dll", "SteamAPI_UnregisterCallback", (void*)Hook_UnregCb, (void**)&o_UnregCb)
            & HookImport(exe, "steam_api.dll", "SteamAPI_RegisterCallResult", (void*)Hook_RegCr, (void**)&o_RegCr)
            & HookImport(exe, "steam_api.dll", "SteamAPI_UnregisterCallResult", (void*)Hook_UnregCr, (void**)&o_UnregCr)
            & HookImport(exe, "steam_api.dll", "SteamAPI_RunCallbacks", (void*)Hook_RunCbs, (void**)&o_RunCbs);
    if (!ok) Log("Split screen link: some of the game's Steam calls could not be hooked");
}

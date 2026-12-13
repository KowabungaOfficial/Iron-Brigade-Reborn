// What the game's Steam lobby and connection calls exchange, shared by split screen (splitnet.cpp) and online play
// (online.cpp), which both answer those calls themselves.
#pragma once
#include <stdint.h>

#define TC __attribute__((thiscall))
typedef uint64_t SteamId;
static inline SteamId MakeId(uint32_t lo, uint32_t hi) { return (SteamId)hi << 32 | lo; }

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
// EChatMemberStateChange
enum { kChatEntered = 1, kChatLeft = 2, kChatDisconnected = 4 };
// EChatRoomEnterResponse
enum { kEnterOk = 1, kEnterGone = 2, kEnterNotAllowed = 3, kEnterFull = 4, kEnterError = 5 };

struct Proxy { void** vt; void* real; };    // an interface the game gets in place of Steam's

// splitnet.cpp: the callbacks and call results the game registered (both users answer through these)
SteamId NetNewCall();                             // a call handle of our own
void NetResult(SteamId call, const void* body, int size);   // its result, delivered on the game's thread
void NetFire(int id, void* body);                 // a callback, on the game's thread only
const char* NetKeep(const char* s);               // a returned string that stays valid for a while
void* NetThunk(int slot);                         // a vtable entry that forwards to the real interface's same slot

// online.cpp
bool OnlineActive();                              // lobbies and connections go through the mod's own network
void* OnlineProxy(int which, void* real);         // 0 matchmaking, 1 networking, 2 user, 3 friends
void OnlinePump();                                // the game's thread, once per loop

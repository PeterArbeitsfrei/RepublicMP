// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\peer_silence.cpp /link /OPT:REF
// peer_silence.exe
// Run the session thread's real timeout checks with a packet arriving just
// after its clock sample. No wall-clock sleeps or real sockets.
#define NOMINMAX
#include "../lockstep/lockstep_net.h"
static ULONGLONG nowMs = 30000;
static bool receiveDuringCheck;
static ULONGLONG SampleClock();
#define GetTickCount64() SampleClock()
#include "../lockstep/lockstep_net.cpp"
#undef GetTickCount64

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static ULONGLONG SampleClock()
{
    ULONGLONG sample = nowMs;
    if (receiveDuringCheck) {
        receiveDuringCheck = false;
        g_peers[0].lastReceived = ++nowMs;
    }
    return sample;
}

static std::vector<NetLink> closed;
void NetworkShutdown(NetLink link) { closed.push_back(link); }
void Logf(const char*, ...) {}

int main()
{
    // On a client a bogus silence reading ends the whole session.
    g_peerSlots = 1;
    g_peers[0].sock = 1;
    g_peers[0].connected = true;
    g_peers[0].lastReceived = nowMs - 500;
    receiveDuringCheck = true;
    ULONGLONG silence = LockstepNet_MsSinceReceived();
    if (silence) printf("silence on fresh packet: %llu ms\n", silence);
    CHECK(silence == 0);

    // On a host the same interleaving must not hide another peer's timeout,
    // or disconnect the active player. Precisely 20 seconds is still allowed.
    g_isHost = true;
    g_peerSlots = 3;
    g_peers[1].sock = 2;
    g_peers[1].connected = true;
    g_peers[1].lastReceived = nowMs - 20000;
    g_peers[2].sock = 3;
    g_peers[2].connected = true;
    g_peers[2].lastReceived = nowMs - 20001;
    receiveDuringCheck = true;
    CHECK(LockstepNet_DropSilent(20000) == 1);
    CHECK(closed == std::vector<NetLink>{3});
    CHECK(g_peers[0].connected && g_peers[1].connected && !g_peers[2].connected);
    CHECK(LockstepNet_MsSinceReceived() == 20001);
    CHECK(LockstepNet_DropSilent(20000) == 1);
    CHECK((closed == std::vector<NetLink>{3, 2}));
    CHECK(LockstepNet_DropSilent(20000) == 0);

    // With no new traffic the surviving connection can still time out.
    nowMs += 20002;
    CHECK(LockstepNet_MsSinceReceived() == 20002);
    CHECK(LockstepNet_DropSilent(20000) == 1);
    CHECK((closed == std::vector<NetLink>{3, 2, 1}));
    CHECK(LockstepNet_MsSinceReceived() == 0);
    return failures != 0;
}

// The timeout path must not send packets or invoke the game.
bool StateHash_BuildingRecords(std::vector<BuildingRecord>&) { abort(); }
bool StateHash_CitizenRecords(std::vector<CitizenRecord>&) { abort(); }
bool StateHash_VehicleRecords(std::vector<VehicleRecord>&) { abort(); }
bool StateHash_GetStorageTrace() { abort(); }
bool StateHash_StorageRecords(std::vector<StorageRecord>&) { abort(); }
const char* Profile_GetNick() { abort(); }
int Profile_GetInt(const char*, const char*, int) { abort(); }
void Profile_SetInt(const char*, const char*, int) { abort(); }
bool Determinism_SiteCounts(int, std::vector<DetSiteCount>&) { abort(); }
bool NetworkInit() { abort(); }
NetLink NetworkListen(unsigned short, int) { abort(); }
NetLink NetworkAcceptReady(NetLink, DWORD, DWORD) { abort(); }
void NetworkSetTimeouts(NetLink, DWORD) { abort(); }
void NetworkSetMessageLink(NetLink, DWORD) { abort(); }
void NetworkPeerAddress(NetLink, char*, size_t) { abort(); }
NetLink NetworkConnect(const char*, unsigned short, DWORD, DWORD, volatile bool*) { abort(); }
bool NetworkRecvExact(NetLink, void*, size_t) { abort(); }
void NetworkClose(NetLink) { abort(); }
WorkshopContent Workshop_Content() { abort(); }
bool Purchase_CollectTypeChecks(std::vector<unsigned>&) { abort(); }
bool Purchase_ReadTypeCheck(const void*, size_t, unsigned&) { abort(); }
bool SaveSync_GetDlcCheck() { abort(); }
void CitizenTrace_Dump(ULONGLONG, ULONGLONG) { abort(); }
void Determinism_DumpMoneyTrace(ULONGLONG) { abort(); }
void StateHash_VehicleHistoryLines(ULONGLONG, std::vector<std::string>&) { abort(); }
void Presence_Receive(int, int, const float*, const char*) { abort(); }
void Chat_Receive(int, const char*, const char*) { abort(); }
void Commands_SubmitRemote(int, int, const void*, size_t) { abort(); }
void Commands_Receive(int, int, ULONGLONG, const void*, size_t) { abort(); }
bool NetworkSendExact(NetLink, const void*, size_t) { abort(); }

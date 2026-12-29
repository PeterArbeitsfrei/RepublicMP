// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt in the project root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\resync_timer.cpp /link /OPT:REF
// resync_timer.exe
// Use the real comparison and packet paths, with no live game or sockets.
#define NOMINMAX
#include "../lockstep/lockstep_net.h"
static ULONGLONG nowMs = 1000;
static void (*onClockRead)() = nullptr;
static ULONGLONG TestClock()
{
    ULONGLONG now = nowMs;
    auto run = onClockRead;
    onClockRead = nullptr;
    if (run) run();
    return now;
}
#define GetTickCount64() TestClock()
#include "../lockstep/lockstep_net.cpp"
#include "../session/resync_timer.h"
#undef GetTickCount64

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<LsMessage> sent;
void Logf(const char*, ...) {}
void CitizenTrace_Dump(ULONGLONG, ULONGLONG) {}
void Determinism_DumpMoneyTrace(ULONGLONG) {}
void StateHash_VehicleHistoryLines(ULONGLONG, std::vector<std::string>&) {}
void Presence_Receive(int, int, const float*, const char*) {}
void Chat_Receive(int, const char*, const char*) {}
// Unused dependencies of the network module must never run in this test.
bool StateHash_BuildingRecords(std::vector<BuildingRecord>&) { abort(); }
bool StateHash_CitizenRecords(std::vector<CitizenRecord>&) { abort(); }
bool StateHash_VehicleRecords(std::vector<VehicleRecord>&) { abort(); }
bool StateHash_GetStorageTrace() { abort(); }
bool StateHash_StorageRecords(std::vector<StorageRecord>&) { abort(); }
const char* Profile_GetNick() { abort(); }
int Profile_GetInt(const char*, const char*, int) { abort(); }
void Profile_SetInt(const char*, const char*, int) { abort(); }
void Commands_SubmitRemote(int, int, const void*, size_t) { abort(); }
void Commands_Receive(int, int, ULONGLONG, const void*, size_t) { abort(); }
bool Determinism_SiteCounts(int, std::vector<DetSiteCount>&) { abort(); }
bool NetworkInit() { abort(); }
NetLink NetworkListen(unsigned short, int) { abort(); }
NetLink NetworkAcceptReady(NetLink, DWORD, DWORD) { abort(); }
void NetworkSetTimeouts(NetLink, DWORD) { abort(); }
void NetworkSetMessageLink(NetLink, DWORD) { abort(); }
void NetworkPeerAddress(NetLink, char*, size_t) { abort(); }
NetLink NetworkConnect(const char*, unsigned short, DWORD, DWORD, volatile bool*) { abort(); }
bool NetworkRecvExact(NetLink, void*, size_t) { abort(); }
void NetworkShutdown(NetLink) { abort(); }
void NetworkClose(NetLink) { abort(); }
WorkshopContent Workshop_Content() { abort(); }
bool SaveSync_GetDlcCheck() { abort(); }

bool NetworkSendExact(NetLink, const void* data, size_t size)
{
    auto h = (const LsHeader*)data;
    if (size < sizeof(*h) || h->size != size - sizeof(*h)) return false;
    sent.push_back({0, h->type, std::vector<BYTE>((const BYTE*)(h + 1), (const BYTE*)data + size)});
    return true;
}

static void Start(int players)
{
    ResetState();
    g_isHost = true;
    sent.clear();
    g_peerSlots = players;
    for (int i = 0; i < players; ++i) g_peers[i].connected = true;
}

static void Report(int player, ULONGLONG tick, bool differs)
{
    g_ownHashes[(tick / LOCKSTEP_HASH_TICKS) % LS_HASH_KEEP] = {tick, {}, true};
    LsHash other = {tick, {}};
    other.s.hashBuildings = differs ? 1 : 0;
    Compare(player, other);
}

int main()
{
    Locks();
    Start(1);
    Report(0, 60, true);
    CHECK(LockstepNet_Desync()[0] && sent.size() == 1);
    CHECK(ResyncTimer(60).remainingMs == 60000 && !ResyncTimer(60).due);
    CHECK(ResyncTimer(0).due && !ResyncTimer(-1).due);
    nowMs = 60999;
    CHECK(ResyncTimer(60).remainingMs == 1 && !ResyncTimer(60).due);
    Report(0, 120, false);
    nowMs = 61000;
    CHECK(!ResyncTimer(60).due && ResyncTimer(60).remainingMs == 0);
    CHECK(!ResyncTimer(0).due && ResyncTimer(-1).ShouldResync(true));
    CHECK(!LockstepNet_Desync()[0] && LockstepNet_LastMatchedTick() == 120);
    CHECK(sent.size() == 2 && sent.back().type == LS_DESYNC && sent.back().data.empty());
    Report(0, 180, true);
    CHECK(strstr(LockstepNet_Desync(), "tick 180") && sent.size() == 3);
    CHECK(!ResyncTimer(60).due && ResyncTimer(60).remainingMs == 60000);
    if (sent.size() == 3) {
        Dispatch(sent[1]); // a client cannot clear the host's pending report
        CHECK(LockstepNet_Desync()[0]);
    }

    Start(2);
    Report(0, 60, true);
    Report(1, 60, true);
    Report(0, 120, false);
    CHECK(LockstepNet_Desync()[0]);
    Report(1, 120, true);
    Report(1, 180, false);
    CHECK(LockstepNet_Desync()[0] && sent.size() == 2);
    Report(0, 180, false);
    CHECK(!LockstepNet_Desync()[0] && sent.size() == 4);
    Report(1, 120, true); // Late duplicate.
    CHECK(!LockstepNet_Desync()[0]);

    Start(1);
    Report(0, 60, true);
    nowMs += 30000;
    Report(0, 120, true);
    nowMs += 30000;
    Report(0, 180, true);
    CHECK(LockstepNet_Desync()[0] && sent.size() == 1);
    CHECK(ResyncTimer(60).ShouldResync(false) && !ResyncTimer(-1).ShouldResync(false));
    Start(2);
    Report(0, 60, true);
    Report(1, 120, false);
    CHECK(ResyncTimer(0).due);
    g_peers[0].connected = false;
    LockstepNet_Poll();
    CHECK(!LockstepNet_Desync()[0]);
    Report(0, 180, true);
    CHECK(!ResyncTimer(0).due);

    // A new difference between monitor polls gets its own full delay.
    Start(1);
    Report(0, 60, true);
    CHECK(!ResyncTimer(60).due);
    nowMs += 59990;
    Report(0, 120, false);
    Report(0, 180, true);
    nowMs += 10;
    CHECK(!ResyncTimer(60).due && ResyncTimer(60).remainingMs == 59990);
    if (sent.size() == 3) {
        g_isHost = false;
        SetDesync("");
        Dispatch(sent[0]);
        CHECK(LockstepNet_Desync()[0]);
        Dispatch(sent[1]);
        CHECK(!LockstepNet_Desync()[0]);
        Dispatch(sent[2]);
        CHECK(strstr(LockstepNet_Desync(), "tick 180"));
    } else CHECK(false);
    // A comparison can finish while the monitor samples the clock.
    Start(1);
    Report(0, 60, true);
    nowMs += 60000;
    onClockRead = [] { Report(0, 120, false); };
    CHECK(!ResyncTimer(60).due);
    onClockRead = [] { ++nowMs; Report(0, 180, true); };
    CHECK(ResyncTimer(60).remainingMs == 60000);
    if (!failures) puts("Resync timer checks passed.");
    return failures ? 1 : 0;
}

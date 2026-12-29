// SPDX-License-Identifier: GPL-3.0-only
// In a VS x64 Native Tools prompt at the project root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\speed_requests.cpp /link /OPT:REF
// speed_requests.exe
// Drive the production message queue and host poll without a game or sockets.
#define NOMINMAX
#include "../lockstep/lockstep_net.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
void Logf(const char*, ...) {}
// Calls outside the speed path are unexpected.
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
void NetworkShutdown(NetLink) { abort(); }
void NetworkClose(NetLink) { abort(); }
WorkshopContent Workshop_Content() { abort(); }
bool SaveSync_GetDlcCheck() { abort(); }
void CitizenTrace_Dump(ULONGLONG, ULONGLONG) { abort(); }
void Determinism_DumpMoneyTrace(ULONGLONG) { abort(); }
void StateHash_VehicleHistoryLines(ULONGLONG, std::vector<std::string>&) { abort(); }
void Presence_Receive(int, int, const float*, const char*) { abort(); }
void Chat_Receive(int, const char*, const char*) { abort(); }
void Commands_SubmitRemote(int, int, const void*, size_t) { abort(); }
void Commands_Receive(int, int, ULONGLONG, const void*, size_t) { abort(); }

static std::vector<int> sent;
bool NetworkSendExact(NetLink, const void* data, size_t size)
{
    const auto* header = (const LsHeader*)data;
    if (size != sizeof(*header) + sizeof(int) || header->type != LS_SPEED || header->size != sizeof(int)) abort();
    int speed;
    memcpy(&speed, header + 1, sizeof(speed));
    sent.push_back(speed);
    return true;
}

static void Start(int players)
{
    ResetState();
    g_isHost = true;
    g_peerSlots = players;
    for (int i = 0; i < players; ++i) g_peers[i].connected = true;
}

static void Request(int player, int speed)
{
    LsMessage msg = { player, LS_SPEED, std::vector<BYTE>(sizeof(speed)) };
    memcpy(msg.data.data(), &speed, sizeof(speed));
    Dispatch(msg);
}

int main()
{
    Locks();
    // Both messages arrive in a single host frame. A click is consumed once,
    // whereas a boost stays active until release, in either arrival order.
    Start(1);
    Request(0, 2);
    Request(0, 12);
    LockstepNet_Poll();
    CHECK(LockstepNet_TakeSpeedRequest() == 2);
    CHECK(LockstepNet_TakeSpeedRequest() == 0);
    LockstepNet_Poll();
    CHECK(LockstepNet_RemoteBoost() == 2);

    Request(0, 1);
    Request(0, 10);
    LockstepNet_Poll();
    CHECK(LockstepNet_TakeSpeedRequest() == 1);
    CHECK(LockstepNet_RemoteBoost() == 0);
    Request(0, 11);
    Request(0, 2);
    LockstepNet_Poll();
    CHECK(LockstepNet_TakeSpeedRequest() == 2);
    CHECK(LockstepNet_RemoteBoost() == 1);
    Request(0, 10);
    Request(0, 1);
    LockstepNet_Poll();
    CHECK(LockstepNet_TakeSpeedRequest() == 1);
    CHECK(LockstepNet_RemoteBoost() == 0);

    // The last speed click wins, but one player's boost does not cancel
    // another's. Disconnecting with a key down immediately drops that boost.
    Start(2);
    Request(0, 1);
    Request(0, 12);
    Request(1, 2);
    Request(1, 11);
    LockstepNet_Poll();
    CHECK(LockstepNet_TakeSpeedRequest() == 2);
    CHECK(LockstepNet_RemoteBoost() == 2);
    Request(1, 10);
    LockstepNet_Poll();
    CHECK(LockstepNet_TakeSpeedRequest() == 0);
    CHECK(LockstepNet_RemoteBoost() == 2);
    Request(1, 11);
    LockstepNet_Poll();
    Request(0, 1); // queued before player 0 left, polled afterwards
    g_peers[0].connected = false;
    CHECK(LockstepNet_RemoteBoost() == 1);
    Request(1, 10);
    LockstepNet_Poll();
    CHECK(LockstepNet_TakeSpeedRequest() == 0);
    CHECK(LockstepNet_RemoteBoost() == 0);

    Request(1, 12);
    Request(1, 2);
    LockstepNet_Poll();
    Start(2); // a new session reuses the same slots
    CHECK(LockstepNet_RemoteBoost() == 0);
    CHECK(LockstepNet_TakeSpeedRequest() == 0);

    // A key held across join reaches the host once the player is ready.
    for (int session = 0; session < 2; ++session) {
        ResetState();
        g_isHost = false;
        sent.clear();
        LockstepNet_UpdateBoost(2);
        CHECK(sent.empty());
        g_peerSlots = 1;
        g_peers[0].connected = true;
        InterlockedExchange(&g_commandsReady, 1);
        LockstepNet_UpdateBoost(2);
        LockstepNet_UpdateBoost(2);
        CHECK(sent == std::vector<int>{12});
    }
    LockstepNet_SendSpeed(1);
    LockstepNet_UpdateBoost(0);
    LockstepNet_UpdateBoost(0);
    CHECK((sent == std::vector<int>{12, 1, 10}));
    return failures != 0;
}

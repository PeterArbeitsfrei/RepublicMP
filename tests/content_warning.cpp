// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\content_warning.cpp /link /OPT:REF
// content_warning.exe
// Exercise the real join, admission and dispatch using in-memory messages.
#define NOMINMAX
#include "../lockstep/lockstep_net.h"
#define CreateThread(...) nullptr
#include "../lockstep/lockstep_net.cpp"
#undef CreateThread

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static WorkshopContent loaded;
static bool checkDlc, stop;
static std::vector<BYTE> wire;
static ULONGLONG traceTick;

bool NetworkInit() { return true; }
NetLink NetworkConnect(const char*, unsigned short, DWORD, DWORD, volatile bool*) { return 1; }
NetLink NetworkListen(unsigned short, int) { return 2; }
NetLink NetworkAcceptReady(NetLink, DWORD, DWORD) { stop = true; return 3; }
void NetworkSetTimeouts(NetLink, DWORD) {}
void NetworkSetMessageLink(NetLink, DWORD) {}
void NetworkPeerAddress(NetLink, char* ip, size_t) { ip[0] = 0; }
void NetworkClose(NetLink) {}
bool NetworkSendExact(NetLink, const void* data, size_t size)
{
    wire.insert(wire.end(), (const BYTE*)data, (const BYTE*)data + size);
    return true;
}
bool NetworkRecvExact(NetLink, void* data, size_t size)
{
    if (size > wire.size()) abort();
    memcpy(data, wire.data(), size);
    wire.erase(wire.begin(), wire.begin() + size);
    return true;
}
void Logf(const char*, ...) {}
const char* Profile_GetNick() { return "Guest"; }
WorkshopContent Workshop_Content() { return loaded; }
bool SaveSync_GetDlcCheck() { return checkDlc; }
void Determinism_DumpMoneyTrace(ULONGLONG tick) { traceTick = tick; }
void CitizenTrace_Dump(ULONGLONG, ULONGLONG) {}
void StateHash_VehicleHistoryLines(ULONGLONG, std::vector<std::string>&) { abort(); }
void Presence_Receive(int, int, const float*, const char*) { abort(); }
void Chat_Receive(int, const char*, const char*) { abort(); }
bool StateHash_BuildingRecords(std::vector<BuildingRecord>&) { abort(); }
bool StateHash_CitizenRecords(std::vector<CitizenRecord>&) { abort(); }
bool StateHash_VehicleRecords(std::vector<VehicleRecord>&) { abort(); }
bool StateHash_GetStorageTrace() { abort(); }
bool StateHash_StorageRecords(std::vector<StorageRecord>&) { abort(); }
int Profile_GetInt(const char*, const char*, int) { abort(); }
void Profile_SetInt(const char*, const char*, int) { abort(); }
void Commands_SubmitRemote(int, int, const void*, size_t) { abort(); }
void Commands_Receive(int, int, ULONGLONG, const void*, size_t) { abort(); }
bool Determinism_SiteCounts(int, std::vector<DetSiteCount>&) { abort(); }
void NetworkShutdown(NetLink) { abort(); }

// The same host and client use the actual greeting for this build.
static void Join(WorkshopContent guest, bool check, bool allowed, bool differs)
{
    ResetState();
    wire.clear();
    loaded = guest;
    CHECK(LockstepNet_Join("host", 1000, nullptr));
    ResetState();
    loaded = { 10, 1, 20, 2 };
    checkDlc = check;
    stop = false;
    int accepted = LockstepNet_HostAccept(1, 1000, &stop);
    CHECK(accepted == (int)allowed);
    CHECK(!LockstepNet_Desync()[0]);
    CHECK(!!LockstepNet_ContentWarning()[0] == (allowed && differs));
    if (allowed && differs) CHECK(strstr(LockstepNet_ContentWarning(), "Guest"));
    CHECK(!!LockstepNet_LastRefusal()[0] == !allowed);
    if (!differs) {
        CHECK(wire.empty());
        return;
    }
    LsHeader h;
    NetworkRecvExact(1, &h, sizeof(h));
    CHECK(h.type == LS_DESYNC && h.size == wire.size());
    LsMessage m = { 0, h.type, wire };
    ResetState();
    CHECK(!LockstepNet_ContentWarning()[0]);
    g_isHost = false;
    Dispatch(m);
    printf("check=%d allowed=%d client desync=[%s]\n", check, allowed, LockstepNet_Desync());
    if (!allowed) {
        CHECK(!LockstepNet_ContentWarning()[0]);
        CHECK(strstr(LockstepNet_Desync(), "content differs"));
        return;
    }
    CHECK(!LockstepNet_Desync()[0]);
    CHECK(strstr(LockstepNet_ContentWarning(), "Guest"));
    CHECK(!traceTick);
    const char report[] = "the games differ after tick 60: vehicles (Guest)";
    LsMessage actual = { 0, LS_DESYNC, std::vector<BYTE>(report, report + strlen(report)) };
    Dispatch(actual);
    CHECK(traceTick == 60 && !strcmp(LockstepNet_Desync(), report));
    CHECK(LockstepNet_ContentWarning()[0]);
    Dispatch(m);
    CHECK(!strcmp(LockstepNet_Desync(), report));
    LockstepNet_ForgetSession();
    CHECK(!LockstepNet_Desync()[0]);
    CHECK(!LockstepNet_ContentWarning()[0]);
    traceTick = 0;
}

int main()
{
    Locks();
    Join({ 12, 3, 22, 4 }, false, true, true); // different vehicles and menu, allowed
    Join({ 10, 1, 22, 4 }, true, true, true);  // menu alone only warns
    Join({ 10, 3, 20, 2 }, true, false, true); // different vehicle order, refused
    Join({ 10, 1, 20, 2 }, true, true, false);
    return failures != 0;
}

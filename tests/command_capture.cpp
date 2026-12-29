// SPDX-License-Identifier: GPL-3.0-only
// From the repository root in a VS x64 tools prompt:
// cl /nologo /std:c++20 /Icore tests\command_capture.cpp
// Runs the actual hook against a stand-in world. No hooks are installed.
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include "../world/local_builds.cpp"

static bool session, replay, step, networkReplay, demolition, bulldozer, areaRefused;
static int category = NET_CATEGORY_ROAD;
static int native, queued, kind;
static unsigned long long forwarded;

bool Commands_TakeLocal() { return session && !replay && !step; }
bool Commands_Applying() { return replay; }
bool Commands_ChecksHere() { return !session && areaRefused; }
bool Commands_PointRefusedHere(const float*) { return areaRefused; }
bool Commands_RefusedHere(int, const void*, size_t) { return areaRefused; }
void Commands_Submit(int k, const void*, size_t) { ++queued; kind = k; }
bool Networks_IsApplyingCommand() { return networkReplay; }
bool DemolishHook_InDemolish() { return demolition; }
int Networks_CategoryForManager(__int64, __int64) { return category; }
const NetCategoryInfo* Networks_GetCategoryInfo(int) {
    static const NetCategoryInfo info = {"ROAD", 0, true};
    return &info;
}
void Networks_ReadFootpathLinks(__int64, int, NetSegment&) {}
bool Networks_ReadDemolishHover(__int64, NetDemolishHover*) { return true; }
bool Networks_EdgeIdentity(__int64, __int64, int*, unsigned*) { return false; }
bool InputBlock_ButtonDown(const char*) { return false; }
bool SafeReadStr(const void*, char* s, size_t n) {
    strcpy_s(s, n, bulldozer ? "terrain_demolish" : "road");
    return true;
}
void Logf(const char*, ...) {}
// Unused dependencies of the other hooks in local_builds.cpp.
bool Buildings_IsApplyingCommand() { return false; }
bool SyncBlock_IsActive() { return false; }
bool InstallInlineHook(void*, void*, void**, const BYTE*, SIZE_T, const char*) { return false; }
BYTE* AllocNear(BYTE*, SIZE_T) { return nullptr; }
static void Native(__int64, unsigned __int64 p2, unsigned __int64, unsigned __int64,
                   unsigned, unsigned __int64, unsigned __int64) {
    ++native;
    forwarded = p2;
}

// The world and manager fields have the layout used by local_builds.cpp.
alignas(8) static BYTE image[0xA55000], manager[0x800], node[16];
static bool Run(int expectedNative, int expectedCommand, unsigned long long p2 = 0)
{
    native = queued = kind = 0;
    HookedRoadCommit((__int64)manager, p2, 0, 0, 0, 0, 0);
    return native == expectedNative && (!native || forwarded == p2) &&
           queued == (expectedCommand ? 1 : 0) && kind == expectedCommand;
}

#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)

int main()
{
    g_exeBase = image;
    g_exe = (HMODULE)image;
    g_origRoadCommit = Native;
    BYTE* world = image + UNIVERSAL_THIS_RVA;
    *(__int64*)(manager + MGR_START_NODE_OFFSET) = (__int64)node;
    *(__int64*)(manager + MGR_END_NODE_OFFSET) = (__int64)node;
    manager[MGR_VALID_OFFSET] = 1;
    CHECK(Run(1, 0));                  // ordinary play
    areaRefused = true;
    CHECK(Run(0, 0));                  // the host's area rule outside lockstep
    areaRefused = false;
    session = true;
    CHECK(Run(0, LS_CMD_SEGMENT));
    manager[MGR_VALID_OFFSET] = 0;
    CHECK(Run(0, 0));                  // a rejected command never falls through
    manager[MGR_VALID_OFFSET] = 1;
    CHECK(Run(1, 0, 1));               // not a tool commit
    replay = true;
    CHECK(Run(1, 0));
    replay = false;
    step = true;
    CHECK(Run(1, 0));
    step = false;
    networkReplay = true;
    CHECK(Run(1, 0));
    networkReplay = false;
    LocalBuilds_BeginBuildingPlacement();
    CHECK(Run(1, 0));                  // automatic access road
    LocalBuilds_EndBuildingPlacement();
    demolition = true;
    CHECK(Run(1, 0));                  // a building demolition's own side effect
    demolition = false;
    bulldozer = true;
    manager[MGR_UPG_GATE_OFFSET] = 1;
    CHECK(Run(0, LS_CMD_NET_DEMOLISH));
    CHECK(Run(0, 0));                  // still waiting for the same cut
    category = -1;
    CHECK(Run(0, 0));                  // an unsupported cut must not run on this PC alone
    demolition = true;
    CHECK(Run(1, 0));
    demolition = false;
    manager[MGR_UPG_GATE_OFFSET] = 0;
    CHECK(Run(1, 0));                  // bulldozer, no piece picked
    bulldozer = false;
    CHECK(Run(1, 0));                  // scratch manager outside the world's table
    *(int*)(world + 0x14034) = 2;
    *(__int64*)(world + 0x14038 + 0x50) = (__int64)manager;
    for (int i = 0; i < 25; ++i)
        CHECK(Run(0, 0));              // a real network, even past the log cap
    manager[MGR_VALID_OFFSET] = 0;
    CHECK(Run(1, 0));                  // no valid route or upgrade
    manager[MGR_UPG_GATE_OFFSET] = 1;
    CHECK(Run(0, 0));                  // upgrade with no category
    CHECK(Run(1, 0, 1));
    replay = true;
    CHECK(Run(1, 0));
    replay = false;
    LocalBuilds_BeginBuildingPlacement();
    CHECK(Run(1, 0));
    LocalBuilds_EndBuildingPlacement();
    session = false;
    CHECK(Run(1, 0));
    return 0;
}

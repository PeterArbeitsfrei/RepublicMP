// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt in the project root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\replay_reset.cpp /link /OPT:REF user32.lib
// replay_reset.exe
// Real boundary, host outbox and player replay with a controlled session worker.
// Stop the old implementation before it can access a discarded command.
#define NOMINMAX
#include <atomic>
#include <thread>
#include "../lockstep/commands.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); ++failures; } } while (0)
alignas(8) static BYTE image[0xA55000];
ConstructionReplay g_constructionReplay;
static HANDLE entered, stopping, stopped;
static std::atomic<bool> ready;
static bool interrupt, retry;
static int calls, sent, requests;

bool Buildings_ApplyPlacementCommand(const BuildingMsg& b)
{
    ++calls;
    CHECK(b.kind == BUILDING_PLACE && b.x == 125);
    if (retry) return g_constructionReplay.Fail();
    if (interrupt) {
        SetEvent(entered);
        CHECK(WaitForSingleObject(stopping, 5000) == WAIT_OBJECT_0);
        if (WaitForSingleObject(stopped, 100) != WAIT_TIMEOUT) {
            puts("Session reset returned while a placement was still running");
            fflush(stdout);
            ExitProcess(1);
        }
        CHECK(b.x == 125 && b.z == 137);
    }
    return true;
}

static void Queue(int role, float x)
{
    BuildingMsg m = {};
    m.kind = BUILDING_PLACE;
    m.x = x;
    m.z = 137;
    if (role == COMMANDS_PLAYER) Commands_Receive(LS_CMD_PLACE, 0, 8, &m, sizeof(m));
    else Commands_Submit(LS_CMD_PLACE, &m, sizeof(m));
}

static void CheckReset(int role)
{
    ResetEvent(entered);
    ResetEvent(stopping);
    ResetEvent(stopped);
    calls = sent = requests = 0;
    ready = true;
    Commands_SetSession(role);
    Queue(role, 125);
    Queue(role, 999); // must never run
    retry = true;
    CHECK(!Commands_Boundary(8));
    CHECK(Commands_Due(8) && calls == 1 && !sent);
    retry = false;
    interrupt = true;
    std::thread worker([] {
        if (WaitForSingleObject(entered, 5000) != WAIT_OBJECT_0) ExitProcess(2);
        // Closing the transport marks commands unavailable before EndSession.
        ready = false;
        SetEvent(stopping);
        Commands_SetSession(COMMANDS_OFF);
        SetEvent(stopped);
    });
    CHECK(!Commands_Boundary(8));
    CHECK(WaitForSingleObject(stopped, 5000) == WAIT_OBJECT_0);
    worker.join();
    CHECK(!Commands_Due(8) && !Commands_Capturing());
    CHECK(calls == 2 && !sent && !requests);

    interrupt = false;
    Commands_SetSession(role);
    ready = true;
    CHECK(!Commands_Due(8));
    Queue(role, 125);
    CHECK(Commands_Boundary(8));
    CHECK(calls == 3 && sent == (role == COMMANDS_HOST ? 1 : 0));
    CHECK(!Commands_Due(8));
    Commands_SetSession(COMMANDS_OFF);
}

int main()
{
    g_exeBase = image;
    entered = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    stopping = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    stopped = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    if (!entered || !stopping || !stopped) return 2;
    CheckReset(COMMANDS_HOST);
    CheckReset(COMMANDS_PLAYER);
    CloseHandle(entered);
    CloseHandle(stopping);
    CloseHandle(stopped);
    if (!failures) puts("Host and player reset after replay, no stale command at restart");
    return failures != 0;
}

void Logf(const char*, ...) {}
bool LockstepNet_CommandsReady() { return ready.load(); }
int LockstepNet_SelfNumber() { return 0; }
void LockstepNet_RequestWorld() { ++requests; }
void LockstepNet_SendCommand(int, unsigned long long, int, const void*, size_t) { ++sent; }
void Rename_ResetCities() {}
void Rename_LogCities() {}
void Rename_ShareNewCities() {}
bool StateHash_GetStorageTrace() { return false; }
bool Determinism_GetMoneyTrace() { return false; }
unsigned Determinism_WorldLoads() { return 1; }
void Wallets_CommandBegin(int) {}
void Wallets_CommandEnd() {}
void BuildModes_CommandBegin(int) {}
void BuildModes_CommandEnd() {}
void InputBlock_BeginNeutral() {}
void InputBlock_EndNeutral() {}
void Networks_CancelLocalDrag() {}
void Networks_ClearHover() {}
void Determinism_CommandBegin(unsigned long long) {}
void Determinism_CommandEnd() {}
void RemoteSounds_CommandBegin() {}
void RemoteSounds_CommandEnd() {}

// Other command handlers are never executed in this scenario.
#define UNUSED_HANDLER(name) bool name(const void*, size_t) { abort(); }
UNUSED_HANDLER(BrushTools_ApplyCommand)
UNUSED_HANDLER(BrushTools_ApplyLedger)
UNUSED_HANDLER(BuildingSwitches_ApplyCommand)
UNUSED_HANDLER(BuoyTool_ApplyCommand)
UNUSED_HANDLER(CallHome_ApplyCommand)
UNUSED_HANDLER(CancelPlans_ApplyCommand)
UNUSED_HANDLER(CancelTool_ApplyCommand)
UNUSED_HANDLER(CarOwners_ApplyCommand)
UNUSED_HANDLER(CargoSettings_ApplyCommand)
UNUSED_HANDLER(ChristmasLights_ApplyCommand)
UNUSED_HANDLER(CrimeCancel_ApplyCommand)
UNUSED_HANDLER(GameCalls_ApplyCommand)
UNUSED_HANDLER(GoThere_ApplyCommand)
UNUSED_HANDLER(HoverTools_ApplyCommand)
UNUSED_HANDLER(ImmigrantInvite_ApplyCommand)
UNUSED_HANDLER(JoinTool_ApplyCommand)
UNUSED_HANDLER(JunctionAccept_ApplyCommand)
UNUSED_HANDLER(LineAccept_ApplyCommand)
UNUSED_HANDLER(LineSpacing_ApplyCommand)
UNUSED_HANDLER(LinkTools_ApplyCommand)
UNUSED_HANDLER(NewCity_ApplyCommand)
UNUSED_HANDLER(OfficeSelection_ApplyCommand)
UNUSED_HANDLER(PlanRemove_ApplyCommand)
UNUSED_HANDLER(Popups_ApplyCommand)
UNUSED_HANDLER(Purchase_ApplyCommand)
UNUSED_HANDLER(Rename_ApplyCommand)
UNUSED_HANDLER(Research_ApplyCommand)
UNUSED_HANDLER(RouteTools_ApplyCommand)
UNUSED_HANDLER(SharedSave_ApplyCommand)
UNUSED_HANDLER(SourceSlots_ApplyCommand)
UNUSED_HANDLER(SquareTool_ApplyCommand)
UNUSED_HANDLER(TerrainHook_ApplyCommand)
UNUSED_HANDLER(VehicleSwitches_ApplyCommand)
UNUSED_HANDLER(WorldWorkers_ApplyCommand)
#undef UNUSED_HANDLER
bool BuildModes_ApplyCommand(int player, const void* data, size_t size) { abort(); }
bool BuildingSettings_ApplyCommand(const BuildingSettingMsg& w) { abort(); }
bool Buildings_ApplyDemolishCommand(const BuildingMsg& msg) { abort(); }
bool Networks_ApplyCommandDemolish(const NetDemolishMsg& msg) { abort(); }
bool Networks_ApplyCommandDemolishHover(const NetDemolishHoverMsg& msg) { abort(); }
bool Networks_ApplyCommandDirection(const NetDirectionMsg& msg) { abort(); }
bool Networks_ApplyCommandGroupTool(const NetGroupToolMsg& msg) { abort(); }
bool Networks_ApplyCommandPlanStart(const NetPlanStartMsg& msg) { abort(); }
bool Networks_ApplyCommandSegment(const NetSegmentMsg& msg) { abort(); }
bool Networks_ApplyCommandUpgrade(const NetUpgradeMsg& msg) { abort(); }

#define UNUSED_BIND(name) void name(const ModHost*) { abort(); }
UNUSED_BIND(BrushTools_Bind)
UNUSED_BIND(BuildModes_Bind)
UNUSED_BIND(BuildingSwitches_Bind)
UNUSED_BIND(BuoyTool_Bind)
UNUSED_BIND(CallHome_Bind)
UNUSED_BIND(CancelPlans_Bind)
UNUSED_BIND(CancelTool_Bind)
UNUSED_BIND(CarOwners_Bind)
UNUSED_BIND(CargoSettings_Bind)
UNUSED_BIND(ChristmasLights_Bind)
UNUSED_BIND(CrimeCancel_Bind)
UNUSED_BIND(GameCalls_Bind)
UNUSED_BIND(GoThere_Bind)
UNUSED_BIND(HoverTools_Bind)
UNUSED_BIND(ImmigrantInvite_Bind)
UNUSED_BIND(JoinTool_Bind)
UNUSED_BIND(JunctionAccept_Bind)
UNUSED_BIND(LineAccept_Bind)
UNUSED_BIND(LineSpacing_Bind)
UNUSED_BIND(LinkTools_Bind)
UNUSED_BIND(NewCity_Bind)
UNUSED_BIND(OfficeSelection_Bind)
UNUSED_BIND(PlanRemove_Bind)
UNUSED_BIND(Popups_Bind)
UNUSED_BIND(Presence_Bind)
UNUSED_BIND(Purchase_Bind)
UNUSED_BIND(Rename_Bind)
UNUSED_BIND(Research_Bind)
UNUSED_BIND(RouteTools_Bind)
UNUSED_BIND(SharedSave_Bind)
UNUSED_BIND(SourceSlots_Bind)
UNUSED_BIND(SquareTool_Bind)
UNUSED_BIND(VehicleSwitches_Bind)
UNUSED_BIND(WasteTrace_Bind)
UNUSED_BIND(WorldRefs_Bind)
UNUSED_BIND(WorldWorkers_Bind)
#undef UNUSED_BIND
bool BrushTools_Ready(int) { abort(); }
bool BuoyTool_Ready() { abort(); }
bool ChristmasLights_Ready() { abort(); }
bool Determinism_InStepFrame() { abort(); }
bool Determinism_RequestPauseToggle() { abort(); }
bool GoThere_Ready() { abort(); }
bool JoinTool_Ready() { abort(); }
bool LinkTools_PickReady() { abort(); }
bool LinkTools_Ready() { abort(); }
bool LinkTools_RelocateReady() { abort(); }
bool LinkTools_VehicleReady() { abort(); }
bool RouteTools_Ready() { abort(); }
bool SaveSync_IsHostRole() { abort(); }
bool SourceSlots_Ready() { abort(); }
bool SquareTool_Ready() { abort(); }
bool StateHash_RecipeRecords(std::vector<StorageRecord> &) { abort(); }
void BuildModes_Collect() { abort(); }
void BuildingSettings_LockstepBaseline() { abort(); }
void BuildingSettings_LockstepDetect() { abort(); }
void Determinism_SessionSpeed(bool *,int *) { abort(); }
void LocalBuilds_DemolishMade(NetDemolishMsg const &,NetDemolishHover const *) { abort(); }
void Networks_LockstepDirectionsBaseline() { abort(); }
void Networks_LockstepDirectionsDetect() { abort(); }
void RemoteSounds_Silence(bool) { abort(); }
void SaveSync_RequestResync() { abort(); }
void SquareTool_Corners(SquareMsg const &,float (*)[3]) { abort(); }
void StateHash_LogRecipeChanges(std::vector<StorageRecord> const &,unsigned int,unsigned __int64) { abort(); }
void TerrainHook_LockstepFlush() { abort(); }
void WorldWorkers_Collect() { abort(); }

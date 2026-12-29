// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\plan_start_ui.cpp lockstep\build_modes.cpp /link /OPT:REF
// plan_start_ui.exe
// Run the real button dispatch and build-mode scopes on a synthetic world.
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include "../world/networks.cpp"
#include "../lockstep/build_modes.h"

static int failures, nativeCalls, captures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static bool capturing, step, applying, replayThread;
static NetPlanStartMsg captured;
static unsigned loads = 1;

void Logf(const char*, ...) {}
bool Commands_Capturing() { return capturing; }
bool Commands_Applying() { return applying; }
bool Commands_TakeLocal() { return capturing && !applying && !step; }
bool Commands_TakeUi() { return capturing && !(applying && replayThread); }
unsigned Determinism_WorldLoads() { return loads; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_PLAN_START || size != sizeof(captured)) abort();
    memcpy(&captured, data, size);
    ++captures;
}

// Unused dependencies of the other network tools.
bool InstallInlineHook(void*, void*, void**, const BYTE*, size_t, const char*) { return false; }
bool Commands_PointInArea(const float*, bool) { return true; }
bool ViewListScope_Begin(float, float, float, float) { return false; }
void ViewListScope_End() {}
RoadCommitFn g_origRoadCommit = nullptr;

alignas(8) static BYTE image[0xA55000], roads[0x300];
static const BuildMode local = {0, 0, -270, 20}, foreign = {1, 0, 70, 40};

static __int64 Native(__int64, unsigned char, unsigned char, __int64, __int64)
{
    ++nativeCalls;
    return 42;
}

static __int64 Start(bool except, void* caller, __int64 manager = (__int64)roads)
{
    nativeCalls = captures = 0;
    captured = {};
    return PlanStartCommon(except, caller, manager, 1, 0, 5, 3);
}

static void Click(bool except, void* caller)
{
    CHECK(Start(except, caller) == 0);
    CHECK(!nativeCalls && captures == 1);
    if (captures != 1) return;
    CHECK(captured.category == NET_CATEGORY_ROAD && captured.exceptGroup == (int)except);
    CHECK(captured.dollars && !captured.rubles && captured.count == 5 && captured.group == 3);
    CHECK(BuildMode_Equal(captured.mode, local));
}

int main()
{
    ModHost host = {(HMODULE)image, image, sizeof(image), nullptr};
    Networks_Bind(&host);
    BuildModes_Bind(&host);
    *(__int64*)(GetWorldThisPtr() + ROAD_NETWORK_OFFSET) = (__int64)roads;
    g_origPlanStart = g_origPlanStartExcept = Native;
    BuildMode_Write(local);
    void* button = image + kPlanStartUiReturns[0];
    void* otherGroups = image + kPlanStartExceptUiReturns[0];
    CHECK(Start(false, button) == 42 && nativeCalls == 1 && !captures);

    capturing = true;
    BuildModes_Collect();
    CHECK(BuildModes_ApplyCommand(0, &foreign, sizeof(foreign)));
    CHECK(BuildModes_ApplyCommand(1, &foreign, sizeof(foreign)));
    Click(false, button);
    Click(true, otherGroups);

    // A host tick has temporarily installed its own mode on the player PC.
    step = true;
    BuildModes_SimBegin();
    CHECK(BuildMode_Equal(BuildMode_Read(), foreign));
    Click(false, button);
    Click(true, otherGroups);
    CHECK(BuildMode_Equal(BuildMode_Read(), foreign));
    BuildModes_SimEnd();
    step = false;

    // A UI click can overlap a remote road command. Nested calls made by
    // that command itself must still reach the original routine.
    applying = true;
    BuildModes_CommandBegin(1);
    InterlockedIncrement(&g_applyingSegment);
    Click(false, button);
    Click(true, otherGroups);
    CHECK(BuildMode_Equal(BuildMode_Read(), foreign));
    replayThread = true;
    CHECK(Start(true, otherGroups) == 42 && nativeCalls == 1 && !captures);
    replayThread = false;
    InterlockedDecrement(&g_applyingSegment);
    BuildModes_CommandEnd();
    applying = false;
    CHECK(BuildMode_Equal(BuildMode_Read(), local));

    // A placement's internal start runs natively. A recognised menu click
    // with no matching manager must never start plans on just this PC.
    CHECK(Start(false, image) == 42 && nativeCalls == 1 && !captures);
    CHECK(Start(false, button, (__int64)roads + 1) == 0 && !captures && !nativeCalls);
    BuildModes_SimBegin();
    ++loads;
    CHECK(Start(true, otherGroups) == 0 && !captures && !nativeCalls);
    BuildModes_SimEnd();
    CHECK(BuildMode_Equal(BuildMode_Read(), foreign));
    if (!failures) puts("Plan start UI checks passed.");
    return failures != 0;
}

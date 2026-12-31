// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt in the project root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\paused_demolition.cpp /link /OPT:REF user32.lib
// paused_demolition.exe
// Real capture and replay on a toy world. No live game, hooks or sockets.
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include "../world/demolish_hook.cpp"
#include "../world/buildings.cpp"
#include "../determinism/site_watch.cpp"

static bool capturing = true, placement, area = true;
static unsigned captured, calls, failures;
static BuildingMsg pending;
static __int64 last;
volatile long g_terrainApplyingCommand;
UniversalFn g_origUniversal = nullptr;
void Logf(const char*, ...) {}
static unsigned sequence, step;
static bool lifetimeHooks;
bool InstallInlineHook(void*, void*, void**, const BYTE*, size_t, const char*) { return lifetimeHooks; }
int Profile_GetInt(const char*, const char*, int def) { return def; }
void Profile_SetInt(const char*, const char*, int) {}
bool Host_LowHeapPointer(unsigned long long) { return false; }
bool Determinism_IsActive() { return true; }
bool Determinism_IsStepFrame() { return false; }
bool Determinism_WorldLoading() { return false; }
unsigned long long Determinism_StepCount() { return step; }
unsigned long long Determinism_CommandSequence() { return sequence; }
bool Commands_Applying() { return sequence != 0; }
BYTE* AllocNear(BYTE*, SIZE_T) { return nullptr; }
bool Commands_TakeLocal() { return capturing; }
bool Commands_ChecksHere() { return false; }
bool Commands_PointRefusedHere(const float*) { return false; }
bool Commands_PointInArea(const float*, bool) { return area; }
bool Commands_BuildingInArea(unsigned long long) { return area; }
bool LocalBuilds_IsDemolishToolActive() { return false; }
bool LocalBuilds_InBuildingPlacement() { return placement; }
bool Networks_IsApplyingCommand() { return false; }
void LocalBuilds_BeginBuildingPlacement() {}
void LocalBuilds_EndBuildingPlacement() {}
void Networks_ClearHover() {}
void InputBlock_HoldInNeutral(const char*) {}
bool ViewListScope_Begin(float, float, float, float) { return false; }
void ViewListScope_End() {}
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_DEMOLISH || size != sizeof(pending)) abort();
    memcpy(&pending, data, size);
    ++captured;
}

using Arg = unsigned long long;
static void Native(__int64, __int64 b, Arg, Arg, Arg, Arg, Arg)
{
    ++calls;
    last = b;
}

#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
alignas(8) static BYTE image[0xA55000], buildings[3][0x1000], type[0x380];

int main()
{
    ModHost host = { (HMODULE)image, image, sizeof(image) };
    SiteWatch_Bind(&host);
    CHECK(!SiteWatch_Install() && !SiteWatch_LifetimesReady());
    SiteWatch_Reset();
    CHECK(!SiteWatch_BuildingOrigin(buildings[0]));
    lifetimeHooks = true;
    CHECK(SiteWatch_Install() && SiteWatch_LifetimesReady());
    SiteWatch_Reset();
    g_origMake = [](BYTE* b) { return b; };
    g_origFree = [](BYTE*) { return 0ull; };
    g_origDemolish = Native;
    const auto world = (__int64)(image + WORLD_THIS_RVA);
    const auto a = (__int64)buildings[0], b = (__int64)buildings[1], replacement = (__int64)buildings[2];
    __int64 list[] = { a, b };
    *(__int64**)(image + VEC_BUILDINGS_BEGIN_RVA) = list;
    *(__int64**)(image + VEC_BUILDINGS_END_RVA) = list + 2;
    *(int*)(type + TYPE_CATEGORY_OFFSET) = 7;
    for (unsigned i = 0; i < 3; i++) {
        *(unsigned*)buildings[i] = i;
        *(__int64*)(buildings[i] + OBJ_TYPE_OFFSET) = (__int64)type;
        *(float*)(buildings[i] + OBJ_POS_OFFSET) = 20.0f;
    }
    // Two sites have the same footprint. The second is the one selected.
    *(float*)(b + OBJ_POS_OFFSET + 4) = 0.25f;
    HookedDemolish(world, b, 1, 2, 3, 4, 5);
    CHECK(captured == 1 && calls == 0);
    CHECK(Buildings_ApplyDemolishCommand(pending) && last == b);
    std::swap(list[0], list[1]);
    *(float*)(b + OBJ_POS_OFFSET + 4) += 0.0001f;
    last = 0;
    CHECK(Buildings_ApplyDemolishCommand(pending) && last == b);

    // A queued save runs first. Both native indices can stay zero until
    // simulation resumes, then the old index can belong to the neighbour.
    *(unsigned*)b = 0;
    last = 0;
    CHECK(Buildings_ApplyDemolishCommand(pending) && last == b);
    *(unsigned*)a = 1;
    *(unsigned*)b = 23;
    last = 0;
    CHECK(Buildings_ApplyDemolishCommand(pending) && last == b);
    *(unsigned*)a = 0;

    // An earlier command removed the site and a different one now occupies its place.
    list[0] = replacement;
    last = 0;
    CHECK(Buildings_ApplyDemolishCommand(pending) && !last);
    calls = 0;
    HookedDemolish(world, b, 1, 2, 3, 4, 5);
    CHECK(calls == 0 && captured == 1 && !DemolishHook_InDemolish());

    // Even with matching coordinates, an untyped site must not select a typed one.
    *(__int64*)(a + OBJ_TYPE_OFFSET) = 0;
    HookedDemolish(world, a, 1, 2, 3, 4, 5);
    last = 0;
    CHECK(captured == 2 && Buildings_ApplyDemolishCommand(pending) && last == a);
    last = 0;
    area = false;
    CHECK(!Buildings_ApplyDemolishCommand(pending) && !last);
    area = true;
    BuildingMsg bad = pending;
    bad.x = NAN;
    CHECK(!Buildings_ApplyDemolishCommand(bad) && !last);
    bad = pending;
    bad.demolishOrigin = 0;
    CHECK(!Buildings_ApplyDemolishCommand(bad) && !last);
    CHECK(pending.demolishOrigin == 1);
    bad = pending;
    bad.demolishCategory = 7;
    CHECK(Buildings_ApplyDemolishCommand(bad) && !last);
    // Neither list order nor the first match should break a tie.
    *(__int64*)(replacement + OBJ_TYPE_OFFSET) = 0;
    CHECK(!Buildings_ApplyDemolishCommand(pending) && !last);
    HookedDemolish(world, a, 1, 2, 3, 4, 5);
    CHECK(captured == 2 && !last);

    // Nested work belongs to its placement, and ordinary single player stays native.
    calls = 0;
    HookedDemolish(world + 8, a, 0, 0, 0, 0, 0);
    CHECK(calls == 1 && captured == 2);
    calls = 0;
    placement = true;
    HookedDemolish(world, a, 0, 0, 0, 0, 0);
    placement = capturing = false;
    HookedDemolish(world, a, 0, 0, 0, 0, 0);
    CHECK(calls == 2 && captured == 2 && !DemolishHook_InDemolish());

    // A new site at exactly the same coordinates, even at the same
    // address and native index, must not inherit a pending demolition.
    capturing = true;
    last = 0;
    sequence = 12;
    HookedMake((BYTE*)replacement);
    CHECK(Buildings_ApplyDemolishCommand(pending) && last == a);
    HookedDemolish(world, replacement, 1, 2, 3, 4, 5);
    CHECK(captured == 3 && pending.demolishOrigin != 1);
    last = 0;
    HookedFree((BYTE*)replacement);
    CHECK(!g_origins.count((BYTE*)replacement));
    sequence = 0;
    step = 12;
    HookedMake((BYTE*)replacement); // simulation tick, not command 12
    CHECK(Buildings_ApplyDemolishCommand(pending) && !last);
    const auto tickOrigin = SiteWatch_BuildingOrigin((BYTE*)replacement);
    CHECK(tickOrigin > 1 && tickOrigin != pending.demolishOrigin);

    // A peer made the same site at another address. The debug toggle
    // must have no effect on identity, and a fresh load starts over.
    SiteWatch_Reset();
    sequence = 12;
    HookedMake((BYTE*)a);
    sequence = 0;
    SiteWatch_SetOn(true);
    SiteWatch_SetOn(false);
    CHECK(Buildings_ApplyDemolishCommand(pending) && last == a);
    SiteWatch_Reset();
    last = 0;
    CHECK(Buildings_ApplyDemolishCommand(pending) && !last);
    step += 12;
    HookedMake((BYTE*)a);
    CHECK(SiteWatch_BuildingOrigin((BYTE*)a) == tickOrigin);

    // Equal position and category, but two different subtypes in the save.
    alignas(8) static BYTE otherType[sizeof(type)];
    *(int*)(otherType + TYPE_CATEGORY_OFFSET) = 7;
    *(int*)(otherType + TYPE_SUBTYPE_OFFSET) = 3;
    *(__int64*)(a + OBJ_TYPE_OFFSET) = (__int64)type;
    *(__int64*)(replacement + OBJ_TYPE_OFFSET) = (__int64)otherType;
    SiteWatch_Reset();
    HookedDemolish(world, replacement, 1, 2, 3, 4, 5);
    CHECK(captured == 4 && pending.demolishSubtype == 3);
    CHECK(Buildings_ApplyDemolishCommand(pending) && last == replacement);
    if (!failures) puts("Building demolition checks passed.");
    return failures ? 1 : 0;
}

// SPDX-License-Identifier: GPL-3.0-only
// From the repo root in an MSVC x64 tools prompt:
// cl /nologo /std:c++20 /EHsc /Gy /O2 /Icore tests\segment_ports.cpp /link /OPT:REF
// segment_ports.exe
// Exercise the real segment lookup with synthetic buildings and port selections.
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include "../world/networks.cpp"

// Unrelated tool entry points referenced by networks.cpp.
void Logf(const char*, ...) {}
bool InstallInlineHook(void*, void*, void**, const BYTE*, size_t, const char*) { return false; }
bool Commands_TakeLocal() { return false; }
bool Commands_TakeUi() { return false; }
bool BuildModes_ReadUi(BuildMode&) { return false; }
bool Commands_Applying() { return false; }
bool Commands_PointInArea(const float*, bool) { return false; }
void Commands_Submit(int, const void*, size_t) {}
bool ViewListScope_Begin(float, float, float, float) { return false; }
void ViewListScope_End() {}
RoadCommitFn g_origRoadCommit = nullptr;

#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)
alignas(8) static BYTE image[0xA55000], manager[0x800], site[0x360], other[0x360], type[0x368];

static void Building(BYTE* b, unsigned id, float x)
{
    *(unsigned*)b = id;
    *(BYTE**)(b + GAME_BUILDING_TYPE_OFFSET) = type;
    *(float*)(b + GAME_BUILDING_POS_OFFSET) = x;
}

int main()
{
    g_exe = (HMODULE)image;
    g_exeBase = image;
    __int64& hovered = *(__int64*)(image + HOVER_PORT_BUILDING_RVA);
    int& index = *(int*)(image + HOVER_PORT_INDEX_RVA);
    *(int*)(type + GAME_TYPE_CATEGORY_OFFSET) = 5;
    __int64 buildings[] = { (__int64)site, (__int64)other };
    *(__int64**)(image + VEC_BUILDINGS_BEGIN_RVA) = buildings;
    *(__int64**)(image + VEC_BUILDINGS_END_RVA) = buildings + 2;

    NetBuildingPort port = {1, 4, {0, 0, 0}, 17, 5};
    __int64 target = 0;
    Building(site, 17, 0);
    Building(other, 99, 0.25f);
    for (int peer = 0; peer < 2; ++peer) {
        CHECK(ResolveBuildingPort(port, target) && target == (__int64)site);
        SetHoveredPort(target, port.portIndex);
        CHECK(hovered == (__int64)site && index == 4);
        std::swap(buildings[0], buildings[1]);
    }

    // Another player's command removed the building first. Neither a
    // nearby site nor one built at precisely the same spot is a match.
    buildings[0] = 0;
    CHECK(!ResolveBuildingPort(port, target) && !target);
    Building(other, 99, 0);
    CHECK(!ResolveBuildingPort(port, target) && !target);
    Building(other, 17, 0.5f);
    CHECK(!ResolveBuildingPort(port, target));
    Building(other, 17, 0);
    ++port.category;
    CHECK(!ResolveBuildingPort(port, target));
    --port.category;
    buildings[0] = (__int64)site;
    CHECK(!ResolveBuildingPort(port, target) && !target);
    Building(other, 0, 0);
    port.buildingId = 0;
    CHECK(ResolveBuildingPort(port, target) && target == (__int64)other);
    CHECK(ResolveBuildingPort({}, target) && !target);
    SetHoveredPort(target, 0);
    CHECK(!hovered && !index);

    // A valid start and missing end must fail before any drag, preview
    // change or write of either port. Repeat with the ends swapped.
    NetSegment seg = {};
    seg.category = NET_CATEGORY_PIPE;
    *(BYTE**)(GetWorldThisPtr() + g_categories[seg.category].managerOffset) = manager;
    seg.startPort = seg.endPort = port;
    seg.endPort.buildingId = 99;
    hovered = 123;
    index = 456;
    for (int i = 0; i < 2; ++i) {
        bool accepted = true;
        CHECK(!ApplySegmentImplInner(seg, &accepted) && !accepted);
        CHECK(hovered == 123 && index == 456);
        std::swap(seg.startPort, seg.endPort);
    }
    puts("Segment building ports passed");
    return 0;
}

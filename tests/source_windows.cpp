// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\source_windows.cpp lockstep\world_refs.cpp
// source_windows.exe
// Exercise the actual window capture and replay with two independent building lists.
#define NOMINMAX
#include "../lockstep/source_slots.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<SourceMsg> sent;
static U64 epoch;
static unsigned loads;
static bool loading;
void Logf(const char*, ...) {}
bool Commands_TakeUi() { return true; }
bool Commands_TakeLocal() { return false; }
bool Commands_BuildingInArea(U64) { return true; }
U64 Commands_ApplyEpoch() { return epoch; }
unsigned Determinism_WorldLoads() { return loads; }
bool Determinism_WorldLoading() { return loading; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_SOURCE_SLOTS || size != sizeof(SourceMsg)) abort();
    SourceMsg m;
    memcpy(&m, data, size);
    sent.push_back(m);
}

struct Slot { U64 source, kind; };
struct Map {
    alignas(8) BYTE office[12][0x1000], window[12][0x600], picker[0x600];
    U64 buildings[12], windows[14];
    Slot slots[12][2];

    void Init()
    {
        for (int i = 0; i < 12; ++i) {
            buildings[i] = (U64)office[i];
            *(unsigned*)office[i] = i + 50;
            *(Slot**)(office[i] + SLOTS_OFFSET) = slots[i];
            *(Slot**)(office[i] + SLOTS_OFFSET + 8) = slots[i] + 2;
            *(U64*)(window[i] + WINDOW_OBJECT) = buildings[i];
            windows[i] = (U64)window[i];
        }
        slots[8][0] = { buildings[1], 4 };
        slots[9][0] = { buildings[2], 5 };
        *(unsigned*)(picker + WINDOW_KIND) = PICKER_WINDOW;
        *(U64*)(picker + WINDOW_PARENT) = (U64)window[9];
        windows[9] = (U64)picker;
        windows[10] = windows[8]; // same building in two windows
        windows[11] = windows[9];
    }

    void Show()
    {
        *(U64**)(World() + BUILDINGS_OFFSET) = buildings;
        *(U64**)(World() + BUILDINGS_OFFSET + 8) = buildings + 12;
        *(U64*)(World() + WINDOW_BUILDING) = buildings[0];
        *(U64**)(g_exeBase + WINDOWS_RVA) = windows;
        *(U64**)(g_exeBase + WINDOWS_RVA + 8) = windows + 12;
    }
};

int main()
{
    alignas(8) static BYTE image[0xA55000];
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    SourceSlots_Bind(&host);
    WorldRefs_Bind(&host);
    static Map a, b;
    a.Init();
    b.Init();
    a.Show();
    image[PRESS_RVA] = 1;
    SourceSlots_Before(false);
    a.slots[8][0].source = 0;
    a.slots[8][1].source = a.buildings[3];
    a.slots[9][0].source = a.buildings[4];
    SourceSlots_After(false);
    printf("submitted %zu building updates\n", sent.size());
    CHECK(sent.size() == 2);
    CHECK(a.slots[8][0].source == a.buildings[1] && !a.slots[8][1].source);
    CHECK(a.slots[9][0].source == a.buildings[2]);
    for (Map* map : { &a, &b }) {
        map->Show();
        for (const SourceMsg& m : sent) CHECK(SourceSlots_ApplyCommand(&m, sizeof(m)));
        CHECK(!map->slots[8][0].source && map->slots[8][1].source == map->buildings[3]);
        CHECK(map->slots[9][0].source == map->buildings[4]);
        CHECK(map->slots[8][0].kind == 4 && map->slots[9][0].kind == 5);
    }

    // A shared edit during this frame belongs to the replay, not the local window.
    sent.clear();
    SourceSlots_Before(false);
    ++epoch;
    b.slots[0][0].source = b.buildings[1];
    SourceSlots_After(false);
    CHECK(sent.empty() && b.slots[0][0].source == b.buildings[1]);

    // Loading can reuse the same building storage for a different world.
    SourceSlots_Before(false);
    ++loads;
    b.slots[0][0].source = b.buildings[2];
    SourceSlots_After(false);
    CHECK(sent.empty() && b.slots[0][0].source == b.buildings[2]);
    loading = true;
    SourceSlots_Before(false);
    b.slots[0][0].source = b.buildings[5];
    SourceSlots_After(false);
    CHECK(sent.empty() && b.slots[0][0].source == b.buildings[5]);
    return failures != 0;
}

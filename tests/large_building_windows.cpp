// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\large_building_windows.cpp lockstep\world_refs.cpp
// large_building_windows.exe
// Exercise real window capture, rollback and replay with a large building list.
#define NOMINMAX
#include "../lockstep/building_switches.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<SwitchMsg> sent;
static U64 epoch;
void Logf(const char*, ...) {}
bool Host_LowHeapPointer(U64) { return false; }
bool BuildingSettings_OwnsBuildingWord(const BYTE*, unsigned) { return false; }
bool BuildingSettings_OwnsSlotWord(const BYTE*, unsigned, unsigned region, unsigned offset)
{
    return region == 2 && offset % 16 >= 8;
}
bool Commands_Capturing() { return true; }
bool Commands_TakeUi() { return true; }
bool Commands_BuildingInArea(U64) { return true; }
U64 Commands_ApplyEpoch() { return epoch; }
unsigned Determinism_WorldLoads() { return 1; }
bool Determinism_WorldLoading() { return false; }
U64 Determinism_StepCount() { return 0; }
void World_Money(double* rub, double* usd) { *rub = *usd = 0; }
bool SafeReadStr(const void*, char*, size_t) { return false; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_BUILDING_SWITCH || size != sizeof(SwitchMsg)) abort();
    SwitchMsg m;
    memcpy(&m, data, size);
    sent.push_back(m);
}

alignas(8) static BYTE image[0xA55000], window[5][0x600], unrelated[BUILDING_BYTES];
struct Building {
    alignas(8) BYTE body[BUILDING_BYTES], slot[SLOT_BYTES];
    float stock[4]; // One stock row. The amount is at +8.
    unsigned option;
    void Init(unsigned id)
    {
        *(unsigned*)body = id;
        *(BYTE**)(body + SLOTS_OFFSET) = slot;
        *(BYTE**)(body + SLOTS_OFFSET + 8) = slot + sizeof(slot);
        *(float**)slot = stock;
        *(float**)(slot + 8) = stock + 4;
        *(unsigned**)(slot + 0x30) = &option;
        *(unsigned**)(slot + 0x38) = &option + 1;
        stock[2] = 7;
    }
};
static Building local[3], peer[3];
static BYTE* list[16385];
static BYTE* windows[] = { window[0], window[1], window[2], window[3], window[0] };

static void Select(Building* side)
{
    list[0] = side[0].body;
    list[9000] = side[1].body;
    list[16384] = side[2].body;
}

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&host);
    BuildingSwitches_Bind(&host);
    for (unsigned i = 0; i < 3; ++i) {
        local[i].Init(i + 1);
        peer[i].Init(i + 1);
    }
    Select(local);
    *(BYTE***)(World() + BUILDINGS_OFFSET) = list;
    *(BYTE***)(World() + BUILDINGS_OFFSET + 8) = list + 16385;
    *(BYTE***)(World() + 0xCAC0) = windows;
    *(BYTE***)(World() + 0xCAC8) = windows + 5;
    *(BYTE**)(World() + 0xD298) = local[1].body; // Active tool.
    *(BYTE**)(window[0] + 0x240) = local[2].body;
    *(BYTE**)(window[1] + 0x240) = unrelated; // Not a building in the world.
    *(unsigned*)(window[2] + 0x248) = 0xD; // Picker, its parent is not in the open list.
    *(BYTE**)(window[2] + 0x5C8) = window[4];
    *(BYTE**)(window[4] + 0x240) = local[0].body;
    *(BYTE**)(window[3] + 0x240) = local[1].body; // Duplicate of tool.
    image[DOWN_RVA] = 1;
    BuildingSwitches_Before(false);
    local[0].option = 1;
    local[1].body[NAME_AT] = 'A';
    local[2].stock[2] = 12;
    unrelated[NAME_AT] = 'U';
    BuildingSwitches_After(false);
    CHECK(!local[0].option && !local[1].body[NAME_AT] && local[2].stock[2] == 7);
    CHECK(sent.size() == 3 && unrelated[NAME_AT] == 'U');
    if (sent.size() == 3)
        CHECK(sent[0].building.place == 0 && sent[1].building.place == 9000 && sent[2].building.place == 16384);

    for (Building* side : { local, peer }) {
        Select(side);
        for (const auto& m : sent) CHECK(BuildingSwitches_ApplyCommand(&m, sizeof(m)));
        CHECK(side[0].option == 1 && side[1].body[NAME_AT] == 'A' && side[2].stock[2] == 12);
    }

    // The active tool need not be in the open list.
    *(BYTE***)(World() + 0xCAC8) = windows;
    *(BYTE**)(World() + 0xD298) = peer[1].body;
    sent.clear();
    BuildingSwitches_Before(false);
    peer[1].body[NAME_AT] = 'Z';
    BuildingSwitches_After(false);
    CHECK(sent.size() == 1 && sent[0].building.place == 9000 && peer[1].body[NAME_AT] == 'A');

    // No window is needed on smaller maps, and overlapping commands are left alone.
    *(BYTE***)(World() + BUILDINGS_OFFSET + 8) = list + 1;
    *(BYTE**)(World() + 0xD298) = nullptr;
    sent.clear();
    BuildingSwitches_Before(false);
    peer[0].body[NAME_AT] = 'B';
    BuildingSwitches_After(false);
    CHECK(sent.size() == 1 && peer[0].body[NAME_AT] == 0);
    sent.clear();
    BuildingSwitches_Before(false);
    ++epoch;
    peer[0].body[NAME_AT] = 'C';
    BuildingSwitches_After(false);
    CHECK(sent.empty() && peer[0].body[NAME_AT] == 'C');
    printf("large building windows: %d failure(s)\n", failures);
    return failures != 0;
}

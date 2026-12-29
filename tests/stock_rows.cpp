// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\stock_rows.cpp lockstep\world_refs.cpp
// stock_rows.exe
// Compare the actual window clicks, rollback and replay on two synthetic stores.
#define NOMINMAX
#include "../lockstep/building_switches.cpp"

static_assert(sizeof(SwitchMsg) == 744);
static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<SwitchMsg> sent;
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
U64 Commands_ApplyEpoch() { return 1; }
unsigned Determinism_WorldLoads() { return 1; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_BUILDING_SWITCH || size != sizeof(SwitchMsg)) abort();
    SwitchMsg m;
    memcpy(&m, data, size);
    sent.push_back(m);
}

struct Entry {
    const char* resource;
    float amount, other;
};

static void Vector(BYTE* vec, void* first, size_t size)
{
    *(BYTE**)vec = (BYTE*)first;
    *(BYTE**)(vec + 8) = (BYTE*)first + size;
    *(BYTE**)(vec + 16) = (BYTE*)first + size;
}

struct Store {
    alignas(8) BYTE building[BUILDING_BYTES], slots[64][SLOT_BYTES];
    Entry stock[4097], limits[4097];
    unsigned flags[4097];
    void Init(unsigned count)
    {
        memset(this, 0, sizeof(*this));
        *(unsigned*)building = 17;
        Vector(building + SLOTS_OFFSET, slots, sizeof(slots));
        Vector(slots[63], stock, count * sizeof(Entry));
        Vector(slots[63] + 0x18, limits, count * sizeof(Entry));
        Vector(slots[63] + 0x30, flags, count * sizeof(unsigned));
        stock[0] = { "food", 3, 0 };
        stock[count - 1] = { "alcohol", 7, 0 };
    }
};
alignas(8) static BYTE image[0xA55000];
static Store local, peer;
static BYTE* objects[1];

static void Edit(unsigned count)
{
    local.Init(count);
    peer.Init(count);
    sent.clear();
    objects[0] = local.building;
    BuildingSwitches_Before(false);
    local.stock[0].amount = 5;
    local.stock[count - 1].amount = 12;
    local.limits[count - 1].amount = 1; // Left to building_settings.
    local.flags[count - 1] = 1;
    BuildingSwitches_After(false);
    printf("%u rows, %zu commands, local stock after capture %.0f/%.0f\n", count, sent.size(),
           local.stock[0].amount, local.stock[count - 1].amount);
    if (count > 4096) {
        CHECK(sent.empty());
        return;
    }
    CHECK(local.stock[0].amount == 3 && local.stock[count - 1].amount == 7);
    CHECK(local.flags[count - 1] == 0 && local.limits[count - 1].amount == 1);
    CHECK(sent.size() == 2);
    if (sent.size() != 2) return;
    CHECK(sent[0].count == 2 && sent[1].count == 1);
    CHECK(sent[0].shape == 64 * 0x10000 + count);
    CHECK(sent[0].words[0].offset == 63 * 0x4000 + 0x1008); // Existing first-page encoding.
    if (count <= 256) CHECK(sent[0].words[1].offset == 63 * 0x4000 + 0x1008 + (count - 1) * 16);

    // A resized vector must reject the entire batch, even the first row.
    objects[0] = peer.building;
    Vector(peer.slots[63], peer.stock, (count - 1) * sizeof(Entry));
    CHECK(!BuildingSwitches_ApplyCommand(&sent[0], sizeof(SwitchMsg)) && peer.stock[0].amount == 3);
    Vector(peer.slots[63], peer.stock, count * sizeof(Entry));
    for (Store* store : { &local, &peer }) {
        objects[0] = store->building;
        for (const auto& m : sent) CHECK(BuildingSwitches_ApplyCommand(&m, sizeof(m)));
        CHECK(store->stock[0].amount == 5 && store->stock[count - 1].amount == 12);
        CHECK(store->flags[count - 1] == 1 && store->flags[0] == 0);
        CHECK(store->limits[0].amount == 0);
    }
    CHECK(peer.limits[count - 1].amount == 0);
}

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&host);
    BuildingSwitches_Bind(&host);
    Vector(World() + BUILDINGS_OFFSET, objects, sizeof(objects));
    image[DOWN_RVA] = 1;
    for (unsigned n : { 255, 256, 257, 1025, 4096, 4097 }) Edit(n);
    return failures != 0;
}

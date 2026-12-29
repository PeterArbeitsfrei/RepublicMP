// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\source_clear.cpp lockstep\world_refs.cpp
// source_clear.exe
// Two players edit the same office before either sees the other's command.
#define NOMINMAX
#include "../lockstep/source_slots.cpp"

static int failures, submissions;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static SourceMsg sent;
static U64 forbidden;
void Logf(const char*, ...) {}
bool Commands_TakeUi() { return true; }
bool Commands_TakeLocal() { return false; }
bool Commands_BuildingInArea(U64 building) { return !building || building != forbidden; }
U64 Commands_ApplyEpoch() { return 1; }
unsigned Determinism_WorldLoads() { return 1; }
bool Determinism_WorldLoading() { return false; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_SOURCE_SLOTS || size != sizeof(sent)) abort();
    ++submissions;
    memcpy(&sent, data, size);
}

struct Slot { U64 source, kind; };
struct Map {
    alignas(8) BYTE objects[4][0x1000];
    U64 buildings[4];
    Slot slots[2];

    void Reset()
    {
        for (int i = 0; i < 4; ++i) {
            buildings[i] = (U64)objects[i];
            *(unsigned*)objects[i] = 50 + i;
        }
        *(Slot**)(objects[0] + SLOTS_OFFSET) = slots;
        *(Slot**)(objects[0] + SLOTS_OFFSET + 8) = slots + 2;
        *(U64**)(World() + BUILDINGS_OFFSET) = buildings;
        *(U64**)(World() + BUILDINGS_OFFSET + 8) = buildings + 4;
        *(U64*)(World() + WINDOW_BUILDING) = buildings[0];
        slots[0] = { buildings[1], 4 };
        slots[1] = { buildings[2], 5 };
    }

    SourceMsg Capture(U64 supplier, bool clearBoth = false)
    {
        submissions = 0;
        SourceSlots_Before(false);
        if (clearBoth) slots[0].source = 0;
        slots[1].source = supplier;
        SourceSlots_After(false);
        CHECK(submissions == 1 && sent.count == (clearBoth ? 2u : 1u));
        CHECK(slots[0].source == buildings[1] && slots[1].source == buildings[2]);
        return sent;
    }
};

static bool Apply(const SourceMsg& m) { return SourceSlots_ApplyCommand(&m, sizeof(m)); }

int main()
{
    alignas(8) static BYTE image[0xA55000];
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    SourceSlots_Bind(&host);
    WorldRefs_Bind(&host);
    image[PRESS_RVA] = 1;
    static Map a, b;
    a.Reset();
    SourceMsg replace = a.Capture(a.buildings[3]);
    b.Reset();
    SourceMsg clear = b.Capture(0);
    SourceMsg clearBoth = b.Capture(0, true);

    for (Map* map : { &a, &b }) {
        map->Reset();
        CHECK(Apply(replace));
        bool accepted = Apply(clear);
        printf("replace then clear old: accepted=%d replacement kept=%d\n", accepted,
               map->slots[1].source == map->buildings[3]);
        CHECK(!accepted && map->slots[1].source == map->buildings[3]);
        CHECK(map->slots[0].source == map->buildings[1]);

        map->Reset();
        CHECK(Apply(clear) && !map->slots[1].source);
        CHECK(Apply(clear) && !map->slots[1].source); // already done
        CHECK(Apply(replace) && map->slots[1].source == map->buildings[3]);

        // The second entry of a stale "Cancel all" must not leave a partial edit.
        CHECK(!Apply(clearBoth));
        CHECK(map->slots[0].source == map->buildings[1] && map->slots[1].source == map->buildings[3]);
        map->Reset();
        CHECK(Apply(clearBoth) && !map->slots[0].source && !map->slots[1].source);
        CHECK(map->slots[0].kind == 4 && map->slots[1].kind == 5);

        map->Reset();
        forbidden = map->buildings[3];
        CHECK(!Apply(replace) && map->slots[1].source == map->buildings[2]);
        forbidden = 0;
        SourceMsg unidentified = clear;
        unidentified.entries[0].source = kNoRef;
        CHECK(!Apply(unidentified) && map->slots[1].source == map->buildings[2]);
        // Reuse of the same list position and address is not the same supplier.
        *(unsigned*)map->objects[2] = 888;
        CHECK(!Apply(clear) && map->slots[1].source == map->buildings[2]);

        // A source missing from the world cannot identify a clear. Undo the
        // entire local click without submitting a partial group.
        map->Reset();
        submissions = 0;
        U64 missing = map->buildings[2];
        map->buildings[2] = 0;
        SourceSlots_Before(false);
        map->slots[0].source = map->slots[1].source = 0;
        SourceSlots_After(false);
        CHECK(!submissions && map->slots[0].source == map->buildings[1] && map->slots[1].source == missing);
    }
    return failures != 0;
}

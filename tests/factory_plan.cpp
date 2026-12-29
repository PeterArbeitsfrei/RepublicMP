// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\factory_plan.cpp lockstep\world_refs.cpp /link /OPT:REF
// factory_plan.exe
// The same orders on two PCs with different local vehicle type lists.
#define NOMINMAX
#include "../lockstep/plan_remove.cpp"

static int failures, submissions;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static PlanMsg sent;
static bool inArea = true;
void Logf(const char*, ...) {}
BYTE* AllocNear(BYTE*, SIZE_T) { return nullptr; }
bool Commands_TakeUi() { return true; }
bool Commands_BuildingInArea(U64) { return inArea; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_PLAN_REMOVE || size != sizeof(sent)) abort();
    memcpy(&sent, data, size);
    ++submissions;
}

struct Order { U64 type; int variant, count; };
static_assert(sizeof(Order) == ENTRY_BYTES);
struct Map {
    alignas(8) BYTE factory[0x1200], types[2][TYPE_STRIDE];
    U64 buildings[1], bus, truck;
    Order orders[3];

    void Init(bool reversed)
    {
        *(unsigned*)factory = 58;
        buildings[0] = (U64)factory;
        bus = (U64)types[reversed ? 1 : 0];
        truck = (U64)types[reversed ? 0 : 1];
        // Bytes after a name's terminator need not match on the two PCs.
        memset(types, reversed ? 0x78 : 0x79, sizeof(types));
        memcpy((void*)(bus + TYPE_NAME), "bus", sizeof("bus"));
        memcpy((void*)(truck + TYPE_NAME), "truck", sizeof("truck"));
        orders[0] = { truck, 1, 5 };
        orders[1] = { bus, 7, 12 };
        orders[2] = { bus, 7, 4 };
        *(Order**)(factory + QUEUE) = orders;
        *(Order**)(factory + QUEUE + 8) = orders + 3;
    }

    void Select()
    {
        BYTE* world = g_exeBase + WORLD_RVA;
        *(U64**)(world + 0x11B08) = buildings;
        *(U64**)(world + 0x11B10) = buildings + 1;
        *(BYTE**)(world + TYPES) = types[0];
        *(BYTE**)(world + TYPES + 8) = types[1] + TYPE_STRIDE;
    }

    int Length() const { return (int)(*(Order* const*)(factory + QUEUE + 8) - orders); }

    PlanMsg Click()
    {
        Select();
        submissions = 0;
        CHECK(Capture((U64)factory, ENTRY_BYTES, 0));
        CHECK(submissions == 1 && Length() == 3);
        return sent;
    }

    bool Apply(const PlanMsg& m)
    {
        Select();
        return PlanRemove_ApplyCommand(&m, sizeof(m));
    }
};

int main()
{
    alignas(8) static BYTE image[WORLD_RVA + TYPES + 16];
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    PlanRemove_Bind(&host);
    WorldRefs_Bind(&host);
    static Map a, b;
    a.Init(false);
    b.Init(true);
    PlanMsg first = a.Click(), second = b.Click();
    a.orders[1].count = b.orders[1].count = 9; // production continued
    bool here = a.Apply(first), there = b.Apply(first);
    printf("first removal: lengths %d and %d\n", a.Length(), b.Length());
    CHECK(here && there && a.Length() == 2 && b.Length() == 2);
    for (Map* map : { &a, &b }) {
        CHECK(map->orders[0].type == map->truck && map->orders[0].count == 5);
        CHECK(map->orders[1].type == map->bus && map->orders[1].count == 4);
        // Another click on the same row must not erase its identical successor.
        CHECK(!map->Apply(first) && !map->Apply(second) && map->Length() == 2);
    }

    a.Init(false);
    b.Init(true);
    CHECK(b.Apply(second) && a.Apply(second));
    CHECK(!b.Apply(first) && !a.Apply(first));
    a.Init(false);
    a.orders[1].variant++;
    CHECK(!a.Apply(first) && a.Length() == 3);
    a.orders[1].variant--;
    a.orders[1].type = a.truck; // bus is still present in the next row
    CHECK(!a.Apply(first) && a.Length() == 3);
    a.orders[1].type = a.bus;
    inArea = false;
    CHECK(!a.Apply(first) && a.Length() == 3);
    inArea = true;
    *(unsigned*)a.factory = 99;
    CHECK(!a.Apply(first) && a.Length() == 3);

    // Never issue a removal for an empty or unterminated name.
    a.Init(false);
    a.Select();
    submissions = 0;
    *(char*)(a.bus + TYPE_NAME) = 0;
    CHECK(Capture((U64)a.factory, ENTRY_BYTES, 0) && !submissions);
    memset((void*)(a.bus + TYPE_NAME), 'a', 64);
    CHECK(Capture((U64)a.factory, ENTRY_BYTES, 0) && !submissions);
    CHECK(a.Length() == 3);
    // A name using all but the terminator byte must match at the last letter.
    *(char*)(a.bus + TYPE_NAME + 63) = 0;
    PlanMsg longName = a.Click();
    *(char*)(a.bus + TYPE_NAME + 62) = 'b';
    CHECK(!a.Apply(longName) && a.Length() == 3);
    *(char*)(a.bus + TYPE_NAME + 62) = 'a';
    CHECK(a.Apply(longName) && a.Length() == 2);
    return failures != 0;
}

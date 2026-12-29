// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\depot_orders.cpp lockstep\world_refs.cpp /link /OPT:REF
// depot_orders.exe
// Exercise actual depot replay, including all skip paths, with synthetic game calls.
#include "host.h"
static struct Game {
    BYTE* operator+(size_t offset) const;
} game;
#define g_exeBase game
#include "../lockstep/route_tools.cpp"
#undef g_exeBase

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s [%s]\n", __LINE__, #x, logLine); } } while (0)
static char logLine[4096];
void Logf(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vsnprintf(logLine, sizeof(logLine), fmt, args);
    va_end(args);
}
static bool Has(const char* text) { return strstr(logLine, text) != nullptr; }
bool Commands_BuildingInArea(U64) { return true; }
bool Commands_VehicleInArea(U64) { return true; }
bool Commands_LineInArea(U64) { return true; }
bool Commands_PointInArea(const float*, bool) { return true; }
bool Commands_TakeLocal() { return false; }
void Commands_Submit(int, const void*, size_t) { abort(); }

alignas(8) static BYTE image[WORLD_RVA + 0x13000], depot[0x600], depotType[0xA00], customs[8];
static U64 buildings[] = { (U64)depot, (U64)customs };
struct Vehicle {
    alignas(8) BYTE body[0x1B00], type[0x7B00], flags[0x260];
    bool unusable, incompatible, full;
    unsigned& Category() { return *(unsigned*)(type + 0x294); }
    U64& Registered() { return *(U64*)(body + 0x4F8); }
    U64& Destination() { return *(U64*)(body + 0x600); }
};
static Vehicle fleet[8];
static U64 vehicles[8], dispatch[8];
static int berth, sent, rerouted, results, unloaded, slotChecks;
static bool fits, atHome;
static unsigned char Unusable(U64 v) { return ((Vehicle*)v)->unusable; }
static unsigned char Allowed(U64, U64, U64 type, U64, U64)
{
    return !((Vehicle*)(type - offsetof(Vehicle, type)))->incompatible;
}
static unsigned char Available(U64, U64, U64 type, U64, U64)
{
    ++slotChecks;
    return !((Vehicle*)(type - offsetof(Vehicle, type)))->full;
}
static unsigned char Linked(U64, U64, U64, U64) { return 1; }
static int Berth(U64, U64) { return berth; }
static unsigned char Fits(U64, float, U64, int) { return fits; }
static unsigned char AtHome(U64, U64) { return atHome; }
static void Unload(U64) { ++unloaded; }
static void Route(U64, U64, U64 v, U64)
{
    CHECK(((Vehicle*)v)->Destination() == (U64)depot);
    ++rerouted;
}
static void Send(U64 v, U64 target)
{
    CHECK(target == (U64)depot);
    dispatch[sent++] = v;
}
static void Result(U64 v, U64 target, int*, int*)
{
    CHECK(target == (U64)depot && v == dispatch[results]);
    ++results;
}
BYTE* Game::operator+(size_t offset) const
{
    switch (offset) {
    case 0x68B2B0: return (BYTE*)Unusable;
    case 0x3E2900: return (BYTE*)Allowed;
    case 0x3E3F40: return (BYTE*)Available;
    case 0x3BB640: return (BYTE*)Linked;
    case 0x3A38F0: return (BYTE*)Berth;
    case 0x3A3830: return (BYTE*)Fits;
    case 0x6DE260: return (BYTE*)Unload;
    case 0x1AA540: return (BYTE*)AtHome;
    case 0x1AE130: return (BYTE*)Route;
    case 0x6B7070: return (BYTE*)Send;
    case 0x6B7420: return (BYTE*)Result;
    case WORLD_RVA: return image + WORLD_RVA;
    default: abort();
    }
}

static DepotMsg order;
static void Replay(unsigned count, bool made, const char* outcome)
{
    sent = rerouted = results = unloaded = slotChecks = 0;
    logLine[0] = 0;
    order.count = count;
    CHECK(RouteTools_ApplyCommand(&order, sizeof(order)) == made);
    CHECK(Has(outcome) && !Has(": done"));
    CHECK(sent == results);
    if (!made) CHECK(!sent && !rerouted && !unloaded);
}

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&host);
    g_ready = 1;
    *(unsigned*)depot = 42;
    *(BYTE**)(depot + 0x318) = depotType;
    *(U64**)(World() + 0x11B08) = buildings;
    *(U64**)(World() + 0x11B10) = buildings + 2;
    *(U64**)(World() + 0x12810) = vehicles;
    *(U64**)(World() + 0x12818) = vehicles + 8;
    order.kind = ROUTE_DEPOT;
    CHECK(Ref_Building((U64)depot, order.depot));
    for (unsigned i = 0; i < 8; ++i) {
        Vehicle& v = fleet[i];
        vehicles[i] = (U64)v.body;
        *(unsigned*)(v.body + 4) = 100 + i;
        *(BYTE**)(v.body + 0x1708) = v.type;
        *(BYTE**)(v.body + 0x1710) = v.flags;
        v.Category() = 1;
        CHECK(Ref_Vehicle(vehicles[i], order.vehicles[i]));
    }
    Vehicle& v = fleet[0];
    v.full = true;
    Replay(1, false, ": no action");
    CHECK(Has("slot check failed=1") && slotChecks == 1);
    puts(logLine);
    v.full = false;
    v.incompatible = true;
    Replay(1, false, "incompatible type=1");
    CHECK(slotChecks == 0);
    v.incompatible = false;
    v.Registered() = (U64)depot;
    Replay(1, false, "already registered=1");
    v.Registered() = (U64)customs;
    Replay(1, true, ": destination recorded");
    CHECK(Has("destination only (no current route)=1") && Has("0 sent"));
    CHECK(v.Destination() == (U64)depot && !sent && !rerouted);
    puts(logLine);
    *(U64*)(v.body + 0x1AD0) = 1;
    Replay(1, true, ": orders sent");
    CHECK(rerouted == 1 && !sent && Has("1 sent"));
    atHome = true;
    Replay(1, true, ": orders sent");
    CHECK(!rerouted && sent == 1);

    v.Registered() = 0;
    v.flags[0x25C] = 1;
    *(float*)(v.type + 0x7A78) = 3;
    Replay(1, false, "linked limit=1");
    v.flags[0x25C] = 0;
    v.Category() = 6;
    berth = -1;
    Replay(1, false, "no berth=1");
    berth = 1;
    Replay(1, false, "berth size=1");
    v.Category() = 8;
    *(U64*)(v.body + 0xC80) = 1;
    Replay(1, false, "aircraft state=1");
    v.Category() = 10;
    *(unsigned*)(v.body + 0x1A04) = 3;
    Replay(1, true, ": orders sent");
    CHECK(unloaded == 1 && sent == 1);
    v.Category() = 1;
    *(unsigned*)(depotType + 0x360) = 0x2B;
    *(U64*)(v.body + 0x490) = 1;
    Replay(1, false, "depot 0x2B restriction=1");
    *(unsigned*)(depotType + 0x360) = 0;

    // Same native checks and last-first dispatch even in a mixed batch.
    atHome = false;
    fleet[1].unusable = fleet[2].unusable = true;
    fleet[3].full = true;
    fleet[4].Category() = 6;
    fleet[5].Registered() = (U64)customs;
    fleet[6].Registered() = (U64)depot;
    Replay(8, true, ": partial");
    CHECK(Has("8 listed, 2 sent") && Has("destination only (no current route)=1"));
    CHECK(Has("unusable=2") && Has("slot check failed=1") && Has("batch type=1") && Has("already registered=1"));
    CHECK(sent == 2 && dispatch[0] == vehicles[7] && dispatch[1] == vehicles[0]);
    puts(logLine);
    // A stale identity is a whole-command failure before any game call.
    ++order.vehicles[0].check;
    Replay(8, false, "a vehicle is gone");
    CHECK(!slotChecks);
    printf("depot orders: %d failure(s)\n", failures);
    return failures != 0;
}

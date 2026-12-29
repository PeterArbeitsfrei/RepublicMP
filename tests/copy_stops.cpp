// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\copy_stops.cpp lockstep\world_refs.cpp /link /OPT:REF
// copy_stops.exe
// Replay queued copies with real world references and preallocated lists.
// Game routines are stand-ins. Both commands are prepared before either runs.
#include "host.h"
static struct Game {
    BYTE* operator+(size_t offset) const;
} game;
#define g_exeBase game
#include "../lockstep/link_tools.cpp"
#undef g_exeBase

alignas(8) static BYTE image[WORLD_RVA + 0x12820];
void Logf(const char*, ...) {}
bool Commands_TakeLocal() { abort(); }
void Commands_Submit(int, const void*, size_t) { abort(); }
bool Commands_BuildingInArea(U64) { abort(); }
bool Commands_VehicleInArea(U64) { return true; }

static int failures;
#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); ++failures; } } while (0)
static void Refresh(U64, BYTE, BYTE, BYTE) {}
static void Stations(U64 v, size_t n) { *(U64*)(v + 8) = Q(v) + n * 8; }
static void Records(U64 v, size_t n) { *(U64*)(v + 8) = Q(v) + n * 0x198; }
static void Reset(U64, U64 r) { memset((void*)r, 0, 0x198); }
static void CopyHalf(U64 to, U64 from) { memcpy((void*)to, (const void*)from, 0xC8); }
static void DropHalf(U64) {}
static U64 Init(U64 r) { return r; }
static void PushRecord(U64 v, U64 r)
{
    memcpy((void*)Q(v + 8), (const void*)r, 0x198);
    *(U64*)(v + 8) += 0x198;
}
static void Lines(U64, U64, U64, BYTE, U64) {}

BYTE* Game::operator+(size_t offset) const
{
    switch (offset) {
    case WORLD_RVA: return image + WORLD_RVA;
    case COPY_REFRESH_RVA: return (BYTE*)Refresh;
    case COPY_STATIONS_RVA: return (BYTE*)Stations;
    case COPY_RECORDS_RVA: return (BYTE*)Records;
    case COPY_RESET_RVA: return (BYTE*)Reset;
    case COPY_HALF_RVA: return (BYTE*)CopyHalf;
    case COPY_DROP_HALF_RVA: return (BYTE*)DropHalf;
    case RECORD_RVA: return (BYTE*)Init;
    case COPY_PUSH_RECORD_RVA: return (BYTE*)PushRecord;
    case COPY_LINES_RVA: return (BYTE*)Lines;
    default: abort();
    }
}

struct Vehicle {
    alignas(8) BYTE v[0xD40], records[4099][0x198];
    U64 stops[4099];
    void Set(unsigned id, int n, bool loop)
    {
        memset(this, 0, sizeof(*this));
        *(unsigned*)(v + 4) = id;
        v[0x5FD] = loop;
        *(U64*)(v + 0x680) = (U64)stops;
        Stations((U64)v + 0x680, n);
        *(U64*)(v + 0x638) = (U64)records;
        Records((U64)v + 0x638, n);
    }
    void CheckSize(int n)
    {
        CHECK(Q((U64)v + 0x688) == (U64)(stops + n));
        CHECK(Q((U64)v + 0x640) == (U64)(records + n));
    }
};
static Vehicle source, middle, target;
static U64 fleet[] = { (U64)source.v, (U64)middle.v, (U64)target.v };

static LinkMsg Copy(int from, int to)
{
    LinkMsg m = { MAGIC, KIND_COPY_STOPS };
    CHECK(Ref_Vehicle(fleet[from], m.source) && Ref_Vehicle(fleet[to], m.target));
    return m;
}

int main()
{
    ModHost mod = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&mod);
    g_vehicleReady = 1;
    *(U64**)(image + WORLD_RVA + 0x12810) = fleet;
    *(U64**)(image + WORLD_RVA + 0x12818) = fleet + 3;
    source.Set(1, 4096, false);
    for (int i = 0; i < 4096; ++i) source.stops[i] = 1000 + i;
    source.records[4095][1] = 27;
    source.records[4095][0xC9] = 31;
    middle.Set(2, 1, true);
    middle.stops[0] = 17;
    target.Set(3, 1, false);
    LinkMsg first = Copy(0, 1), second = Copy(1, 2);
    CHECK(LinkTools_ApplyCommand(&first, sizeof(first)));
    middle.CheckSize(4097);
    CHECK(middle.stops[4096] == 17 && middle.v[0x5FD]);
    for (int loop = 0; loop <= 1; ++loop) {
        target.Set(3, 1, loop != 0);
        target.stops[0] = 23;
        bool made = LinkTools_ApplyCommand(&second, sizeof(second));
        printf("Copy from a 4097-stop loop: %s\n", made ? "made" : "refused");
        CHECK(made);
        target.CheckSize(4096 + loop);
        CHECK(!memcmp(target.stops, source.stops, 4096 * 8));
        CHECK(target.records[4095][1] == 27 && target.records[4095][0xC9] == 31);
        if (loop) CHECK(target.stops[4096] == 23 && *(int*)(target.v + 0x698) == 4096);
    }

    // A 4097th transferable stop is still over the limit, with or without a tail.
    for (int loop = 0; loop <= 1; ++loop) {
        source.Set(1, 4097 + loop, loop != 0);
        target.Set(3, 1, false);
        target.stops[0] = 99;
        LinkMsg tooLong = Copy(0, 2);
        CHECK(!LinkTools_ApplyCommand(&tooLong, sizeof(tooLong)));
        target.CheckSize(1);
        CHECK(target.stops[0] == 99);
    }
    // An empty source with the loop flag cannot supply a tail.
    source.Set(1, 0, true);
    CHECK(!LinkTools_ApplyCommand(&first, sizeof(first)));
    middle.CheckSize(4097);
    return failures != 0;
}
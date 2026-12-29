// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\cargo_long_routes.cpp lockstep\world_refs.cpp
// cargo_long_routes.exe
// Two players edit the same route before either command runs.
#define NOMINMAX
#include "host.h"
alignas(8) static BYTE image[0xA55000];
static struct Game {
    BYTE* operator+(size_t offset) const;
    BYTE operator[](size_t offset) const { return image[offset]; }
} game;
#define g_exeBase game
#include "../lockstep/cargo_settings.cpp"
#undef g_exeBase

static int failures;
#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); ++failures; } } while (0)
using Command = std::vector<BYTE>;
static std::vector<Command> commands;
void Logf(const char*, ...) {}
bool Commands_TakeUi() { return true; }
bool Commands_VehicleInArea(U64) { return true; }
bool Commands_BuildingInArea(U64) { return true; }
U64 Commands_ApplyEpoch() { return 0; }
unsigned Determinism_WorldLoads() { return 1; }
bool Determinism_WorldLoading() { return false; }
void Commands_Submit(int kind, const void* data, size_t n)
{
    CHECK(kind == LS_CMD_CARGO_SETTINGS);
    commands.emplace_back((const BYTE*)data, (const BYTE*)data + n);
}

// The fixtures have at most one resource pair per half. Keep each peer's
// backing storage when the game would copy that list from the stand-in.
static void Destroy(U64, U64) {}
static U64 CopyHalf(U64 dst, U64 src)
{
    BYTE* owned = *(BYTE**)(dst + 8);
    memcpy((void*)dst, (const void*)src, HALF_BYTES);
    if (owned) {
        memcpy(owned, *(BYTE**)(src + 8), 16);
        SetVec((BYTE*)dst + 8, owned, 16);
    }
    return dst;
}
BYTE* Game::operator+(size_t offset) const
{
    if (offset == DESTROY_RVA) return (BYTE*)Destroy;
    if (offset == COPY_RVA) return (BYTE*)CopyHalf;
    return image + offset;
}

struct Peer {
    alignas(8) BYTE vehicle[0x6A0], stops[4097][RECORD_BYTES], resources[2][RESOURCE_STRIDE], window[0x600];
    unsigned first = 11, last = 12;
    U64 stations[4097], buildings[2];
    U64 vehicleRef, windowRef, pair[2];

    void Show(unsigned count)
    {
        vehicleRef = (U64)vehicle;
        windowRef = (U64)window;
        *(unsigned*)(vehicle + 4) = 57;
        *(U64*)(window + WINDOW_OBJECT) = vehicleRef;
        *(unsigned*)(window + WINDOW_KIND) = VEHICLE_WINDOW;
        SetVec(image + WINDOWS_RVA, &windowRef, 8);
        SetVec(World() + VEHICLES_OFFSET, &vehicleRef, 8);
        SetVec(World() + RESOURCES, resources, sizeof(resources));
        buildings[0] = (U64)&first;
        buildings[1] = (U64)&last;
        SetVec(World() + BUILDINGS_OFFSET, buildings, sizeof(buildings));
        for (unsigned i = 0; i < count; ++i) stations[i] = buildings[i == count - 1];
        SetVec(vehicle + 0x680, stations, count * 8);
        SetVec(vehicle + STOPS_LIST, stops, count * RECORD_BYTES);
    }
    unsigned& Percent(unsigned i, unsigned half) { return *(unsigned*)(stops[i] + half * HALF_BYTES + 4); }
    void Init(unsigned count)
    {
        memset(stops, 0, sizeof(stops));
        pair[0] = (U64)resources[0];
        pair[1] = 17;
        SetVec(stops[count - 1] + HALF_BYTES + 8, pair, sizeof(pair));
    }
};

static Peer host, guest;
static void Edit(unsigned count)
{
    commands.clear();
    host.Init(count);
    guest.Init(count);
    host.Show(count);
    CargoSettings_Before(false);
    host.Percent(0, 0) = 30;
    CargoSettings_After(false);

    guest.Show(count);
    CargoSettings_Before(false);
    guest.Percent(count - 1, 1) = 80;
    guest.pair[0] = (U64)guest.resources[1];
    guest.pair[1] = 92;
    CargoSettings_After(false);
    printf("%u stops: host %u, guest %u before replay, %zu commands\n", count, host.Percent(0, 0),
           guest.Percent(count - 1, 1), commands.size());
    CHECK(host.Percent(0, 0) == 0 && guest.Percent(count - 1, 1) == 0);
    CHECK(guest.pair[0] == (U64)guest.resources[0] && guest.pair[1] == 17);
    CHECK(commands.size() == 2);
    if (commands.size() != 2) return;

    for (Peer* p : { &host, &guest }) {
        p->Show(count - 1); // another command changed the route length
        CHECK(!CargoSettings_ApplyCommand(commands[0].data(), commands[0].size()));
        CHECK(p->Percent(0, 0) == 0);
        p->Show(count);
        for (const auto& c : commands) CHECK(CargoSettings_ApplyCommand(c.data(), c.size()));
        for (unsigned i = 0; i < count; i++) {
            CHECK(p->Percent(i, 0) == (i == 0 ? 30u : 0u));
            CHECK(p->Percent(i, 1) == (i == count - 1 ? 80u : 0u));
        }
        CHECK(p->pair[0] == (U64)p->resources[1] && p->pair[1] == 92);
    }
}

int main()
{
    ModHost mod = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&mod);
    g_ready = 1;
    image[DOWN_RVA] = 1;
    Edit(256);
    Edit(257);
    Edit(1024);
    Edit(1025);
    Edit(4096); // copy tool's source limit
    Edit(4097); // the target can also keep its loop's last stop
    return failures != 0;
}

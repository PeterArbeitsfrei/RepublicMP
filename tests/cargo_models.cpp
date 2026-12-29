// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\cargo_models.cpp lockstep\world_refs.cpp /link /OPT:REF
// cargo_models.exe
// Carry a cargo pair and an advanced vehicle filter through capture and replay.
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
static std::vector<BYTE> packet;
void Logf(const char*, ...) {}
bool Commands_TakeUi() { return true; }
bool Commands_VehicleInArea(U64) { return true; }
bool Commands_BuildingInArea(U64) { return true; }
U64 Commands_ApplyEpoch() { return 0; }
unsigned Determinism_WorldLoads() { return 1; }
bool Determinism_WorldLoading() { return false; }
void Commands_Submit(int kind, const void* data, size_t n)
{
    CHECK(kind == LS_CMD_CARGO_SETTINGS && packet.empty());
    packet.assign((const BYTE*)data, (const BYTE*)data + n);
}

static void Destroy(U64, U64) {}
static U64 CopyHalf(U64 dst, U64 src)
{
    // The native copy owns its destination storage. Here both lists keep fixed lengths.
    memcpy(*(void**)(dst + 8), *(void**)(src + 8), 16);
    memcpy(*(void**)(dst + 0x68), *(void**)(src + 0x68), 32);
    return dst;
}
BYTE* Game::operator+(size_t offset) const
{
    if (offset == DESTROY_RVA) return (BYTE*)Destroy;
    if (offset == COPY_RVA) return (BYTE*)CopyHalf;
    return image + offset;
}

struct Peer {
    alignas(8) BYTE types[2][0x9F08], resources[2][0x340], window[0x600], vehicle[0x6A0], stop[0x198];
    U64 vehicleRef, windowRef, pair[2], filter[4];
    void Show(const char* a, const char* b)
    {
        strcpy_s((char*)types[0] + 0x200, 64, a);
        strcpy_s((char*)types[1] + 0x200, 64, b);
        SetVec(World() + 0x12840, types, sizeof(types));
        SetVec(World() + 0xC2B0, resources, sizeof(resources));
        vehicleRef = (U64)vehicle;
        windowRef = (U64)window;
        *(unsigned*)(vehicle + 4) = 57;
        *(U64*)(window + WINDOW_OBJECT) = vehicleRef;
        *(unsigned*)(window + WINDOW_KIND) = VEHICLE_WINDOW;
        SetVec(image + WINDOWS_RVA, &windowRef, 8);
        SetVec(World() + VEHICLES_OFFSET, &vehicleRef, 8);
        SetVec(vehicle + STOPS_LIST, stop, sizeof(stop));
        SetVec(stop + 8, pair, sizeof(pair));
        SetVec(stop + 0x68, filter, sizeof(filter));
    }

    void Replay(int truck)
    {
        CHECK(CargoSettings_ApplyCommand(packet.data(), packet.size()));
        CHECK(pair[0] == (U64)types[truck] && pair[1] == 41);
        CHECK(filter[0] == (U64)types[1 - truck] && filter[1] == (U64)types[truck]);
        CHECK(filter[2] == 0 && filter[3] == (U64)resources[1]);
    }
};
static Peer host, guest;

int main()
{
    ModHost mod = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&mod);
    g_ready = 1;
    image[DOWN_RVA] = 1;
    host.Show("truck", "bus");
    CargoSettings_Before(false);
    host.pair[0] = (U64)host.types[0];
    host.pair[1] = 41;
    host.filter[0] = (U64)host.types[1];
    host.filter[1] = (U64)host.types[0];
    host.filter[3] = (U64)host.resources[1];
    CargoSettings_After(false);
    CHECK(host.pair[0] == 0 && host.pair[1] == 0 && host.filter[0] == 0);
    if (packet.empty()) return 1;
    host.Replay(0);
    guest.Show("bus", "truck");
    guest.Replay(1);
    if (guest.pair[0]) printf("guest cargo model: %s\n", (char*)guest.pair[0] + 0x200);
    guest.pair[0] = guest.filter[0] = 0;
    guest.Show("bus", "bus");
    CHECK(!CargoSettings_ApplyCommand(packet.data(), packet.size()));
    CHECK(guest.pair[0] == 0 && guest.filter[0] == 0);
    guest.Show("truck", "tram");
    CHECK(!CargoSettings_ApplyCommand(packet.data(), packet.size()));
    CHECK(guest.pair[0] == 0 && guest.filter[0] == 0);
    guest.Show("bus", "truck");
    CHECK(!CargoSettings_ApplyCommand(packet.data(), packet.size() - 1));
    CHECK(guest.pair[0] == 0 && guest.filter[0] == 0);
    return failures != 0;
}

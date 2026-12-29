// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS tests\vehicle_world.cpp lockstep\world_refs.cpp determinism\state_hash.cpp /link /OPT:REF
// vehicle_world.exe
// Real interface comparison, replay and vehicle hash on two synthetic fleets.
#include "../lockstep/vehicle_switches.cpp"
#include "../determinism/state_hash.h"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static unsigned loads = 1;
static bool loading;
static U64 epoch;
static std::vector<SwitchMsg> sent;
alignas(8) static BYTE image[0xA55000];

void Logf(const char*, ...) {}
bool Host_LowHeapPointer(U64) { return false; }
bool Commands_TakeUi() { return true; }
bool Commands_VehicleInArea(U64) { return true; }
U64 Commands_ApplyEpoch() { return epoch; }
unsigned Determinism_WorldLoads() { return loads; }
bool Determinism_WorldLoading() { return loading; }
bool Wallets_Read(double*, double*, double*, double*) { return false; }
int Profile_GetInt(const char*, const char*, int def) { return def; }
void Profile_SetInt(const char*, const char*, int) {}
bool ReadablePtr(const void*, size_t) { return false; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_VEHICLE_SWITCH || size != sizeof(SwitchMsg)) abort();
    sent.push_back(*(const SwitchMsg*)data);
}

struct Fleet {
    alignas(8) BYTE vehicle[VEHICLE_BYTES] = {}, stop[STOP_BYTES] = {}, cargo[CARGO_BYTES] = {};
    BYTE* list[1] = { vehicle };
    Fleet()
    {
        *(BYTE**)(vehicle + STOPS_LIST) = stop;
        *(BYTE**)(vehicle + STOPS_LIST + 8) = stop + STOP_BYTES;
        *(BYTE**)(vehicle + CARGO_LIST) = cargo;
        *(BYTE**)(vehicle + CARGO_LIST + 8) = cargo + CARGO_BYTES;
        *(unsigned*)(vehicle + 4) = 31;
    }
    void Select()
    {
        *(BYTE***)(World() + VEHICLES_OFFSET) = list;
        *(BYTE***)(World() + VEHICLES_OFFSET + 8) = list + 1;
    }
    void Set(unsigned value)
    {
        *(unsigned*)(vehicle + 0x658) = *(unsigned*)(stop + 4) = value;
        *(float*)(cargo + 8) = (float)value;
    }
    bool Has(unsigned value)
    {
        return *(unsigned*)(vehicle + 0x658) == value && *(unsigned*)(stop + 4) == value &&
               *(float*)(cargo + 8) == (float)value;
    }
    U64 Hash()
    {
        Select();
        StateSummary state;
        CHECK(StateHash_Compute(&state) && state.vehicles == 1);
        return state.hashVehicles;
    }
    void Replay()
    {
        Select();
        for (const auto& m : sent) CHECK(VehicleSwitches_ApplyCommand(&m, sizeof(m)));
    }
};

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    VehicleSwitches_Bind(&host);
    WorldRefs_Bind(&host);
    StateHash_Bind(&host);
    BYTE* buildings[1] = {};
    *(BYTE***)(World() + 0x11B08) = *(BYTE***)(World() + 0x11B10) = buildings;
    Fleet local, peer;
    local.Select();

    // Sample unclicked interface writes. They must stay excluded in this world.
    for (unsigned i = 1; i <= SAMPLE_EVERY; ++i) {
        VehicleSwitches_Before(false);
        if (i == SAMPLE_EVERY) local.Set(1);
        VehicleSwitches_After(false);
    }
    image[PRESS_RVA] = 1;
    VehicleSwitches_Before(false);
    local.Set(0);
    VehicleSwitches_After(false);
    CHECK(sent.empty() && local.Has(0));

    // In a fresh world the same offsets are real edits. Neither PC should
    // see them before replay, and both must see them afterwards.
    ++loads;
    VehicleSwitches_Before(false);
    local.Set(1);
    VehicleSwitches_After(false);
    CHECK(sent.size() == 3 && local.Has(0));
    CHECK(local.Hash() == peer.Hash());
    local.Replay();
    peer.Replay();
    CHECK(local.Has(1) && peer.Has(1) && local.Hash() == peer.Hash());

    // Loading can begin during the menu pass. Never roll back the new
    // vehicle to an old id, even if its storage was reused at the same address.
    sent.clear();
    local.Select();
    VehicleSwitches_Before(false);
    ++loads;
    *(unsigned*)(local.vehicle + 4) = *(unsigned*)(peer.vehicle + 4) = 42;
    VehicleSwitches_After(false);
    CHECK(sent.empty() && *(unsigned*)(local.vehicle + 4) == 42);
    CHECK(local.Hash() == peer.Hash());

    sent.clear();
    local.Select();
    loading = true;
    VehicleSwitches_Before(false);
    local.Set(0);
    VehicleSwitches_After(false);
    CHECK(sent.empty() && local.Has(0));
    loading = false;
    VehicleSwitches_Before(false);
    loading = true;
    local.Set(1);
    VehicleSwitches_After(false);
    CHECK(sent.empty() && local.Has(1));
    loading = false;
    VehicleSwitches_Before(false);
    ++epoch;
    local.Set(0);
    VehicleSwitches_After(false);
    CHECK(sent.empty() && local.Has(0));
    printf("vehicle world: %d failure(s)\n", failures);
    return failures != 0;
}

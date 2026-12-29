// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\fleet_windows.cpp lockstep\world_refs.cpp
// fleet_windows.exe
// Exercise the actual UI capture, rollback and replay on two sparse vehicle lists.
#define NOMINMAX
#include "../lockstep/vehicle_switches.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<SwitchMsg> sent;
static U64 epoch;
void Logf(const char*, ...) {}
bool Host_LowHeapPointer(U64) { return false; }
bool Commands_TakeUi() { return true; }
bool Commands_VehicleInArea(U64) { return true; }
U64 Commands_ApplyEpoch() { return epoch; }
unsigned Determinism_WorldLoads() { return 1; }
bool Determinism_WorldLoading() { return false; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_VEHICLE_SWITCH || size != sizeof(SwitchMsg)) abort();
    sent.push_back(*(const SwitchMsg*)data);
}

struct Vehicle {
    alignas(8) BYTE body[VEHICLE_BYTES], stop[STOP_BYTES], cargo[CARGO_BYTES];
    void Init(unsigned id)
    {
        *(unsigned*)(body + 4) = id;
        *(BYTE**)(body + STOPS_LIST) = stop;
        *(BYTE**)(body + STOPS_LIST + 8) = stop + sizeof(stop);
        *(BYTE**)(body + CARGO_LIST) = cargo;
        *(BYTE**)(body + CARGO_LIST + 8) = cargo + sizeof(cargo);
    }
    unsigned& Spacing() { return *(unsigned*)(body + 0x658); }
    unsigned& Option() { return *(unsigned*)(stop + 4); }
    float& Amount() { return *(float*)(cargo + 8); }
};
static Vehicle local[4], peer[4], foreign;
alignas(8) static BYTE image[0xA55000], window[6][0x600];
static BYTE* list[16385];
static BYTE* windows[] = { window[0], window[1], window[2], window[0], window[3], window[4] };

static void Select(Vehicle* fleet)
{
    list[0] = fleet[0].body;
    list[8000] = fleet[1].body;
    list[16384] = fleet[2].body;
    list[10] = fleet[3].body;
}
static void Show(int index, Vehicle& v, unsigned kind = 1)
{
    *(BYTE**)(window[index] + 0x240) = v.body;
    *(unsigned*)(window[index] + 0x248) = kind;
}

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&host);
    VehicleSwitches_Bind(&host);
    for (unsigned i = 0; i < 4; i++) {
        local[i].Init(20 + i);
        peer[i].Init(20 + i);
    }
    Select(local);
    *(BYTE***)(World() + VEHICLES_OFFSET) = list;
    *(BYTE***)(World() + VEHICLES_OFFSET + 8) = list + 16385;
    *(BYTE***)(image + 0x9E19D0) = windows;
    *(BYTE***)(image + 0x9E19D8) = windows + 6;
    Show(0, local[2]); // Beyond the old limit, open twice.
    Show(1, local[0]);
    *(unsigned*)(window[2] + 0x248) = 0xD;
    *(BYTE**)(window[2] + 0x5C8) = window[5];
    Show(5, local[1]); // Picker's parent, absent from the window list.
    Show(3, foreign);  // Vehicle window with no match in the current world.
    Show(4, local[3], 2); // A different window kind.

    image[PRESS_RVA] = 1;
    VehicleSwitches_Before(false);
    CHECK(g_snaps.size() == 3);
    local[0].Spacing() = 1;
    local[1].Option() = 7;
    local[2].Amount() = 12;
    local[3].Spacing() = foreign.Spacing() = 2;
    VehicleSwitches_After(false);
    CHECK(!local[0].Spacing() && !local[1].Option() && !local[2].Amount());
    CHECK(local[3].Spacing() == 2 && foreign.Spacing() == 2);
    CHECK(sent.size() == 3);
    for (Vehicle* side : { local, peer }) {
        Select(side);
        for (const auto& m : sent) CHECK(VehicleSwitches_ApplyCommand(&m, sizeof(m)));
        CHECK(side[0].Spacing() == 1 && side[1].Option() == 7 && side[2].Amount() == 12);
    }

    // A small fleet must still be covered without any open window.
    *(BYTE***)(image + 0x9E19D8) = windows;
    *(BYTE***)(World() + VEHICLES_OFFSET + 8) = list + 1;
    peer[0].Spacing() = 1;
    sent.clear();
    VehicleSwitches_Before(false);
    peer[0].Spacing() = 0;
    VehicleSwitches_After(false);
    CHECK(sent.size() == 1 && sent[0].vehicle.place == 0 && peer[0].Spacing() == 1);
    sent.clear();
    VehicleSwitches_Before(false);
    ++epoch;
    peer[0].Spacing() = 0;
    VehicleSwitches_After(false);
    CHECK(sent.empty() && !peer[0].Spacing());
    printf("fleet windows: %d failure(s)\n", failures);
    return failures != 0;
}

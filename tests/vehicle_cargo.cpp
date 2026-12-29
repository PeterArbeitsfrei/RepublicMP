// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS tests\vehicle_cargo.cpp lockstep\world_refs.cpp determinism\state_hash.cpp /link /OPT:REF
// vehicle_cargo.exe
// Two Advanced setup windows edit the same vehicle before either command runs.
#include "../lockstep/vehicle_switches.cpp"
#include "../determinism/state_hash.h"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<SwitchMsg> sent;
alignas(8) static BYTE image[0xA55000], win[0x600], picker[0x600];
static BYTE* windows[] = {win};

void Logf(const char*, ...) {}
bool Host_LowHeapPointer(U64) { return false; }
bool Commands_TakeUi() { return true; }
bool Commands_VehicleInArea(U64) { return true; }
U64 Commands_ApplyEpoch() { return 0; }
unsigned Determinism_WorldLoads() { return 1; }
bool Determinism_WorldLoading() { return false; }
bool Wallets_Read(double*, double*, double*, double*) { return false; }
int Profile_GetInt(const char*, const char*, int def) { return def; }
void Profile_SetInt(const char*, const char*, int) {}
bool ReadablePtr(const void*, size_t) { return false; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_VEHICLE_SWITCH || size != sizeof(SwitchMsg)) abort();
    sent.push_back(*(const SwitchMsg*)data);
}

struct Cargo {
    const char* resource;
    float amount, other;
};
static_assert(sizeof(Cargo) == CARGO_BYTES);

struct Vehicle {
    alignas(8) BYTE body[VEHICLE_BYTES] = {};
    char name[8] = "steel";
    std::vector<Cargo> rows;
    void Init(unsigned id, unsigned count)
    {
        rows.assign(count, {name, 0, 0});
        *(unsigned*)(body + 4) = id;
        *(Cargo**)(body + CARGO_LIST) = rows.data();
        *(Cargo**)(body + CARGO_LIST + 8) = rows.data() + count;
    }
    void Select()
    {
        static BYTE* list[1];
        list[0] = body;
        *(BYTE***)(World() + VEHICLES_OFFSET) = list;
        *(BYTE***)(World() + VEHICLES_OFFSET + 8) = list + 1;
        *(BYTE**)(win + 0x240) = body;
    }
    U64 Hash()
    {
        Select();
        StateSummary s;
        CHECK(StateHash_Compute(&s) && s.vehicles == 1);
        return s.hashVehicles;
    }
};

static void Concurrent(unsigned count)
{
    Vehicle a, b;
    a.Init(5, count);
    b.Init(5, count);
    sent.clear();
    *(BYTE***)(World() + 0xCAC8) = windows + 1;
    windows[0] = win;
    a.Select();
    VehicleSwitches_Before(false);
    a.rows[0].amount = 12;
    VehicleSwitches_After(false);
    CHECK(a.rows[0].amount == 0 && sent.size() == 1);
    CHECK(a.Hash() == b.Hash());

    windows[0] = picker; // Only the picker is in the window list here.
    b.Select();
    VehicleSwitches_Before(false);
    b.rows.back().amount = 32;
    VehicleSwitches_After(false);
    CHECK(b.rows.back().amount == 0 && sent.size() == 2);
    CHECK(a.Hash() == b.Hash());

    *(BYTE***)(World() + 0xCAC8) = windows; // Neither PC has a window open during replay.
    for (Vehicle* side : {&a, &b}) {
        side->Select();
        for (const auto& m : sent) {
            CHECK(m.kind == KIND_CARGO && m.records == count && m.count == 1);
            CHECK(VehicleSwitches_ApplyCommand(&m, sizeof(m)));
        }
        CHECK(side->rows.front().amount == 12 && side->rows.back().amount == 32);
        CHECK(side->rows.back().resource == side->name);
    }
    CHECK(a.Hash() == b.Hash());
    printf("%u rows, %zu commands, totals %.0f and %.0f\n", count, sent.size(),
           a.rows.front().amount + a.rows.back().amount, b.rows.front().amount + b.rows.back().amount);

    // An earlier ordered edit reshaped this list. Refuse the queued values.
    b.Init(5, count - 1);
    b.Select();
    for (const auto& m : sent) CHECK(!VehicleSwitches_ApplyCommand(&m, sizeof(m)));
    CHECK(!b.rows.front().amount && !b.rows.back().amount);
}

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    VehicleSwitches_Bind(&host);
    WorldRefs_Bind(&host);
    StateHash_Bind(&host);
    BYTE* buildings[1] = {};
    *(BYTE***)(World() + 0x11B08) = *(BYTE***)(World() + 0x11B10) = buildings;
    image[PRESS_RVA] = 1;
    *(BYTE***)(World() + 0xCAC0) = windows;
    *(unsigned*)(win + 0x248) = 1;
    *(unsigned*)(picker + 0x248) = 0xD;
    *(BYTE**)(picker + 0x5C8) = win;
    Concurrent(256);
    Concurrent(257);
    Concurrent(4096);

    // Every vehicle still gets its ordinary snapshot. Only the one shown
    // should add its 64 KiB long list to the frame's snapshot.
    static Vehicle fleet[128];
    BYTE* list[128];
    for (unsigned i = 0; i < 128; i++) {
        fleet[i].Init(i, 4096);
        list[i] = fleet[i].body;
    }
    *(BYTE***)(World() + VEHICLES_OFFSET) = list;
    *(BYTE***)(World() + VEHICLES_OFFSET + 8) = list + 128;
    *(BYTE***)(World() + 0xCAC8) = windows + 1;
    *(BYTE**)(win + 0x240) = fleet[100].body;
    VehicleSwitches_Before(false);
    CHECK(g_bytes.size() == 128 * VEHICLE_BYTES + 4096 * CARGO_BYTES);
    VehicleSwitches_After(false);
    printf("snapshot %zu bytes, %d failure(s)\n", g_bytes.size(), failures);
    return failures != 0;
}

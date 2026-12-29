// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\vehicle_names.cpp lockstep\world_refs.cpp
// vehicle_names.exe
// Vehicle window edits at the last entry of two separate sparse fleets.
#define NOMINMAX
#include "../lockstep/vehicle_switches.cpp"

static_assert(sizeof(SwitchMsg) == 744);
static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<SwitchMsg> sent;
static bool allowed = true;
void Logf(const char*, ...) {}
bool Host_LowHeapPointer(U64) { return false; }
bool Commands_TakeUi() { return true; }
bool Commands_VehicleInArea(U64) { return allowed; }
U64 Commands_ApplyEpoch() { return 1; }
unsigned Determinism_WorldLoads() { return 1; }
bool Determinism_WorldLoading() { return false; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_VEHICLE_SWITCH || size != sizeof(SwitchMsg)) abort();
    sent.push_back(*(const SwitchMsg*)data);
}

alignas(8) static BYTE image[0xA55000];
struct Fleet {
    alignas(8) BYTE vehicle[VEHICLE_BYTES];
    BYTE* list[16384];
    BYTE guard;

    wchar_t* Name() { return (wchar_t*)(vehicle + 0x10A); }
    void Write(const wchar_t* text, BYTE custom)
    {
        vehicle[0x108] = custom;
        memcpy(Name(), text, (wcslen(text) + 1) * sizeof(wchar_t));
    }
    void Init(const wchar_t* text, BYTE marker)
    {
        memset(vehicle, 0, sizeof(vehicle));
        *(unsigned*)(vehicle + 4) = 17;
        guard = marker;
        vehicle[0x107] = vehicle[0x109] = vehicle[0x18A] = vehicle[0x18B] = marker;
        Write(text, *text != 0);
        list[16383] = vehicle;
    }
    void Select()
    {
        *(BYTE***)(World() + VEHICLES_OFFSET) = list;
        *(BYTE***)(World() + VEHICLES_OFFSET + 8) = list + 16384;
    }
    SwitchMsg Edit(const wchar_t* text, BYTE custom)
    {
        Select();
        BYTE before[VEHICLE_BYTES];
        memcpy(before, vehicle, sizeof(before));
        sent.clear();
        VehicleSwitches_Before(false);
        Write(text, custom);
        VehicleSwitches_After(false);
        CHECK(!memcmp(before, vehicle, sizeof(before)));
        CHECK(sent.size() == 1 && sent.front().vehicle.place == 16383);
        return sent.empty() ? SwitchMsg{} : sent.front();
    }
};
static Fleet host, guest;

static void Replay(const SwitchMsg& m, const wchar_t* text, BYTE custom)
{
    wchar_t expected[64] = {};
    memcpy(expected, text, wcslen(text) * sizeof(wchar_t));
    for (Fleet* f : { &host, &guest }) {
        f->Select();
        CHECK(VehicleSwitches_ApplyCommand(&m, sizeof(m)));
        CHECK(!memcmp(f->Name(), expected, sizeof(expected)));
        CHECK(f->vehicle[0x108] == custom);
        CHECK(f->vehicle[0x107] == f->guard && f->vehicle[0x109] == f->guard);
        CHECK(f->vehicle[0x18A] == f->guard && f->vehicle[0x18B] == f->guard);
    }
}

int main()
{
    ModHost mod = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&mod);
    VehicleSwitches_Bind(&mod);
    image[ENTER_RVA] = 1;

    // +150 holds three letters and the terminator. Its high word 0x00000410
    // resembles a heap address even though these bytes are UTF-16.
    host.Init(L"", 0);
    guest.Init(L"", 0);
    wchar_t cyrillic[39] = {};
    for (int i = 0; i < 38; ++i) cyrillic[i] = L'\u0410';
    Replay(host.Edit(cyrillic, 1), cyrillic, 1);
    printf("38 letters: host %zu, guest %zu\n", wcsnlen_s(host.Name(), 64), wcsnlen_s(guest.Name(), 64));

    // Both players edit the same base before either command is made.
    host.Init(L"ABCD", 1);
    guest.Init(L"ABCD", 2);
    SwitchMsg first = host.Edit(L"XBCD", 1);
    SwitchMsg last = guest.Edit(L"ABCY", 1);
    guest.Select();
    ++*(unsigned*)(guest.vehicle + 4);
    CHECK(!VehicleSwitches_ApplyCommand(&first, sizeof(first)));
    --*(unsigned*)(guest.vehicle + 4);
    allowed = false;
    CHECK(!VehicleSwitches_ApplyCommand(&first, sizeof(first)));
    allowed = true;
    SwitchMsg bad = first;
    bad.count = 65;
    CHECK(!VehicleSwitches_ApplyCommand(&bad, sizeof(bad)));
    bad = first;
    bad.records = 2;
    CHECK(!VehicleSwitches_ApplyCommand(&bad, sizeof(bad)));
    bad = first;
    memset(bad.words, 1, sizeof(bad.words)); // no terminator
    CHECK(!VehicleSwitches_ApplyCommand(&bad, sizeof(bad)));
    CHECK(!wcscmp(guest.Name(), L"ABCD"));
    Replay(first, L"XBCD", 1);
    Replay(last, L"ABCY", 1);

    // Unchanged letters on the sender may be different on the other PC.
    host.Init(L"ABCD", 1);
    guest.Init(L"Other", 2);
    Replay(host.Edit(L"ABCY", 1), L"ABCY", 1);
    wchar_t longest[64] = {};
    for (int i = 0; i < 63; ++i) longest[i] = wchar_t(0x410 + i % 32);
    Replay(guest.Edit(longest, 1), longest, 1);
    Replay(host.Edit(longest, 0), longest, 0); // only the flag changed
    Replay(host.Edit(L"Short", 1), L"Short", 1);
    Replay(guest.Edit(L"", 0), L"", 0);

    // Ordinary switches share the edge words. Applying them must preserve
    // the receiver's flag, first letter and final terminator.
    host.Init(L"A", 0);
    host.Name()[63] = L'!'; // unused data after the first NUL
    guest.Init(longest, 0);
    guest.vehicle[0x108] = 0;
    host.Select();
    sent.clear();
    VehicleSwitches_Before(false);
    host.vehicle[0x109] = 3;
    host.vehicle[0x18A] = 4;
    VehicleSwitches_After(false);
    CHECK(!host.vehicle[0x109] && !host.vehicle[0x18A] && sent.size() == 1);
    guest.Select();
    for (const auto& m : sent) CHECK(VehicleSwitches_ApplyCommand(&m, sizeof(m)));
    CHECK(guest.vehicle[0x109] == 3 && guest.vehicle[0x18A] == 4);
    CHECK(!guest.vehicle[0x108] && !memcmp(guest.Name(), longest, sizeof(longest)));

    // A new vehicle now occupies the address in the snapshot.
    sent.clear();
    VehicleSwitches_Before(false);
    ++*(unsigned*)(guest.vehicle + 4);
    guest.Write(L"New", 1);
    VehicleSwitches_After(false);
    CHECK(sent.empty() && *(unsigned*)(guest.vehicle + 4) == 18);
    CHECK(guest.vehicle[0x108] == 1 && !wcscmp(guest.Name(), L"New"));
    return failures != 0;
}

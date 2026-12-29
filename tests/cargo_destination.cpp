// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\cargo_destination.cpp lockstep\world_refs.cpp
// cargo_destination.exe
// Replay a delayed cargo edit after another player changes a stop or link.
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

static int failures, sent;
static unsigned loads;
static bool loading;
unsigned Determinism_WorldLoads() { return loads; }
bool Determinism_WorldLoading() { return loading; }
#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); ++failures; } } while (0)
static std::vector<BYTE> command;
void Logf(const char*, ...) {}
bool Commands_TakeUi() { return true; }
bool Commands_VehicleInArea(U64) { return true; }
bool Commands_BuildingInArea(U64) { return true; }
U64 Commands_ApplyEpoch() { return 1; }
void Commands_Submit(int kind, const void* data, size_t n)
{
    CHECK(kind == LS_CMD_CARGO_SETTINGS);
    command.assign((const BYTE*)data, (const BYTE*)data + n);
    ++sent;
}

// Only the loading/unloading percentage changes. All seven lists stay empty.
static void Destroy(U64, U64) {}
static U64 CopyHalf(U64 dst, U64 src)
{
    memcpy((void*)dst, (const void*)src, HALF_BYTES);
    return dst;
}

BYTE* Game::operator+(size_t offset) const
{
    if (offset == DESTROY_RVA) return (BYTE*)Destroy;
    if (offset == COPY_RVA) return (BYTE*)CopyHalf;
    return image + offset;
}

enum Target { Empty, A, B, East, West, Signal1, Signal2 };
struct Peer {
    alignas(8) BYTE object[0xD60], records[2][RECORD_BYTES], links[2][24], window[0x5D0];
    alignas(8) BYTE network[0x2B0], nodes[2][16];
    unsigned ids[4];
    U64 buildings[3], stations[2], pointers[2], signals[2], vehicle, shown;

    void Show(int kind, Target first, Target last)
    {
        memset(this, 0, sizeof(*this));
        vehicle = (U64)object;
        *(unsigned*)object = 42;
        *(unsigned*)(object + 4) = 13;
        ids[1] = ~0u; // neither 0 nor UINT_MAX is a sentinel
        buildings[0] = vehicle;
        buildings[1] = (U64)&ids[0];
        buildings[2] = (U64)&ids[1];
        *(U64*)(World() + 0x11B00) = (U64)&ids[2];
        *(U64*)(World() + 0x11AF8) = (U64)&ids[3];
        *(U64*)(World() + 0xF908) = (U64)network;
        signals[0] = (U64)nodes[0];
        signals[1] = (U64)nodes[1];
        *(unsigned*)(nodes[1] + 4) = 25;
        SetVec(network + 0x298, signals, sizeof(signals));
        for (int i = 0; i < 2; ++i) {
            Target dest = i ? last : first;
            if (dest >= Signal1) *(U64*)(records[i] + 0x190) = signals[dest - Signal1];
            else if (dest != Empty) stations[i] = (U64)&ids[dest - A];
            pointers[i] = (U64)links[i];
            *(U64*)(links[i] + 8) = stations[i];
            *(U64*)(links[i] + LINK_RECORD) = (U64)records[i];
        }
        SetVec(object + STOPS_LIST, records, sizeof(records));
        SetVec(object + 0x680, stations, sizeof(stations));
        SetVec(object + LINKS_LIST, pointers, sizeof(pointers));
        SetVec(World() + VEHICLES_OFFSET, &vehicle, kind == KIND_STOP ? 8 : 0);
        SetVec(World() + BUILDINGS_OFFSET, buildings + (kind == KIND_STOP), kind == KIND_STOP ? 16 : 24);
        *(U64*)(window + WINDOW_OBJECT) = vehicle;
        *(unsigned*)(window + WINDOW_KIND) = kind == KIND_STOP ? VEHICLE_WINDOW : 0;
        shown = (U64)window;
        SetVec(image + WINDOWS_RVA, &shown, 8);
    }

    unsigned& Percent(int row) { return *(unsigned*)(records[row] + HALF_BYTES + 4); }
};
static Peer local, remote;

static void Edit(int kind, Target before, Target after, Target other, bool expect)
{
    local.Show(kind, before, B);
    sent = 0;
    CargoSettings_Before(false);
    local.Percent(0) = 75;
    CargoSettings_After(false);
    CHECK(sent == 1 && local.Percent(0) == 0);
    if (sent != 1) return;
    // Both peers execute the other player's route change first. Never search
    // for the old target elsewhere on the route, as loops may visit it twice.
    for (Peer* p : { &local, &remote }) {
        p->Show(kind, after, other);
        bool ok = CargoSettings_ApplyCommand(command.data(), command.size());
        printf("kind %d destination %d -> %d: accepted %d, first %u, second %u\n",
               kind, before, after, ok, p->Percent(0), p->Percent(1));
        CHECK(ok == expect);
        CHECK(p->Percent(0) == (expect ? 75u : 0u) && p->Percent(1) == 0);
    }
}

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&host);
    g_ready = 1;
    image[DOWN_RVA] = 1;
    for (int kind : { KIND_STOP, KIND_LINK }) {
        Edit(kind, A, B, A, false);
        Edit(kind, A, A, A, true);
        Edit(kind, B, B, A, true);
        Edit(kind, A, Empty, B, false);
        Edit(kind, Empty, A, B, false);
    }
    Edit(KIND_STOP, East, West, B, false);
    Edit(KIND_STOP, West, West, A, true);
    Edit(KIND_STOP, Signal1, Signal2, A, false);
    Edit(KIND_STOP, Signal1, Signal1, B, true);
    return failures != 0;
}

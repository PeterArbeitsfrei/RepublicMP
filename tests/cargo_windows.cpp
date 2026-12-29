// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\cargo_windows.cpp lockstep\world_refs.cpp
// cargo_windows.exe
// Exercise capture, rollback and replay on two sets of stops or building links.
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

static const int total = 17;
struct Peer {
    alignas(8) BYTE object[total][0xD60], records[total][RECORD_BYTES], links[total][24];
    U64 objects[total], pointers[total];
    void Show(int kind)
    {
        for (int i = 0; i < total; ++i) {
            objects[i] = (U64)object[i];
            if (kind == KIND_STOP) {
                *(unsigned*)(object[i] + 4) = i + 100;
                SetVec(object[i] + STOPS_LIST, records[i], RECORD_BYTES);
            } else {
                *(unsigned*)object[i] = i + 200;
                pointers[i] = (U64)links[i];
                *(U64*)(links[i] + LINK_RECORD) = (U64)records[i];
                SetVec(object[i] + LINKS_LIST, &pointers[i], 8);
            }
        }
        SetVec(World() + VEHICLES_OFFSET, objects, kind == KIND_STOP ? sizeof(objects) : 0);
        SetVec(World() + BUILDINGS_OFFSET, objects, kind == KIND_LINK ? sizeof(objects) : 0);
    }
    unsigned& Percent(int index, int half) { return *(unsigned*)(records[index] + half * HALF_BYTES + 4); }
};
static Peer local, remote;

static void Edit(int kind, int count, bool picker)
{
    memset(&local, 0, sizeof(local));
    memset(&remote, 0, sizeof(remote));
    local.Show(kind);
    alignas(8) BYTE windows[total][0x5D0] = {}, selection[0x5D0] = {};
    U64 shown[total + 1] = {};
    int last = count - 1, half = picker ? 1 : 0;
    for (int i = 0; i < count; ++i) {
        shown[i] = (U64)windows[i];
        *(U64*)(windows[i] + WINDOW_OBJECT) = local.objects[i];
        *(unsigned*)(windows[i] + WINDOW_KIND) = kind == KIND_STOP ? VEHICLE_WINDOW : 0;
    }
    if (picker) {
        *(unsigned*)(selection + WINDOW_KIND) = PICKER_WINDOW;
        *(U64*)(selection + WINDOW_PARENT) = shown[last];
        shown[last] = (U64)selection;
    }
    shown[count] = shown[last]; // a duplicate window must not submit twice
    SetVec(image + WINDOWS_RVA, shown, (count + 1) * 8);
    sent = 0;
    image[DOWN_RVA] = 1;
    CargoSettings_Before(false);
    local.Percent(last, half) = 75;
    CargoSettings_After(false);
    printf("kind %d, %d windows, picker %d: local %u, peer %u, sent %d\n", kind, count, picker,
           local.Percent(last, half), remote.Percent(last, half), sent);
    CHECK(sent == 1 && local.Percent(last, half) == 0 && remote.Percent(last, half) == 0);
    if (sent != 1) return;
    for (Peer* p : { &local, &remote }) {
        p->Show(kind);
        CHECK(CargoSettings_ApplyCommand(command.data(), command.size()));
        for (int i = 0; i < total; i++) {
            CHECK(p->Percent(i, half) == (i == last ? 75u : 0u));
            CHECK(p->Percent(i, 1 - half) == 0);
        }
    }
    // A new world can fill the same storage without changing the list size.
    local.Show(kind);
    sent = 0;
    CargoSettings_Before(false);
    ++loads;
    local.Percent(last, half) = 50;
    CargoSettings_After(false);
    CHECK(!sent && local.Percent(last, half) == 50);
    loading = true;
    CargoSettings_Before(false);
    local.Percent(last, half) = 25;
    CargoSettings_After(false);
    CHECK(!sent && local.Percent(last, half) == 25);
    loading = false;
}

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&host);
    g_ready = 1;
    for (int kind : { KIND_STOP, KIND_LINK }) {
        Edit(kind, 8, false);
        Edit(kind, 9, false);
        Edit(kind, total, true);
    }
    return failures != 0;
}

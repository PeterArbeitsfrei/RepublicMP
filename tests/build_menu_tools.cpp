// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\build_menu_tools.cpp /link /OPT:REF
// build_menu_tools.exe
// Run both captures and replays with synthetic menus. Only the game calls are stubs.
#define NOMINMAX
#include "host.h"
#include "../world/view_list_scope.h"
#include <math.h>
#include <initializer_list>

alignas(8) static BYTE image[0xA55000];
static struct Game {
    BYTE* operator+(size_t offset) const;
    BYTE& operator[](size_t offset) const { return image[offset]; }
} game;
static BYTE* AllocNear(Game, SIZE_T) { abort(); }
#define g_exeBase game
#include "../lockstep/brush_tools.cpp"
#undef KINDS
namespace Road {
#include "../lockstep/hover_tools.cpp"
}
#undef g_exeBase

static int failures, calls;
static U64 selected;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
void Logf(const char*, ...) {}
bool ViewListScope_Begin(float, float, float, float) { return true; }
void ViewListScope_End() {}
bool Commands_TakeLocal() { return true; }
bool Commands_Capturing() { return true; }
bool Commands_PointRefusedHere(const float*) { return false; }
void Commands_Submit(int, const void*, size_t) { abort(); }

static U64 Observe(U64 world, U64)
{
    ++calls;
    selected = *(U64*)(world + SELECTED_OFFSET);
    return 0;
}

BYTE* Game::operator+(size_t offset) const
{
    if (offset == kRoutines[0] || offset == Road::kRoutines[0]) return (BYTE*)Observe;
    return image + offset;
}

struct Row { char name[0x2D0]; };
static Row host[2326], guest[1672];
alignas(8) static BYTE roads[0x300];

static void Menu(Row* rows, size_t n, int index)
{
    *(Row**)(World() + 0xD280) = rows;
    *(Row**)(World() + 0xD288) = rows + n;
    *(Row**)(World() + SELECTED_OFFSET) = rows + index;
}

static void Exercise(bool terrain, int index, const char* name)
{
    memset(guest, 0, sizeof(guest));
    strcpy_s(host[index].name, name);
    Menu(host, _countof(host), index);
    BrushMsg brush = {};
    Road::HoverMsg hover = {};
    const char* why = nullptr;
    if (terrain) {
        CHECK(Sample(0, (U64)World(), 0, brush, 1, 0));
        CHECK(brush.record == index);
    } else {
        CHECK(Road::Capture(0, (U64)World(), hover, &why));
        CHECK(hover.record == index);
    }
    auto replay = [&](Row* expected) {
        U64 own = *(U64*)(World() + SELECTED_OFFSET);
        calls = 0;
        bool ok = terrain ? BrushTools_ApplyCommand(&brush, sizeof(brush))
                          : Road::HoverTools_ApplyCommand(&hover, sizeof(hover));
        CHECK(ok == (expected != nullptr));
        CHECK(calls == (expected ? 1 : 0));
        if (expected) CHECK(selected == (U64)expected);
        CHECK(*(U64*)(World() + SELECTED_OFFSET) == own && !image[DOWN_RVA] && !image[PRESS_RVA]);
    };
    replay(&host[index]);

    // The guest's local selection remains untouched, even on refusal.
    Menu(guest, _countof(guest), 11);
    if (index < _countof(guest)) strcpy_s(guest[index].name, "another_tool");
    replay(nullptr);
    strcpy_s(guest[1400].name, name);
    replay(&guest[1400]);
    strcpy_s(guest[7].name, name);
    replay(nullptr); // Ambiguous fallback.
    guest[7].name[0] = 0;
    strcat_s(guest[1400].name, "_suffix");
    replay(nullptr); // Never match a prefix.
    if (index < _countof(guest)) {
        strcpy_s(guest[index].name, name);
        replay(&guest[index]);
        strcat_s(guest[index].name, "_suffix");
        replay(nullptr);
    }
    host[index].name[0] = 0;
}

int main()
{
    g_ready[0] = Road::g_ready[0] = 1;
    *(BYTE**)(World() + ROAD_NETWORK) = roads;
    for (bool terrain : { false, true }) {
        const char* tool = terrain ? "terrain_raise" : "road_waypoint";
        Exercise(terrain, 2000, tool); // Index beyond the guest's list.
        Exercise(terrain, 1000, tool); // Same index refers to a different tool.
        Exercise(terrain, 500, "1234567890123456789012345678901"); // Exactly 31 characters.
    }

    Menu(host, _countof(host), 0);
    for (const char* bad : { "", "12345678901234567890123456789012" }) {
        strcpy_s(host[0].name, bad);
        BrushMsg brush = {};
        Road::HoverMsg hover = {};
        const char* why = nullptr;
        CHECK(!Sample(0, (U64)World(), 0, brush, 1, 0));
        CHECK(!Road::Capture(0, (U64)World(), hover, &why));
    }
    printf("build menu tools: %d failures\n", failures);
    return failures != 0;
}

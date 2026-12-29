// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\remove_stop.cpp lockstep\world_refs.cpp /link /OPT:REF
// remove_stop.exe
// Exercise the window call and replay on independent routes with a stand-in erase routine.
#define NOMINMAX
#include "host.h"
alignas(8) static BYTE image[0xA55700];
static struct Game {
    BYTE* operator+(size_t offset) const;
    operator BYTE*() const { return image; }
} game;
#define g_exeBase game
#include "../lockstep/game_calls.cpp"
#undef g_exeBase

static int failures, sent, calls, refreshes;
#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); ++failures; } } while (0)
static GameCallMsg captured;
static bool refuse;
void Logf(const char*, ...) {}
bool Commands_TakeUi() { return true; }
bool Commands_Capturing() { return true; }
bool Commands_GlobalAllowed() { return true; }
bool Commands_VehicleInArea(U64) { return true; }
bool Commands_BuildingInArea(U64) { return true; }
bool Commands_LineInArea(U64) { return true; }
bool Commands_PointInArea(const float*, bool) { return true; }
void Commands_CaptureGameRules() { abort(); }
bool Rename_Capture(U64, U64, U64) { abort(); }
bool NewCity_Capture(U64, U64) { abort(); }
bool NewCity_TakeAssign() { abort(); }
void LineAccept_RestoreMeasures() { abort(); }
bool LineAccept_Capture(U64, U64) { abort(); }
void JunctionAccept_Capture(U64, U64) { abort(); }
BYTE* AllocNear(BYTE*, SIZE_T) { abort(); }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_GAME_CALL || size != sizeof(captured)) abort();
    memcpy(&captured, data, size);
    ++sent;
}

static U64 Erase(U64 v, U64 index, U64, U64, U64, U64, U64)
{
    ++calls;
    if (refuse) return 0x100; // low byte is false
    U64* stations = *(U64**)(v + 0x680);
    size_t count = *(U64**)(v + 0x688) - stations;
    if (index >= count) return 0;
    BYTE* r = *(BYTE**)(v + 0x638) + index * 0x198;
    memmove(stations + index, stations + index + 1, (count - index - 1) * 8);
    memmove(r, r + 0x198, (count - index - 1) * 0x198);
    *(U64*)(v + 0x688) -= 8;
    *(U64*)(v + 0x640) -= 0x198;
    return 1;
}
static U64 Refresh(U64, U64) { ++refreshes; return 0; }
BYTE* Game::operator+(size_t offset) const
{
    if (offset == 0x67D910) return (BYTE*)Erase;
    if (offset == LINE_REFRESH) return (BYTE*)Refresh;
    if (offset >= sizeof(image)) abort();
    return image + offset;
}

enum Stop { A, B, C, East, West, Rail, Water, Road, Point, Empty, OtherStation, OtherNode };
struct Peer {
    alignas(8) BYTE v[0xD40], records[3][0x198], network[0x2B0];
    unsigned buildings[5], node[4];
    U64 vehicles[1], list[3], stops[3], nodes[1];
    void Show(Stop target, unsigned position = 4)
    {
        memset(this, 0, sizeof(*this));
        *(unsigned*)(v + 4) = 97;
        vehicles[0] = (U64)v;
        *(U64**)(World() + 0x12810) = vehicles;
        *(U64**)(World() + 0x12818) = vehicles + 1;
        for (int i = 0; i < 3; ++i) {
            buildings[i] = 10 + i;
            stops[i] = list[i] = (U64)&buildings[i];
        }
        *(U64**)(World() + 0x11B08) = list;
        *(U64**)(World() + 0x11B10) = list + 3;
        *(U64*)(World() + 0x11B00) = (U64)&buildings[3];
        *(U64*)(World() + 0x11AF8) = (U64)&buildings[4];
        *(U64*)(World() + LINES_OFFSET) = (U64)this;
        *(U64*)(World() + 0xF908) = *(U64*)(World() + 0xFA28) = *(U64*)(World() + 0xF7A0) = 0;
        *(U64**)(v + 0x680) = stops;
        *(U64**)(v + 0x688) = stops + 3;
        *(BYTE**)(v + 0x638) = records[0];
        *(U64*)(v + 0x640) = (U64)records + sizeof(records);
        stops[1] = 0;
        if (target <= C) stops[1] = list[target];
        else if (target == East || target == West) stops[1] = Q((U64)World() + (target == East ? 0x11B00 : 0x11AF8));
        else if (target == OtherStation) stops[1] = (U64)&node[0];
        else if (target == Point) {
            *(U64*)(records[1] + 0x190) = (U64)(image + 0xA556B0);
            *(float*)(v + 0x728) = (float)position;
        } else if (target != Empty) {
            nodes[0] = (U64)node;
            node[1] = position;
            *(U64*)(records[1] + 0x190) = nodes[0];
            *(U64**)(network + 0x298) = nodes;
            *(U64**)(network + 0x2A0) = nodes + 1;
            if (target != OtherNode)
                *(U64*)(World() + (target == Rail ? 0xF908 : target == Water ? 0xFA28 : 0xF7A0)) = (U64)network;
        }
        *(U64*)(v + 0x530) = stops[1];
    }

    GameCallMsg Click(unsigned index, bool valid = true)
    {
        sent = 0;
        U64 args[MAX_ARGS] = { (U64)v, index };
        for (unsigned i = 0; i < SITE_COUNT; ++i)
            if (kSites[i].special == CALL_REMOVE_STOP) CHECK(Run(i, args) == 1);
        CHECK(sent == (int)valid);
        return captured;
    }

    void Replay(const GameCallMsg& m, bool allow)
    {
        Peer previous = *this;
        calls = refreshes = 0;
        CHECK(GameCalls_ApplyCommand(&m, sizeof(m)) == allow);
        CHECK(calls == (int)allow && refreshes == (int)allow);
        if (!allow) CHECK(!memcmp(this, &previous, sizeof(previous)));
        else CHECK(v[0xD3A] == 1 && !Q((U64)v + 0x530));
    }
};
static Peer host, guest;

int main()
{
    ModHost mod = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&mod);
    host.Show(B);
    host.Click(3, false);
    host.Click(UINT_MAX, false);
    auto first = host.Click(1);
    guest.Show(B);
    auto second = guest.Click(1);
    Peer before = guest;
    refuse = true;
    CHECK(!GameCalls_ApplyCommand(&first, sizeof(first)));
    CHECK(calls == 1 && refreshes == 0 && !memcmp(&before, &guest, sizeof(guest)));
    refuse = false;
    for (Peer* p : { &host, &guest }) {
        p->Show(B);
        p->Replay(first, true);
        p->v[0xD3A] = 0;
        p->Replay(second, false);
        printf("After two clicks on B: %llu stops remain\n", (Q((U64)p->v + 0x688) - (U64)p->stops) / 8);
        CHECK(Q((U64)p->v + 0x688) == (U64)(p->stops + 2) && p->stops[1] == p->list[C]);

        p->Show(B);
        auto last = p->Click(2);
        p->Replay(first, true);
        p->Replay(last, false); // shortened but still nonempty

        p->Show(B);
        p->stops[2] = p->list[B]; // the next stop is also B
        auto repeated = p->Click(1);
        p->Replay(repeated, true);
        p->Replay(repeated, false);
    }
    for (Stop s : {A, B, C, East, West, Rail, Water, Road, Point, Empty, OtherStation, OtherNode}) {
        host.Show(s);
        auto m = host.Click(1);
        guest.Show(s);
        guest.stops[0] = guest.list[C]; // unrelated change, same selected row
        guest.Replay(m, true);
        CHECK(guest.stops[0] == guest.list[C] && guest.stops[1] == guest.list[C]);
        guest.Show(s == B ? C : B);
        guest.Replay(m, false);
        if (s == Rail || s == Water || s == Road || s == Point) {
            guest.Show(s, 8);
            guest.Replay(m, false);
        }
    }
    host.Show(East);
    auto east = host.Click(1);
    guest.Show(West);
    guest.Replay(east, false);
    host.Show(Rail);
    auto rail = host.Click(1);
    guest.Show(Water);
    guest.Replay(rail, false); // same list index and coordinates, different network
    guest.Show(B);
    ++guest.buildings[B]; // another station now occupies the old building list position
    guest.Replay(first, false);
    return failures != 0;
}

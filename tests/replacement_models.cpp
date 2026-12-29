// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\replacement_models.cpp lockstep\world_refs.cpp /link /OPT:REF
// replacement_models.exe
// Exercise the actual purchase window command from Run through the last native call.
#define NOMINMAX
#include "host.h"
#include <vector>
alignas(8) static BYTE image[0xA55700];
static struct Game {
    BYTE* operator+(size_t offset) const;
    operator BYTE*() const { return image; }
} game;
#define g_exeBase game
#include "../lockstep/game_calls.cpp"
#undef g_exeBase

static int failures, calls;
#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); ++failures; } } while (0)
static std::vector<BYTE> packet;
static U64 source, replacement;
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
    CHECK(kind == LS_CMD_GAME_CALL && packet.empty());
    packet.assign((const BYTE*)data, (const BYTE*)data + size);
}

static U64 Replace(U64 manager, U64 from, U64 to, U64, U64, U64, U64)
{
    CHECK(manager == (U64)image);
    source = from;
    replacement = to;
    ++calls;
    return 1;
}
BYTE* Game::operator+(size_t offset) const
{
    if (offset == 0x614840) return (BYTE*)Replace;
    if (offset >= sizeof(image)) abort();
    return image + offset;
}

struct Catalogue {
    alignas(8) BYTE types[3][0x9F08];
    void Show(const char* a, const char* b, const char* c, BYTE pad)
    {
        const char* names[] = { a, b, c };
        for (int i = 0; i < 3; ++i) {
            memset(types[i] + 0x200, pad, 64);
            memcpy(types[i] + 0x200, names[i], strlen(names[i]) + 1);
        }
        *(U64*)(World() + 0x12840) = (U64)types;
        *(U64*)(World() + 0x12848) = (U64)types + sizeof(types);
        *(U64*)(World() + 0xD440) = (U64)image;
    }
};
static Catalogue host, guest;

static void Click(U64 from, U64 to)
{
    packet.clear();
    U64 args[MAX_ARGS] = { (U64)image, from, to };
    for (unsigned i = 0; i < SITE_COUNT; ++i)
        if (kSites[i].site == (to ? 0x8110CAu : 0x80F35Eu)) Run(i, args);
}
static void Replay(bool expected, U64 from = 0, U64 to = 0)
{
    calls = 0;
    if (packet.empty()) { CHECK(false); return; }
    CHECK(GameCalls_ApplyCommand(packet.data(), packet.size()) == expected);
    CHECK(calls == (int)expected);
    if (expected) CHECK(source == from && replacement == to);
}

int main()
{
    host.Show("bus", "bus_new", "tram", 0xF1);
    Click((U64)host.types[0], (U64)host.types[1]);
    Replay(true, (U64)host.types[0], (U64)host.types[1]);
    guest.Show("bus_new", "tram", "bus", 0xFE);
    Replay(true, (U64)guest.types[2], (U64)guest.types[0]);
    if (source && replacement) printf("guest replacement: %s -> %s\n", (char*)source + 0x200, (char*)replacement + 0x200);
    guest.Show("tram", "bus_newer", "bus", 0);
    Replay(false); // no prefix match or fallback to an unrelated row
    guest.Show("bus", "bus_new", "bus_new", 0);
    Replay(false);
    guest.Show("bus_new", "tram", "bus", 0);
    if (packet.size()) packet.pop_back();
    Replay(false);

    Click((U64)guest.types[2], 0);
    host.Show("bus", "bus_new", "tram", 0);
    Replay(true, (U64)host.types[0], 0);
    memset(host.types[0] + 0x200, 'X', 64);
    Click((U64)host.types[0], 0);
    CHECK(packet.empty());
    host.Show("bus", "bus", "tram", 0);
    Click((U64)host.types[0], (U64)host.types[2]);
    CHECK(packet.empty());
    return failures != 0;
}

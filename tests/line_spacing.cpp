// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\line_spacing.cpp lockstep\world_refs.cpp /link /OPT:REF
// line_spacing.exe
// Toggle spacing through the real command, with a stand-in for the game's getter.
#define NOMINMAX
#include "host.h"
alignas(8) static BYTE image[0xA00000];
static struct Game {
    BYTE* operator+(size_t offset) const;
    operator BYTE*() const { return image; }
} game;
#define g_exeBase game
#include "../lockstep/line_spacing.cpp"
#undef g_exeBase

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static SpacingMsg command;
static bool permitted = true;
void Logf(const char*, ...) {}
BYTE* AllocNear(BYTE*, SIZE_T) { abort(); }
bool Commands_TakeUi() { return true; }
bool Commands_LineInArea(U64) { return permitted; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_LINE_SPACING || size != sizeof(command)) abort();
    memcpy(&command, data, size);
}
static BYTE Getter(U64 line) { return *(BYTE*)line; }
BYTE* Game::operator+(size_t offset) const
{
    return offset == GETTER_RVA ? (BYTE*)Getter : image + offset;
}

struct Vehicle {
    BYTE other[0x658];
    unsigned spacing;
};
static Vehicle fleet[4098];
static U64 vehicles[4098];
alignas(8) static BYTE line[0x260];
static U64 lines[] = { (U64)line }, manager[6];
static bool Replay() { return LineSpacing_ApplyCommand(&command, sizeof(command)); }

static void Toggle(unsigned count)
{
    *(U64**)(line + LINE_VEHICLES + 8) = vehicles + count;
    CHECK(Capture((U64)line) == 1);
    CHECK(Replay());
    unsigned changed = 0;
    for (unsigned i = 0; i < count; ++i) changed += fleet[i].spacing == 1;
    printf("%u of %u vehicles enabled\n", changed, count);
    CHECK(line[0] == 1 && changed == count && fleet[count].spacing == 0);
    CHECK(Replay());
    CHECK(line[0] == 0);
    for (unsigned i = 0; i < count; ++i) CHECK(fleet[i].spacing == 0);
}

int main()
{
    ModHost mod = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&mod);
    *(U64**)(image + 0x9D4F10 + 0x12800) = manager;
    manager[0] = (U64)lines;
    manager[1] = (U64)(lines + 1);
    for (unsigned i = 0; i < 4098; ++i) vehicles[i] = (U64)&fleet[i];
    *(U64**)(line + LINE_VEHICLES) = vehicles;
    Toggle(0);
    Toggle(1);
    Toggle(4096);
    Toggle(4097);

    permitted = false;
    CHECK(!Replay() && !line[0] && !fleet[0].spacing);
    permitted = true;
    // An invalid tail must not leave an otherwise valid prefix toggled.
    vehicles[4096] = 0;
    CHECK(!Replay() && !line[0] && !fleet[0].spacing);
    vehicles[4096] = (U64)&fleet[4096];
    for (U64 invalid : { (U64)vehicles + 9, (U64)vehicles - 8, (U64)vehicles + 1000001 * sizeof(U64) }) {
        *(U64*)(line + LINE_VEHICLES + 8) = invalid;
        CHECK(!Replay() && !line[0] && !fleet[0].spacing);
    }
    return failures != 0;
}

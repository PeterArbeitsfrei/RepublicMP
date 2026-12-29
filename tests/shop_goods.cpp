// SPDX-License-Identifier: GPL-3.0-only
// Standalone x64 test, from the repository root in a Developer Command Prompt:
// cl /nologo /std:c++20 /EHsc /DNOMINMAX /Icore tests\shop_goods.cpp lockstep\building_switches.cpp lockstep\world_refs.cpp
// shop_goods.exe
#include "../lockstep/building_switches.h"
#include "../lockstep/commands.h"
#include "../lockstep/world_refs.h"
#include "../lockstep/building_settings.h"
#include "../determinism/determinism.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <limits>

// An older reader only sees the first word of a one-word command.
struct Word { unsigned offset, old, now; };
struct Message {
    RouteRef building;
    unsigned kind, shape, count;
    Word words[60];
};
static_assert(sizeof(Message) == 744);
static std::vector<Message> sent;
static unsigned load = 0;
static U64 tick = 1, epoch = 1;
static bool permitted = true;

void Logf(const char*, ...) {}
bool Host_LowHeapPointer(unsigned long long) { return false; }
bool SafeReadStr(const void* p, char* out, size_t n)
{
    if (!p) return false;
    strncpy_s(out, n, (const char*)p, _TRUNCATE);
    return *out != 0;
}
bool BuildingSettings_OwnsBuildingWord(const BYTE*, unsigned) { return false; }
bool BuildingSettings_OwnsSlotWord(const BYTE*, unsigned, unsigned region, unsigned offset)
{
    return region == 2 && offset % 16 >= 8;
}
bool Commands_Capturing() { return true; }
bool Commands_TakeUi() { return true; }
bool Commands_BuildingInArea(U64) { return permitted; }
U64 Commands_ApplyEpoch() { return epoch; }
U64 Determinism_StepCount() { return tick; }
unsigned Determinism_WorldLoads() { return load; }

void Commands_Submit(int kind, const void* data, size_t size)
{
    assert(kind == LS_CMD_BUILDING_SWITCH && size == sizeof(Message));
    Message m;
    memcpy(&m, data, size);
    sent.push_back(m);
}

struct Entry {
    const char* resource;
    float amount, other;
};
alignas(8) static BYTE image[0xA55000], building[0x1420], slot[0xE0];
static BYTE* list[] = {building};
static Entry original[2], moved[2], peer[2], limits[2];
static double* rubles = (double*)(image + 0x9D4F10 + 0x588);
static double* dollars = (double*)(image + 0x9D4F10 + 0x580);
void World_Money(double* rub, double* usd) { *rub = *rubles; *usd = *dollars; }

static void Point(BYTE* p, const void* value) { memcpy(p, &value, sizeof(value)); }

static void Rows(Entry* entries, int n = 2, int region = 0)
{
    Point(slot + region, entries);
    Point(slot + region + 8, entries + n);
    Point(slot + region + 16, entries + n);
}

static void Begin(bool click = true, bool duplicate = false)
{
    original[0] = {"food", 7, 0};
    original[1] = {"alcohol", 10, 0};
    if (duplicate) original[0].resource = original[1].resource;
    memcpy(moved, original, sizeof(moved));
    memcpy(peer, original, sizeof(peer));
    Rows(original);
    Rows(limits, 2, 0x18);
    *rubles = 100;
    *dollars = 100;
    sent.clear();
    image[0xA54E90] = click;
    BuildingSwitches_Before(false);
}

static bool Apply(const Message& m)
{
    return BuildingSwitches_ApplyCommand(&m, sizeof(m));
}

int main()
{
    Point(image + 0x9D4F10 + 0x11B08, list);
    Point(image + 0x9D4F10 + 0x11B10, list + 1);
    Point(building + 0x970, slot);
    Point(building + 0x978, slot + sizeof(slot));
    ModHost host = {nullptr, image, sizeof(image), nullptr};
    WorldRefs_Bind(&host);
    BuildingSwitches_Bind(&host);

    Begin();
    Rows(moved);
    original[1].amount = 99; // Old buffer is dead.
    moved[1].amount = 12;
    *rubles = 90;
    BuildingSwitches_After(false);
    assert(sent.size() == 1 && original[1].amount == 99 && moved[1].amount == 10 && *rubles == 90);
    auto m = sent.front();
    assert(m.kind == 1 && m.count == 1 && m.shape == 0x10002 && m.words[0].offset == 0x1018);
    assert(Apply(m) && Apply(m) && moved[1].amount == 12 && *rubles == 90);
    Rows(peer);
    char sameName[] = "alcohol";
    peer[1].resource = sameName;
    assert(Apply(m) && peer[1].amount == 12 && peer[0].amount == 7);
    peer[1].resource = "meat";
    peer[1].amount = 5;
    assert(!Apply(m) && peer[1].amount == 5);
    peer[1].resource = sameName;
    permitted = false;
    assert(!Apply(m) && peer[1].amount == 5);
    permitted = true;
    Rows(peer, 1);
    assert(!Apply(m));
    Rows(peer);
    peer[0].resource = sameName;
    assert(!Apply(m) && peer[1].amount == 5);
    auto header = m;
    header.kind = 0;
    header.words[1].offset = 0;
    header.words[0].offset = 0x970;
    header.words[0].now = *(unsigned*)(building + 0x970);
    assert(!Apply(header));
    header.kind = 1;
    header.shape = 0x10001;
    header.words[0].offset = 0;
    header.words[0].now = *(unsigned*)slot;
    assert(!Apply(header));

    // A name which is ambiguous at capture cannot identify a stock row.
    Begin(true, true);
    Rows(moved);
    moved[1].amount = 12;
    *rubles = 90;
    BuildingSwitches_After(false);
    assert(sent.empty());

    // No tag on legacy packets. A normal in-place click still goes through
    // the same word comparison. A second writer still sets an absolute amount.
    Begin();
    original[1].amount = 13;
    BuildingSwitches_After(false);
    assert(sent.size() == 1 && sent[0].words[1].offset == 0 && original[1].amount == 10);
    assert(Apply(m) && Apply(sent[0]) && original[1].amount == 13);
    assert(Apply(m) && original[1].amount == 12);

    for (int change = 0; change < 11; ++change) {
        Begin();
        Rows(moved);
        moved[1].amount = 12;
        *rubles = 90;
        switch (change) {
        case 0: Rows(moved, 1); break;
        case 1: moved[0].resource = "meat"; break;
        case 2: moved[1].other = 0.5f; break;
        case 3: moved[1].amount = 9; break;
        case 4: moved[1].amount = std::numeric_limits<float>::infinity(); break;
        case 5: ++tick; break;
        case 6: ++epoch; break;
        case 7: ++load; break;
        case 8: moved[0].amount = 9; break;
        case 9: moved[1].amount = 10; limits[0].amount = 0.75f; break;
        case 10: *rubles = 100; break;
        }
        BuildingSwitches_After(false);
        assert(sent.empty());
    }
    // Also exercise the sampled non-click frame.
    for (int i = 0; i < 16; i++) {
        Begin(false);
        Rows(moved);
        moved[1].amount = 12;
        BuildingSwitches_After(false);
        assert(sent.empty() && moved[1].amount == 12);
    }
    // A sampled change on a different row teaches the ordinary word filter
    // to ignore +08. The validated, moved row must still reach its peer.
    for (int i = 0; i < 16; i++) {
        Begin(false);
        original[0].amount = 6;
        BuildingSwitches_After(false);
        assert(sent.empty());
    }
    Begin();
    Rows(moved);
    moved[1].amount = 12;
    *rubles = 90;
    BuildingSwitches_After(false);
    assert(sent.size() == 1 && moved[1].amount == 10);
    Rows(peer);
    assert(Apply(sent.front()) && peer[1].amount == 12);
    // One paid increase in the same buffer can also be hidden by learned noise.
    Begin();
    original[1].amount = 12;
    BuildingSwitches_After(false);
    assert(sent.empty());
    Begin();
    original[1].amount = 12;
    *dollars = 95;
    BuildingSwitches_After(false);
    assert(sent.size() == 1 && original[1].amount == 10 && *dollars == 95);
    Rows(peer);
    assert(Apply(sent.front()) && peer[1].amount == 12 && *dollars == 95);
    puts("Existing stock row: passed");
}

// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\purchase_checks.cpp /link /OPT:REF
// purchase_checks.exe
// Use the real Buy capture and replay on a synthetic depot and used market.
#include "host.h"
static struct Game {
    BYTE* operator+(size_t offset) const;
} game;
#define g_exeBase game
#include "../lockstep/purchase.cpp"
#undef g_exeBase

static int failures, calls;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
alignas(8) static BYTE image[WORLD_RVA + 0x15000], market[0x100], record[USED_RECORD];
alignas(8) static BYTE type[TYPE_STRIDE], depot[0x1000], depotType[0x400], window[WINDOW_BYTES];
alignas(8) static BYTE bay[0xE0], vehicle[8];
alignas(8) static BYTE customs[0x1000];
static BYTE* buildings[] = { depot, customs };
static BYTE* world = image + WORLD_RVA;
static int slot;
static bool full, customsFull;
static int created, removed, applied, placed, done;

bool Commands_BuildingInArea(unsigned long long b) { return b == (unsigned long long)depot; }
bool Commands_TakeLocal() { return false; }
bool Commands_TakeUi() { return false; }
void Commands_Submit(int, const void*, size_t) { ++failures; }
void Logf(const char*, ...) {}

static unsigned char Slot(BYTE*, BYTE* building, BYTE*, unsigned __int64, int* result)
{
    ++calls;
    if (building == customs) return !customsFull; // no free index returned
    *result = slot;
    return !full;
}

using U = unsigned __int64;
static BYTE* Create(BYTE* w, BYTE* t, BYTE* d, U, U, U, U, U index, U, U, U)
{
    CHECK(w == world && t == type && d == depot);
    ++created;
    if (index != 0) return nullptr;
    return vehicle;
}
static void Add(BYTE* list, BYTE* v) { CHECK(list == bay && v == vehicle); ++placed; }
static void Done(BYTE* w, BYTE* d, BYTE* p) { CHECK(w == world && d == depot && p == bay); ++done; }
static void TakeOffer(BYTE* list, BYTE* t)
{
    CHECK(list == market && t == type && *(BYTE**)(market + 8) == record + USED_RECORD);
    *(BYTE**)(market + 8) = record;
    ++removed;
}
static void ApplyOffer(BYTE* offer, BYTE* v)
{
    CHECK(v == vehicle && !memcmp(offer, record, 24));
    ++applied;
}
static unsigned char Allow(BYTE*, BYTE*, BYTE*) { return 0; }

BYTE* Game::operator+(size_t offset) const
{
    switch (offset) {
    case 0x3E3F40: return (BYTE*)(SlotFn)Slot;
    case 0x3E4A00: return (BYTE*)(CreateFn)Create;
    case 0x33F0: return (BYTE*)(AddToSlotFn)Add;
    case 0x2AB810: return (BYTE*)(SlotDoneFn)Done;
    case 0x6624D0: return (BYTE*)(UsedRemoveFn)TakeOffer;
    case 0x660A70: return (BYTE*)(UsedApplyFn)ApplyOffer;
    case 0x627E80: return (BYTE*)(CampaignFn)Allow;
    default: return image + offset;
    }
}

static void Refused(const PurchaseMsg& m, const char* reason, int expectedCalls)
{
    calls = 0;
    BYTE* bought = nullptr;
    double rub = *(double*)(world + RUBLES_OFFSET), usd = *(double*)(world + DOLLARS_OFFSET);
    float tr = *(float*)(world + TOTAL_RUBLES_OFFSET), td = *(float*)(world + TOTAL_DOLLARS_OFFSET);
    const char* why = Replay(m, &bought);
    CHECK(why && !strcmp(why, reason));
    CHECK(!bought && calls == expectedCalls);
    CHECK(*(double*)(world + RUBLES_OFFSET) == rub && *(double*)(world + DOLLARS_OFFSET) == usd);
    CHECK(*(float*)(world + TOTAL_RUBLES_OFFSET) == tr && *(float*)(world + TOTAL_DOLLARS_OFFSET) == td);
}

int main()
{
    *(int*)(image + CAMPAIGN_RVA) = -1;
    *(BYTE**)(world + TYPES_OFFSET) = type;
    *(BYTE**)(world + TYPES_OFFSET + 8) = type + TYPE_STRIDE;
    *(BYTE***)(world + BUILDINGS_OFFSET) = buildings;
    *(BYTE***)(world + BUILDINGS_OFFSET + 8) = buildings + 2;
    *(BYTE**)(world + MARKET_OFFSET) = market;
    *(BYTE**)(market) = *(BYTE**)(market + 8) = record;
    *(BYTE**)(record) = type;
    *(double*)(record + 8) = 12.5;
    *(double*)(record + 16) = 81.25;
    *(unsigned*)(type + TYPE_CATEGORY) = 1;
    *(BYTE**)(depot + 0x318) = depotType;
    *(BYTE**)(depot + 0x970) = bay;
    *(BYTE**)(bay + 0xC0) = bay;
    *(unsigned*)(depotType + 0x360) = 0x14; // customs depot
    world[0x136A6] = 1;
    window[0x20] = 1;
    *(unsigned*)(window + 0x23C) = 1;
    *(unsigned*)(window + 0x248) = USED_TARGET;
    *(BYTE**)(window + 0x240) = depot;
    CONTEXT click = {};
    click.R12 = (DWORD64)world;
    click.R13 = (DWORD64)type;
    click.R14 = (DWORD64)window;
    double rubles = 60, dollars = 20;
    memcpy(&click.Xmm12, &rubles, 8);
    memcpy(&click.Xmm13, &dollars, 8);
    PurchaseMsg m;
    const char* why = nullptr;
    CHECK(Capture(&click, m, &why) == PRESS_REFUSE);
    *(BYTE**)(market + 8) = record + USED_RECORD;
    CHECK(Capture(&click, m, &why) == PRESS_TAKE && m.used && m.usedAge == 12.5 && m.usedAge2 == 81.25);

    // The listing is still valid. A lack of money is a separate rejection.
    Refused(m, "refused (money)", 1);
    *(double*)(world + RUBLES_OFFSET) = *(double*)(world + DOLLARS_OFFSET) = 1000;
    *(float*)(world + TOTAL_RUBLES_OFFSET) = *(float*)(world + TOTAL_DOLLARS_OFFSET) = 50;
    // Two buyers chose the same offer before either command ran.
    PurchaseMsg second;
    CHECK(Capture(&click, second, &why) == PRESS_TAKE);
    BYTE* bought = nullptr;
    CHECK(!Replay(m, &bought) && bought == vehicle);
    CHECK(created == 1 && removed == 1 && applied == 1 && placed == 1 && done == 1);
    CHECK(*(double*)(world + RUBLES_OFFSET) == 940 && *(double*)(world + DOLLARS_OFFSET) == 980);
    CHECK(*(float*)(world + TOTAL_RUBLES_OFFSET) == 110 && *(float*)(world + TOTAL_DOLLARS_OFFSET) == 70);
    *(int*)(type + 0x664C) = 3;
    Refused(second, "refused (used offer changed)", 0);
    CHECK(created == 1 && removed == 1 && applied == 1);
    CHECK(*(int*)(type + 0x664C) == 3);
    *(BYTE**)(market + 8) = record + USED_RECORD;
    *(double*)(record + 8) += 1;
    Refused(m, "refused (used offer changed)", 0);
    *(double*)(record + 8) -= 1;
    *(double*)(record + 16) += 1;
    Refused(m, "refused (used offer changed)", 0);
    *(double*)(record + 16) -= 1;

    // The slot query can succeed without returning a usable slot.
    slot = -1;
    Refused(m, "refused (no slot)", 1);
    world[REALISTIC_OFFSET] = 1;
    *(unsigned*)(depotType + 0x360) = 1;
    m.customsUsd = RefOf(world, customs);
    slot = 0; // a free depot slot does not imply space at customs
    Refused(m, "refused (no slot)", 2);
    customsFull = true;
    Refused(m, "refused (customs house full)", 2);
    slot = -1;
    world[REALISTIC_OFFSET] = 0;
    *(unsigned*)(depotType + 0x360) = 0x14;
    *(unsigned*)(window + 0x248) = 0;
    *(BYTE**)(world + MARKET_OFFSET) = nullptr;
    CHECK(Capture(&click, m, &why) == PRESS_TAKE && !m.used);
    Refused(m, "refused (no slot)", 1);
    *(int*)(world + FREE_OFFSET) = 1;
    Refused(m, "refused (no slot)", 1);
    full = true;
    Refused(m, "refused (depot full)", 1);
    *(int*)(image + CAMPAIGN_RVA) = 1; // campaign approval cannot supply a missing slot
    slot = 0;
    Refused(m, "refused (depot full)", 1);
    CHECK(created == 1 && removed == 1 && applied == 1 && placed == 1 && done == 1);
    *(int*)(image + CAMPAIGN_RVA) = -1;
    full = false;
    bought = nullptr;
    CHECK(!Replay(m, &bought) && bought == vehicle);
    CHECK(created == 2 && placed == 2 && done == 2 && removed == 1 && applied == 1);
    printf("purchase checks: %d failures\n", failures);
    return failures != 0;
}

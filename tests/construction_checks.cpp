// SPDX-License-Identifier: GPL-3.0-only
// From the project directory in an x64 Native Tools prompt:
// cl /std:c++20 /EHsc /W4 /Icore /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS tests\construction_checks.cpp determinism\state_hash.cpp
// construction_checks.exe
//
// Run the real StateHash_Compute on two sites. No game, save or socket.
#include "../determinism/state_hash.h"
#include "../game/world.h"
#include "../lockstep/wallets.h"
#include "../core/profile.h"
#include <limits>

int Profile_GetInt(const char*, const char*, int def) { return def; }
void Profile_SetInt(const char*, const char*, int) {}
void Logf(const char*, ...) {}
unsigned Determinism_WorldLoads() { return 1; }
bool ReadablePtr(const void*, size_t) { return false; } // unused storage diagnostics
bool Host_LowHeapPointer(unsigned long long) { return false; } // Windows
bool Wallets_Read(double* rub, double* usd, double* rub2, double* usd2)
{
    // In Republics the world holds the local balance. Both PCs see the same accounts.
    *rub = 1200;
    *usd = 500;
    *rub2 = 700;
    *usd2 = 200;
    return true;
}

template<class T> static void Put(BYTE* at, T value) { memcpy(at, &value, sizeof(value)); }

struct Site {
    alignas(16) BYTE b[0x1420] = {};
    alignas(16) BYTE type[0x400] = {};
    alignas(16) BYTE stage[0x21B8] = {};

    Site(int index, float x)
    {
        Put(b, index);
        Put(b + GAME_BUILDING_TYPE_OFFSET, type);
        Put(type + GAME_TYPE_CATEGORY_OFFSET, 12);
        Put(b + GAME_BUILDING_POS_OFFSET, x);
        Put(b + GAME_BUILDING_POS_OFFSET + 8, -80.0f);
        Put(b + 0x610, stage);
        Put(b + 0x618, stage + sizeof(stage));
    }
};

static int failures = 0;
static void Check(bool ok, const char* what)
{
    if (ok) return;
    fprintf(stderr, "FAILED: %s\n", what);
    ++failures;
}

static unsigned long long Buildings()
{
    StateSummary s = {};
    Check(StateHash_Compute(&s) && s.buildings == 2, "two readable buildings");
    Check(s.rub == 1200 && s.usd == 500 && s.rub2 == 700 && s.usd2 == 200, "both accounts");
    return s.hashBuildings;
}

// Compare the evidence kept for both diagnostics when only one site changes.
static BuildingRecord Detail()
{
    std::vector<BuildingRecord> records;
    Check(StateHash_BuildingRecords(records) && records.size() == 2, "two readable building records");
    return records.empty() ? BuildingRecord{} : records[0];
}

static void CheckDetails(Site& site)
{
    const auto initial = Detail();
    Check(initial.site.valid && !initial.site.rubles && !initial.site.dollars && !initial.site.stopped, "unpaid active site");
    Check(initial.site.dm[0] == 200 && initial.site.dm[1] == 0 && initial.site.dm[2] == -800, "site in decimetres");
    Put(site.b + GAME_BUILDING_POS_OFFSET, 40.0f);
    Check(initial.site != Detail().site, "different construction coordinates with equal +3a0 values");
    Put(site.b + GAME_BUILDING_POS_OFFSET, 20.001f);
    Check(initial.site == Detail().site, "ignore position noise within one decimetre");
    Put(site.b + GAME_BUILDING_POS_OFFSET, 20.0f);
    site.b[0x608] = 1;
    const auto rubles = Detail();
    Check(rubles.site.rubles && !rubles.site.dollars && initial.site != rubles.site, "record ruble payment");
    site.b[0x608] = 9;
    Check(rubles.site == Detail().site, "normalize payment bytes");
    site.b[0x608] = 0;
    site.b[0x609] = 1;
    const auto dollars = Detail();
    Check(dollars.site.dollars && !dollars.site.rubles && rubles.site != dollars.site, "record dollar payment separately");
    site.b[0x609] = 0;
    site.b[0x879] = 1;
    Check(Detail().site.stopped && Detail().site != initial.site, "record stopped site");
    Put(site.b + GAME_BUILDING_PROGRESS_OFFSET, 1.0f);
    const auto finished = Detail();
    site.b[0x879] = 0;
    site.b[0x608] = 1;
    Check(!finished.site.valid && finished.site == Detail().site, "ignore old construction flags for completed buildings");
    Put(site.b + GAME_BUILDING_PROGRESS_OFFSET, 0.0f);
    Put(site.b + 0x618, site.stage);
    const auto noStages = Detail();
    site.b[0x608] = 0;
    Put(site.b + 0x618, site.stage + 1);
    Check(!noStages.site.valid && noStages.site == Detail().site, "ignore incomplete or missing stages");
    Put(site.b + 0x618, site.stage + sizeof(site.stage));
}

int main()
{
    std::vector<BYTE> image(GAME_WORLD_RVA + 0x13000);
    ModHost host = { nullptr, image.data(), image.size(), nullptr };
    ModHost_Bind(&host);
    StateHash_Bind(&host);
    Site a(0, 20), b(1, 40);
    BYTE* sites[] = { a.b, b.b };
    Put(g_exeBase + GAME_BUILDINGS_BEGIN_RVA, sites);
    Put(g_exeBase + GAME_BUILDINGS_END_RVA, sites + 2);
    CheckDetails(a);
    const auto both = Buildings();
    Put(a.b + GAME_BUILDING_POS_OFFSET, 40.0f);
    Put(b.b + GAME_BUILDING_POS_OFFSET, 20.0f);
    Check(Buildings() != both, "same cost and progress but the two sites traded places");
    Put(a.b + GAME_BUILDING_POS_OFFSET, 20.0f);
    Put(b.b + GAME_BUILDING_POS_OFFSET, 40.0f);
    Put(a.b + GAME_BUILDING_POS_OFFSET + 8, -81.0f);
    Check(Buildings() != both, "different site on the same x coordinate");
    Put(a.b + GAME_BUILDING_POS_OFFSET + 8, -80.0f);
    Put(a.b + GAME_BUILDING_POS_OFFSET + 4, 2.0f);
    Check(Buildings() != both, "different elevation");
    Put(a.b + GAME_BUILDING_POS_OFFSET, 20.001f);
    Put(a.b + GAME_BUILDING_POS_OFFSET + 4, -0.0f);
    Put(a.b + 0x3A0, 288.0f);
    Put(g_exeBase + GAME_WORLD_RVA + 0xAF8, 1);
    Put(g_exeBase + GAME_WORLD_RVA + 0x588, 700.0);
    Put(a.b + GAME_BUILDING_TYPE_OFFSET, b.type);
    Check(Buildings() == both, "coordinate noise, descriptor address, view and local build mode");
    Put(a.b + GAME_BUILDING_TYPE_OFFSET, a.type);
    Put(a.type + GAME_TYPE_CATEGORY_OFFSET, 14);
    Check(Buildings() != both, "different category");
    Put(a.type + GAME_TYPE_CATEGORY_OFFSET, 12);
    a.b[0x608] = 1;
    const auto rubles = Buildings();
    a.b[0x608] = 0;
    a.b[0x609] = 1;
    const auto dollars = Buildings();
    Check(both != rubles && both != dollars && rubles != dollars, "site payment currency");
    a.b[0x609] = 0;
    a.b[0x879] = 1;
    Check(Buildings() != both, "stopped site");
    Put(a.b + GAME_BUILDING_PROGRESS_OFFSET, 0.5f);
    const auto stopped = Buildings();
    a.b[0x879] = 0;
    Check(Buildings() != stopped, "resume partway through construction");
    Put(a.b + GAME_BUILDING_PROGRESS_OFFSET, 1.0f);
    const auto done = Buildings();
    a.b[0x879] = 1;
    a.b[0x608] = 1;
    Check(Buildings() == done, "finished building's old construction flags");
    Put(a.b + GAME_BUILDING_PROGRESS_OFFSET, 0.0f);
    a.b[0x879] = 0;
    Put(a.b + 0x618, a.stage);
    const auto empty = Buildings();
    a.b[0x608] = 0;
    Check(Buildings() == empty, "no construction stages");
    Put(a.b + 0x618, a.stage + 1);
    Check(Buildings() == empty, "incomplete stage record");
    Put(a.b + 0x618, a.stage + sizeof(a.stage));
    Put(a.b + GAME_BUILDING_TYPE_OFFSET, uintptr_t(0));
    const auto untyped = Buildings();
    Put(a.b + GAME_BUILDING_TYPE_OFFSET, uintptr_t(0x3f800000));
    a.b[0x879] = 1;
    Check(Buildings() == untyped, "a network site with a float in the type slot");
    void* unreadable = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    Check(unreadable != nullptr, "unreadable page allocated");
    Put(a.b + GAME_BUILDING_TYPE_OFFSET, unreadable);
    Check(Buildings() == untyped, "unreadable type does not lose the whole sample");
    Check(!Detail().site.valid, "unreadable construction type preserves the other records");
    if (unreadable) VirtualFree(unreadable, 0, MEM_RELEASE);
    Put(a.b + GAME_BUILDING_TYPE_OFFSET, a.type);
    Put(a.b + GAME_BUILDING_POS_OFFSET, std::numeric_limits<float>::quiet_NaN());
    const auto invalid = Buildings();
    Put(a.b + GAME_BUILDING_POS_OFFSET, 500000.0f);
    Check(Buildings() == invalid, "invalid positions");
    Check(!Detail().site.valid, "exclude invalid positions from site detail");

    if (!failures) puts("Construction checks passed.");
    return failures ? 1 : 0;
}

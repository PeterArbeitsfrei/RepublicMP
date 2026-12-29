// SPDX-License-Identifier: GPL-3.0-only
// From the repository root in an x64 Native Tools prompt:
// cl /nologo /std:c++20 /EHsc /DNOMINMAX /Icore tests\building_setting_target.cpp lockstep\building_settings.cpp
// building_setting_target.exe
// Exercise capture, local rollback and ordered playback on synthetic sites.
#include "../lockstep/building_settings.h"
#include "../lockstep/commands.h"
#include "../core/profile.h"
#include <vector>

static_assert(sizeof(BuildingSettingMsg) == 296 && offsetof(BuildingSettingMsg, value) == 24);

static std::vector<BuildingSettingMsg> pending;
static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)

void Logf(const char*, ...) {}
int Profile_GetInt(const char*, const char*, int fallback) { return fallback; }
void Profile_SetInt(const char*, const char*, int) {}
void Commands_Submit(int kind, const void* data, size_t size)
{
    CHECK(kind == LS_CMD_SETTING && size == sizeof(BuildingSettingMsg));
    if (size == sizeof(BuildingSettingMsg)) pending.push_back(*(const BuildingSettingMsg*)data);
}

alignas(8) static BYTE image[0x9E6A28], site[0x1420], other[0x1420], type[0x368];
static BYTE* buildings[2];

template<class T>
static void Put(BYTE* at, T value) { memcpy(at, &value, sizeof(value)); }

static void List(BYTE* first, BYTE* second = nullptr)
{
    buildings[0] = first;
    buildings[1] = second;
    Put(image + 0x9E6A18, buildings);
    Put(image + 0x9E6A20, buildings + (second ? 2 : 1));
}

static void Site(BYTE* b, unsigned id, float x = 10.f, float y = 5.f)
{
    memset(b, 0, sizeof(site));
    Put(b, id);
    Put(b + 0x318, type);
    Put(b + 0x350, x);
    Put(b + 0x354, y);
    Put(b + 0x358, 20.f);
}

static int Priority(const BYTE* b)
{
    int v;
    memcpy(&v, b + 0xE04, sizeof(v));
    return v;
}

static void Playback(unsigned id)
{
    Site(site, id);
    List(site);
    pending.clear();
    BuildingSettings_LockstepBaseline();
    Put(site + 0xE04, 2);
    BuildingSettings_LockstepDetect();
    CHECK(Priority(site) == 0 && pending.size() == 1);
    if (pending.size() != 1) return;
    const auto edit = pending.front();

    // Another player removed the site first. Neither a close neighbour
    // nor a replacement at precisely the original location owns this edit.
    List(other);
    for (float x : {10.25f, 10.f}) {
        Site(other, id + 1, x);
        CHECK(!BuildingSettings_ApplyCommand(edit));
        CHECK(Priority(other) == 0);
    }

    // Two lists with the same objects in different orders must agree,
    // including when the sites have the same x/z but differ in height.
    for (bool reversed : {false, true}) {
        Site(other, id + 1, 10.f, 5.5f);
        Site(site, id);
        List(reversed ? other : site, reversed ? site : other);
        CHECK(BuildingSettings_ApplyCommand(edit));
        CHECK(Priority(site) == 2 && Priority(other) == 0);
    }

    // A second distinct match is ambiguous, even with the same ID.
    Site(site, id);
    Site(other, id);
    CHECK(!BuildingSettings_ApplyCommand(edit));
    CHECK(Priority(site) == 0 && Priority(other) == 0);

    // Keep the coordinate guards for an ID that is no longer at the site.
    List(other);
    Site(other, id, 10.5f);
    CHECK(!BuildingSettings_ApplyCommand(edit) && Priority(other) == 0);
    Site(other, id, 10.f, 6.f);
    CHECK(!BuildingSettings_ApplyCommand(edit) && Priority(other) == 0);
    Site(other, id, 10.25f, 5.25f);
    CHECK(BuildingSettings_ApplyCommand(edit) && Priority(other) == 2);
    auto wrongCategory = edit;
    ++wrongCategory.category;
    CHECK(!BuildingSettings_ApplyCommand(wrongCategory));
}

static void ConstructionFlags()
{
    Site(site, 21);
    List(site);
    pending.clear();
    BuildingSettings_LockstepBaseline();
    site[0x608] = site[0x879] = 1;
    BuildingSettings_LockstepDetect();
    CHECK(pending.size() == 2 && !site[0x608] && !site[0x879]);
    if (pending.size() != 2) return;
    CHECK(pending[0].field == SETTINGS_FIELD_PAY && pending[1].field == SETTINGS_FIELD_STOP);
    // Reject before either game callback on the replacement.
    Site(other, 22);
    List(other);
    for (const auto& edit : pending) {
        CHECK(edit.buildingId == 21 && !BuildingSettings_ApplyCommand(edit));
    }
}

int main()
{
    ModHost host = {nullptr, image, sizeof(image), nullptr};
    BuildingSettings_Bind(&host);
    Put(type + 0x360, 3);
    for (unsigned id : {42u, 0u, 0xffffffffu}) Playback(id);
    ConstructionFlags();

    // Replacement between recording and detecting the edit, reusing
    // the same local address. Leave the replacement's settings alone.
    Site(site, 7);
    List(site);
    pending.clear();
    BuildingSettings_LockstepBaseline();
    Site(site, 8);
    Put(site + 0xE04, 1);
    BuildingSettings_LockstepDetect();
    CHECK(pending.empty() && Priority(site) == 1);
    if (failures) return 1;
    puts("Building setting targets: passed");
}

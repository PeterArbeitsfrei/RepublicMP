// SPDX-License-Identifier: GPL-3.0-only
// From the repository root in an x64 Developer Command Prompt:
// cl /nologo /std:c++20 /EHsc /DNOMINMAX /Icore tests\storage_settings.cpp lockstep\building_settings.cpp
// storage_settings.exe
//
// Use the real baseline, capture and apply functions with a single building
// in a synthetic world. No game or network needed.
#include "../lockstep/building_settings.h"
#include "../lockstep/commands.h"
#include "../core/profile.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <vector>

static_assert(sizeof(BuildingSettingMsg) == 296, "Keep the existing command size");

static std::vector<BuildingSettingMsg> commands;

void Logf(const char*, ...) {}
int Profile_GetInt(const char*, const char*, int fallback) { return fallback; }
void Profile_SetInt(const char*, const char*, int) {}

void Commands_Submit(int kind, const void* data, size_t size)
{
    assert(kind == LS_CMD_SETTING && size == sizeof(BuildingSettingMsg));
    commands.push_back(*(const BuildingSettingMsg*)data);
}

struct Entry {
    void* resource;
    float share, enabled;
};
static_assert(sizeof(Entry) == 16);

alignas(8) static BYTE image[0x9E6A28], building[0x1420], type[0x368], slots[64][0xE0];
static BYTE* list[] = {building};
static Entry rows[4097], extra;

static void Point(BYTE* address, const void* value)
{
    memcpy(address, &value, sizeof(value));
}

static void SetRows(int slot, Entry* begin, int n)
{
    Point(slots[slot] + 0x18, begin);
    Point(slots[slot] + 0x20, begin + n);
}

static void Baseline(int n, int slot = 0)
{
    memset(slots, 0, sizeof(slots));
    Point(building + 0x978, slots + slot + 1);
    for (int i = 0; i < n; ++i) rows[i] = {rows + i, 0.25f, 1.f};
    SetRows(slot, rows, n);
    commands.clear();
    BuildingSettings_LockstepBaseline();
}

static void Batch(int n, int slot)
{
    Baseline(n, slot);
    for (int i = 0; i < n; ++i) rows[i].enabled = 0.f;
    BuildingSettings_LockstepDetect();
    assert(commands.size() == (n + 31u) / 32);
    for (int i = 0; i < n; ++i) assert(rows[i].enabled == 1.f);
    BuildingSettings_LockstepDetect(); // No echo of a local edit.
    assert(commands.size() == (n + 31u) / 32);
    for (const auto& cmd : commands) {
        assert(cmd.count > 0 && cmd.count <= 32 && cmd.slot == slot);
        assert(BuildingSettings_ApplyCommand(cmd));
    }
    for (int i = 0; i < n; ++i)
        assert(rows[i].enabled == 0.f && rows[i].share == 0.25f && rows[i].resource == rows + i);
}

static void ConcurrentEdits(int n)
{
    Baseline(n);
    rows[0].enabled = 0.f;
    rows[n - 1].share = 0.75f;
    BuildingSettings_LockstepDetect();
    assert(commands.size() == 2 && rows[0].enabled == 1.f && rows[n - 1].share == 0.25f);
    const auto playerA = commands;

    // Another player changes a row between those two on the same baseline.
    commands.clear();
    rows[1].share = 0.5f;
    BuildingSettings_LockstepDetect();
    assert(commands.size() == 1 && rows[1].share == 0.25f);
    const auto playerB = commands.front();
    for (bool bFirst : {false, true}) {
        Baseline(n);
        if (bFirst) assert(BuildingSettings_ApplyCommand(playerB));
        for (auto& cmd : playerA) assert(BuildingSettings_ApplyCommand(cmd));
        if (!bFirst) assert(BuildingSettings_ApplyCommand(playerB));
        assert(rows[0].enabled == 0.f && rows[1].share == 0.5f && rows[n - 1].share == 0.75f);
    }
}

static void ChangedList()
{
    Baseline(33, 1);
    extra = {&extra, 0.5f, 1.f};
    SetRows(0, &extra, 1);
    BuildingSettings_LockstepBaseline();
    SetRows(0, rows, 2); // No longer the same list. Slot 1 must still use its own snapshot.
    rows[32].enabled = 0.f;
    BuildingSettings_LockstepDetect();
    assert(commands.size() == 1 && commands.front().slot == 1 && rows[32].enabled == 1.f);
    auto cmd = commands.front();
    SetRows(1, rows, 34);
    assert(!BuildingSettings_ApplyCommand(cmd) && rows[32].enabled == 1.f);
    SetRows(1, rows, 33);
    for (int bad : {-1, 0, 2, 33}) {
        cmd.count = bad;
        assert(!BuildingSettings_ApplyCommand(cmd) && rows[32].enabled == 1.f);
    }
    cmd.count = 1;
    cmd.value = (33ull << 32) | 0xFFFFFFFF;
    assert(!BuildingSettings_ApplyCommand(cmd));
    cmd = commands.front();
    cmd.slot = -1;
    assert(!BuildingSettings_ApplyCommand(cmd));
    cmd.slot = 2;
    assert(!BuildingSettings_ApplyCommand(cmd));
}

static void Legacy()
{
    Baseline(2);
    BuildingSettingMsg w = {};
    w.field = SETTINGS_FIELD_SLOT;
    w.count = 2;
    w.data[0] = 0.5f;
    w.data[2] = 0.75f;
    assert(BuildingSettings_ApplyCommand(w));
    assert(rows[0].share == 0.5f && rows[1].share == 0.75f);
    w.count = 1;
    assert(!BuildingSettings_ApplyCommand(w));
}

static void FailedWrite()
{
    Baseline(1);
    rows[0].enabled = 0.f;
    BuildingSettings_LockstepDetect();
    assert(commands.size() == 1);
    auto cmd = commands.front();
    commands.clear();

    // The slot can be read but no longer written. Neither method should
    // claim success: capture must not queue the edit it could not undo.
    auto entry = (Entry*)VirtualAlloc(nullptr, sizeof(Entry), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    assert(entry);
    *entry = rows[0];
    entry->enabled = 0.f;
    SetRows(0, entry, 1);
    DWORD previous;
    assert(VirtualProtect(entry, sizeof(Entry), PAGE_READONLY, &previous));
    BuildingSettings_LockstepDetect();
    assert(commands.empty());
    assert(!BuildingSettings_ApplyCommand(cmd));
    SetRows(0, rows, 1);
    assert(VirtualFree(entry, 0, MEM_RELEASE));
}

int main()
{
    Point(image + 0x9E6A18, list);
    Point(image + 0x9E6A20, list + 1);
    Point(building + 0x318, type);
    Point(building + 0x970, slots);
    ModHost host = {nullptr, image, sizeof(image), nullptr};
    BuildingSettings_Bind(&host);
    for (int n : {1, 32, 33, 65, 4096}) Batch(n, 0);
    Batch(33, 63);
    ConcurrentEdits(8);
    ConcurrentEdits(33);
    ConcurrentEdits(65);
    ChangedList();
    Legacy();
    FailedWrite();
    puts("Storage settings: passed");
}

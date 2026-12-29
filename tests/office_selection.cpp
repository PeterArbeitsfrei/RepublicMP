// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\office_selection.cpp lockstep\world_refs.cpp
// office_selection.exe
// Poll two copies of the assign tool with independent office addresses.
#define NOMINMAX
#include "host.h"
alignas(8) static BYTE image[0xA00000];
static struct Game {
    BYTE* operator+(size_t offset) const;
} game;
#define g_exeBase game
#include "../lockstep/office_selection.cpp"
#undef g_exeBase
#include <vector>

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static unsigned loads;
static bool loading, active = true;
static std::vector<SelectionMsg> sent;
void Logf(const char*, ...) {}
bool Commands_Capturing() { return active; }
unsigned Determinism_WorldLoads() { return loads; }
bool Determinism_WorldLoading() { return loading; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_OFFICE_SELECTION || size != sizeof(SelectionMsg)) abort();
    sent.push_back(*(const SelectionMsg*)data);
}

struct List {
    U64* begin;
    U64* end;
    U64* capacity;
    unsigned Count() const { return (unsigned)(end - begin); }
    void Set(U64* data, unsigned count)
    {
        begin = data;
        end = data + count;
        capacity = data + MAX_SELECTED + 1;
    }
};
struct Slot { U64 key; List list; };
static_assert(sizeof(Slot) == SLOT_BYTES);
static_assert(sizeof(SelectionMsg) == 4668);

static void Push(U64 at, const U64* office)
{
    auto& list = *(List*)at;
    if (list.end >= list.capacity) abort();
    *list.end++ = *office;
}

BYTE* Game::operator+(size_t offset) const
{
    return offset == PUSH_RVA ? (BYTE*)Push : image + offset;
}

struct City {
    alignas(8) BYTE tool[0x200];
    Slot slots[MAX_SLOTS];
    unsigned offices[MAX_SELECTED + 1];
    U64 buildings[MAX_SELECTED + 1], selected[MAX_SELECTED + 1], groups[MAX_SLOTS][MAX_SELECTED + 1];
    List& Selected() { return *(List*)(tool + SELECTED_OFFSET); }
    int& Mode() { return *(int*)(tool + MODE_OFFSET); }
    Slot*& Current() { return *(Slot**)(tool + CURRENT_SLOT_OFFSET); }
    void Init()
    {
        for (unsigned i = 0; i <= MAX_SELECTED; ++i) {
            offices[i] = 100 + i;
            selected[i] = buildings[i] = (U64)&offices[i];
            for (auto& group : groups) group[i] = buildings[i];
        }
        Selected().Set(selected, 2);
        for (unsigned i = 0; i < MAX_SLOTS; ++i) slots[i].list.Set(groups[i], i == 9 ? 3 : 0);
        *(Slot**)(tool + SLOTS_OFFSET) = slots;
        *(Slot**)(tool + SLOTS_OFFSET + 8) = slots + MAX_SLOTS;
        Current() = &slots[9];
    }
    void Show()
    {
        BYTE* world = g_exeBase + WORLD_RVA;
        *(BYTE**)(world + TOOL_OBJECT_OFFSET) = tool;
        *(U64**)(world + 0x11B08) = buildings;
        *(U64**)(world + 0x11B10) = buildings + MAX_SELECTED + 1;
    }
};

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    OfficeSelection_Bind(&host);
    WorldRefs_Bind(&host);
    g_ready = 1;
    static City a, b;
    a.Init();
    b.Init();
    a.Show();
    OfficeSelection_Poll();
    CHECK(sent.empty());

    // A new group too large for the shared command must not stick on one PC.
    a.slots[9].list.Set(a.groups[9], MAX_SLOT_OFFICES + 1);
    a.groups[9][0] = a.buildings[50];
    OfficeSelection_Poll();
    printf("slot sizes after poll: %u and %u\n", a.slots[9].list.Count(), b.slots[9].list.Count());
    CHECK(a.slots[9].list.Count() == 3 && a.groups[9][0] == a.buildings[0]);
    CHECK(sent.empty());

    // Refuse only the oversized lists; a second quick group, mode and
    // current key changed in the same frame are still one valid command.
    a.Selected().Set(a.selected, MAX_SELECTED + 1);
    a.slots[9].list.Set(a.groups[9], MAX_SLOT_OFFICES + 1);
    a.slots[6].list.Set(a.groups[6], MAX_SLOT_OFFICES);
    a.Current() = &a.slots[6];
    a.Mode() = 2;
    OfficeSelection_Poll();
    CHECK(a.Selected().Count() == 2 && a.slots[9].list.Count() == 3);
    CHECK(sent.size() == 1);
    if (!sent.empty()) {
        const auto& m = sent.front();
        CHECK(m.mode == 2 && m.current == 6 && m.selected == 2);
        CHECK(m.slotCount[6] == MAX_SLOT_OFFICES && m.slotCount[9] == 3);
        CHECK(m.slot[6][31].check == 131);
    }
    OfficeSelection_Poll();
    CHECK(sent.size() == 1);
    for (City* city : { &b, &a }) {
        city->Show();
        if (!sent.empty()) CHECK(OfficeSelection_ApplyCommand(&sent.front(), sizeof(SelectionMsg)));
        CHECK(city->Current() == &city->slots[6] && city->Mode() == 2);
        CHECK(city->Selected().Count() == 2 && city->slots[9].list.Count() == 3);
        CHECK(city->slots[6].list.Count() == MAX_SLOT_OFFICES && city->groups[6][31] == city->buildings[31]);
        OfficeSelection_Poll();
        CHECK(sent.size() == 1);
    }

    // A full, still pending selection can itself be the last valid edit.
    sent.clear();
    a.Selected().Set(a.selected, MAX_SELECTED);
    OfficeSelection_Poll();
    a.Selected().Set(a.selected, MAX_SELECTED + 1);
    OfficeSelection_Poll();
    CHECK(sent.size() == 1 && a.Selected().Count() == MAX_SELECTED);
    CHECK(sent.empty() || sent.front().selected == MAX_SELECTED);

    // Deletion, list compaction and address reuse before the next poll:
    // restore the surviving office, never the replacement or a removed one.
    sent.clear();
    a.buildings[0] = a.buildings[2];
    a.buildings[2] = 0;
    a.offices[1] = 501;
    a.slots[9].list.Set(a.groups[9], MAX_SLOT_OFFICES + 1);
    OfficeSelection_Poll();
    CHECK(a.slots[9].list.Count() == 1 && a.groups[9][0] == a.buildings[0]);
    CHECK(sent.size() == 1 && sent.front().slot[9][0].check == 102);

    // The last command ordered by the host supersedes the local player's
    // pending selection. One of its offices disappeared before replay.
    sent.clear();
    SelectionMsg remote = {};
    remote.magic = MAGIC;
    remote.mode = 1;
    remote.slots = MAX_SLOTS;
    remote.current = 4;
    remote.slotCount[4] = 2;
    remote.slot[4][0] = { 0, 1, 101 };
    remote.slot[4][1] = { 0, 5, 105 };
    b.offices[1] = 501;
    for (City* city : { &a, &b }) {
        city->Show();
        CHECK(OfficeSelection_ApplyCommand(&remote, sizeof(remote)));
        CHECK(city->slots[4].list.Count() == 1 && city->groups[4][0] == city->buildings[5]);
        CHECK(!city->Selected().Count() && city->Mode() == 1 && city->Current() == &city->slots[4]);
        city->slots[4].list.Set(city->groups[4], MAX_SLOT_OFFICES + 1);
        city->groups[4][0] = city->buildings[10];
        OfficeSelection_Poll();
        CHECK(city->slots[4].list.Count() == 1 && city->groups[4][0] == city->buildings[5]);
        CHECK(sent.empty());
    }

    // A save can contain a group over the limit. Never copy a prior
    // world's selection into that group, including on repeated polls.
    b.Show();
    ++loads;
    sent.clear();
    b.slots[9].list.Set(b.groups[9], MAX_SLOT_OFFICES + 1);
    OfficeSelection_Poll();
    OfficeSelection_Poll();
    CHECK(sent.empty() && b.slots[9].list.Count() == MAX_SLOT_OFFICES + 1);
    CHECK(b.groups[9][0] == b.buildings[0] && b.groups[9][32] == b.buildings[32]);
    b.slots[9].list.Set(b.groups[9], 5);
    OfficeSelection_Poll();
    CHECK(sent.empty());
    loading = true;
    b.slots[9].list.Set(b.groups[9], MAX_SLOT_OFFICES + 1);
    OfficeSelection_Poll();
    loading = false;
    OfficeSelection_Poll();
    CHECK(sent.empty() && b.slots[9].list.Count() == MAX_SLOT_OFFICES + 1);
    b.slots[9].list.Set(b.groups[9], 2);
    OfficeSelection_Poll();
    active = false;
    b.slots[9].list.Set(b.groups[9], MAX_SLOT_OFFICES + 1);
    OfficeSelection_Poll();
    CHECK(sent.empty() && b.slots[9].list.Count() == MAX_SLOT_OFFICES + 1);
    printf("office selection: %d failure(s)\n", failures);
    return failures != 0;
}

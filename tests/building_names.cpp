// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\building_names.cpp /link /OPT:REF
// building_names.exe
// Two players rename the same building before the host orders either edit.
#define NOMINMAX
#include "../lockstep/rename.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
struct Event {
    RenameMsg msg;
    const wchar_t* lines; // simulated follow-up from the rename window
};
static std::vector<Event> events;
static bool permitted = true;
static const float* expectedPoint;
void Logf(const char*, ...) {}
BYTE* AllocNear(BYTE*, SIZE_T) { return nullptr; }
bool Commands_PointInArea(const float* point, bool)
{
    CHECK(point == expectedPoint);
    return permitted;
}
void Commands_Submit(int kind, const void* data, size_t n)
{
    if (kind != LS_CMD_RENAME || n != sizeof(RenameMsg)) abort();
    events.push_back({ *(const RenameMsg*)data, nullptr });
}

struct Building {
    unsigned id;
    BYTE before[0x114 - 4];
    wchar_t name[64];
    BYTE after[0x350 - 0x194];
    float position[3];
};
struct Card {
    BYTE before[0x240];
    Building* target;
    BYTE after[0x258 - 0x248];
    int drawn;
};
static_assert(offsetof(Building, name) == 0x114 && offsetof(Building, position) == 0x350);
static_assert(offsetof(Card, drawn) == 0x258 && sizeof(RenameMsg) == 148);
alignas(8) static BYTE image[WORLD_RVA + 0x11B08 + 16];

struct Map {
    std::vector<Building> buildings;
    std::vector<Building*> list;
    Card other = {}, selected = {};
    Card* cards[2] = { &other, &selected };
    Map() : buildings(16385)
    {
        for (Building& b : buildings) {
            b.id = (unsigned)list.size() + 17;
            list.push_back(&b);
        }
        other.target = list.front();
        selected.target = list.back();
        wcscpy_s(selected.target->name, L"ABCD");
    }
    Building& Show()
    {
        *(Building***)(World() + 0x11B08) = list.data();
        *(Building***)(World() + 0x11B10) = list.data() + list.size();
        *(Card***)(World() + WINDOW_LIST) = cards;
        *(Card***)(World() + WINDOW_LIST + 8) = cards + 2;
        other.drawn = selected.drawn = 1;
        *(float*)(World() + NAMES_SHOWN) = 1;
        expectedPoint = selected.target->position;
        return *selected.target;
    }
};

static void Edit(Map& map, const wchar_t* text)
{
    Building& b = map.Show();
    Building before = b;
    size_t n = events.size();
    CHECK(Rename_Capture((U64)b.name, 64, (U64)text));
    CHECK(!memcmp(&before, &b, sizeof(b)) && map.selected.drawn == 1);
    CHECK(events.size() == n + 1);
    // The window submits the lines call next, before the UI snapshot ends.
    events.push_back({ {}, text });
}

static void Replay(Map& map)
{
    Building& b = map.Show();
    for (const auto& e : events) {
        if (!e.lines) {
            CHECK(Rename_ApplyCommand(&e.msg, sizeof(e.msg)));
            continue;
        }
        // What the lines callback sees at this point in the queue.
        wchar_t expected[64] = {};
        memcpy(expected, e.lines, wcslen(e.lines) * sizeof(wchar_t));
        CHECK(!memcmp(b.name, expected, sizeof(expected)));
        CHECK(map.selected.drawn == 0 && map.other.drawn == 1);
        CHECK(*(float*)(World() + NAMES_SHOWN) == -0.5f);
        map.selected.drawn = 1;
        *(float*)(World() + NAMES_SHOWN) = 1;
    }
}

int main()
{
    g_exeBase = image;
    Map host, guest;
    Building& b = guest.Show();
    CHECK(!Rename_Capture((U64)b.name, 63, (U64)L"Wrong length"));
    CHECK(!Rename_Capture((U64)(b.name + 1), 64, (U64)L"Wrong field"));
    CHECK(events.empty());
    Edit(host, L"XBCD");
    Edit(guest, L"ABCY");
    if (events.size() != 4) return 1;
    const RenameMsg& first = events.front().msg;
    CHECK(first.index == 16384);
    RenameMsg invalid = first;
    invalid.chars = 64;
    CHECK(!Rename_ApplyCommand(&invalid, sizeof(invalid)));
    invalid = first;
    invalid.text[1] = 0;
    CHECK(!Rename_ApplyCommand(&invalid, sizeof(invalid)));
    invalid = first;
    invalid.text[first.chars] = L'!';
    CHECK(!Rename_ApplyCommand(&invalid, sizeof(invalid)));
    invalid = first;
    invalid.index++;
    CHECK(!Rename_ApplyCommand(&invalid, sizeof(invalid)));
    ++b.id;
    CHECK(!Rename_ApplyCommand(&first, sizeof(first)));
    --b.id;
    permitted = false;
    CHECK(!Rename_ApplyCommand(&first, sizeof(first)));
    permitted = true;
    CHECK(!wcscmp(b.name, L"ABCD") && guest.selected.drawn == 1);
    Replay(host);
    Replay(guest);

    events.clear();
    wchar_t longest[64] = {};
    for (int i = 0; i < 63; ++i) longest[i] = wchar_t(0x410 + i % 32);
    wcscpy_s(b.name, L"Different local text");
    Edit(host, longest);
    Edit(host, L"Short");
    Edit(host, L"");
    Replay(host);
    Replay(guest);
    return failures != 0;
}

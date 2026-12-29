// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt in the project root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\city_names.cpp /link /OPT:REF
// city_names.exe
// The real host scan and rename capture/replay against two toy city lists.
#define NOMINMAX
#include "../lockstep/rename.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<RenameMsg> queued, sent;
static bool allowed = true;
void Logf(const char*, ...) {}
BYTE* AllocNear(BYTE*, SIZE_T) { return nullptr; }
bool Commands_PointInArea(const float*, bool) { return allowed; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_RENAME || size != sizeof(RenameMsg)) abort();
    queued.push_back(*(const RenameMsg*)data);
}

static void Send(U64 completed, const void* data, size_t size)
{
    if (completed != 17 || size != sizeof(RenameMsg)) abort();
    CHECK(Rename_ApplyCommand(data, size));
    sent.push_back(*(const RenameMsg*)data);
}

struct City {
    unsigned unused;
    float pos[3];
    wchar_t name[CITY_CHARS];
};
static_assert(offsetof(City, name) == CITY_NAME && sizeof(RenameMsg) == 148);
alignas(8) static BYTE image[WORLD_RVA + CITY_LIST + 16];
static void Show(City** cities, size_t n)
{
    *(City***)(World() + CITY_LIST) = cities;
    *(City***)(World() + CITY_LIST + 8) = cities + n;
}

int main()
{
    g_exeBase = image;
    City a{0, {1}, L"A"}, b{0, {2}, L"B"}, c{0, {3}, L"Host"}, d{0, {4}, L"D"};
    City other{0, {3}, L"Local"};
    City* host[] = {&a, &b, &c, &d};
    City* peer[] = {&a, &b, &other};
    Show(host, 2);
    Rename_PrimeCities();
    // The first placement creates a city. Even on pause, share its name
    // before the next click. A pending input stays in the ordinary queue.
    Show(host, 3);
    CHECK(Rename_Capture((U64)c.name, CITY_CHARS, (U64)L"Manual"));
    Rename_ShareNewCities(17, Send);
    CHECK(queued.size() == 1 && sent.size() == 1);
    if (failures) return 1;
    CHECK(sent[0].index == 2);
    Show(peer, 3);
    CHECK(Rename_ApplyCommand(&sent[0], sizeof(RenameMsg)) && !wcscmp(other.name, L"Host"));
    CHECK(Rename_ApplyCommand(&queued[0], sizeof(RenameMsg)) && !wcscmp(other.name, L"Manual"));
    Show(host, 3);
    Rename_PrimeCities();
    CHECK(Rename_ApplyCommand(&queued[0], sizeof(RenameMsg)));
    Rename_ShareNewCities(17, Send);
    CHECK(!wcscmp(c.name, L"Manual") && sent.size() == 1);

    // A deletion and addition cancel in the count. Reindexing old cities
    // alone must never produce a rename.
    sent.clear();
    Show(host + 1, 3);
    Rename_ShareNewCities(17, Send);
    CHECK(sent.size() == 1 && sent[0].index == 2 && sent[0].text[0] == 'D');
    std::swap(host[1], host[3]);
    Rename_ShareNewCities(17, Send);
    CHECK(sent.size() == 1);

    // Reuse an address at a new position and compact the list. An invalid
    // list must not discard the last good snapshot.
    sent.clear();
    c.pos[0] = 5;
    Show(host, 1);
    *(U64*)(World() + CITY_LIST + 8) = (U64)host + 1;
    Rename_ShareNewCities(17, Send);
    CHECK(sent.empty());
    Show(host, 3);
    Rename_ShareNewCities(17, Send);
    CHECK(sent.size() == 2 && sent[0].index == 0 && sent[1].index == 2);
    CHECK(!Rename_ApplyCommand(&queued[0], sizeof(RenameMsg)));
    if (failures) return 1;
    allowed = false;
    CHECK(!Rename_ApplyCommand(&sent.back(), sizeof(RenameMsg)));
    allowed = true;

    // A new session starts with its own baseline, including an empty map.
    sent.clear();
    Rename_ResetCities();
    Show(host, 4);
    Rename_PrimeCities();
    Rename_ShareNewCities(17, Send);
    CHECK(sent.empty());
    Rename_ResetCities();
    Show(host, 0);
    Rename_PrimeCities();
    Show(host, 1);
    Rename_ShareNewCities(17, Send);
    CHECK(sent.size() == 1 && sent[0].index == 0);
    if (!failures) puts("City name checks passed.");
    return failures ? 1 : 0;
}

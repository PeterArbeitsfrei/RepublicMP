// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\large_city_lists.cpp /link /OPT:REF
// large_city_lists.exe
// Exercise capture and replay on two maps with separate city and area objects.
#define NOMINMAX
#include "../lockstep/rename.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<RenameMsg> sent;
static bool permitted = true;
void Logf(const char*, ...) {}
BYTE* AllocNear(BYTE*, SIZE_T) { return nullptr; }
bool Commands_PointInArea(const float*, bool) { return permitted; }
void Commands_Submit(int kind, const void* data, size_t n)
{
    if (kind != LS_CMD_RENAME || n != sizeof(RenameMsg)) abort();
    sent.push_back(*(const RenameMsg*)data);
}

struct City {
    unsigned id;
    float position[3];
    wchar_t name[CITY_CHARS];
};
static_assert(offsetof(City, name) == CITY_NAME && sizeof(RenameMsg) == 148);
alignas(8) static BYTE image[WORLD_RVA + CITY_LIST + 16];

struct Map {
    std::vector<City> cities;
    std::vector<City*> list;
    explicit Map(unsigned n) : cities(n)
    {
        for (unsigned i = 0; i < n; ++i) {
            cities[i].position[0] = (float)i;
            list.push_back(&cities[i]);
        }
    }
    void Show(unsigned n)
    {
        *(City***)(World() + CITY_LIST) = list.data();
        *(City***)(World() + CITY_LIST + 8) = list.data() + n;
    }
};

static bool Replay(const RenameMsg& msg) { return Rename_ApplyCommand(&msg, sizeof(msg)); }

int main()
{
    g_exeBase = image;
    Map host(65536), guest(65536);
    // Crossing the former limit must still share the new, language-dependent name.
    Rename_ResetCities();
    host.Show(4096);
    Rename_ShareNewCities();
    CHECK(sent.empty());
    wcscpy_s(host.cities[4096].name, L"Host");
    wcscpy_s(guest.cities[4096].name, L"Local");
    host.Show(4097);
    Rename_ShareNewCities();
    Rename_ShareNewCities();
    CHECK(sent.size() == 1);
    guest.Show(4097);
    if (sent.size() == 1) CHECK(sent[0].index == 4096 && Replay(sent[0]));
    CHECK(!wcscmp(guest.cities[4096].name, L"Host"));

    // Even the first entry used to fall through to a local-only write.
    for (unsigned n : {4096u, 4097u, 65536u}) {
        sent.clear();
        host.Show(n);
        CHECK(Rename_Capture((U64)host.cities[0].name, CITY_CHARS, (U64)L"First"));
        CHECK(Rename_Capture((U64)host.cities[n - 1].name, CITY_CHARS, (U64)L"Last"));
        CHECK(sent.size() == 2);
        if (sent.size() != 2) continue;
        CHECK(sent[0].index == 0 && sent[1].index == n - 1);
        CHECK(Replay(sent[0]) && Replay(sent[1]));
        guest.Show(n);
        permitted = false;
        CHECK(!Replay(sent[1]));
        permitted = true;
        std::swap(guest.list[1], guest.list[n - 1]);
        CHECK(!Replay(sent[1]) && !guest.cities[1].name[0]);
        std::swap(guest.list[1], guest.list[n - 1]);
        CHECK(Replay(sent[0]) && Replay(sent[1]));
        for (unsigned i : {0u, n - 1}) CHECK(!wcscmp(guest.cities[i].name, host.cities[i].name));
        ++*(U64*)(World() + CITY_LIST + 8);
        CHECK(!Replay(sent[0]));
    }
    printf("Large city lists: %d failures\n", failures);
    return failures != 0;
}

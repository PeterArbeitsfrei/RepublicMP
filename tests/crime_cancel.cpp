// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\crime_cancel.cpp lockstep\world_refs.cpp /link /OPT:REF
// crime_cancel.exe
// Two players click the same case before the next lockstep boundary.
#define NOMINMAX
#include "host.h"
alignas(8) static BYTE image[0xA00000];
static struct Game {
    BYTE* operator+(size_t offset) const;
    operator BYTE*() const { return image; }
} game;
#define g_exeBase game
#include "../lockstep/crime_cancel.cpp"
#undef g_exeBase

static int failures, submitted, advances, closes;
static bool inArea = true;
static CrimeMsg sent;
#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); ++failures; } } while (0)
void Logf(const char*, ...) {}
BYTE* AllocNear(BYTE*, SIZE_T) { abort(); }
bool Commands_TakeUi() { return true; }
bool Commands_BuildingInArea(U64) { return inArea; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_CRIME_CANCEL || size != sizeof(sent)) abort();
    memcpy(&sent, data, size);
    ++submitted;
}

static void Advance(U64, U64, float) { ++advances; }
static void Close(U64 world, U64 c)
{
    ++closes;
    U64 list = Q(Q(world + 0x11B08)) + CASE_LIST;
    U64 end = Q(list + 8);
    if ((end - Q(list)) % 8) return;
    for (U64 at = Q(list); at < end; at += 8)
        if (Q(at) == c) {
            memmove((void*)at, (void*)(at + 8), end - at - 8);
            *(U64*)(list + 8) -= 8;
            return;
        }
    abort();
}

BYTE* Game::operator+(size_t offset) const
{
    if (offset == ADVANCE_RVA) return (BYTE*)Advance;
    if (offset == CLOSE_RVA) return (BYTE*)Close;
    if (offset >= sizeof(image)) abort();
    return image + offset;
}

struct Peer {
    alignas(8) BYTE station[0x1400], cases[3][0x78], owner[0x110], city[0x1C0], stats[0x340];
    U64 rows[3], buildings[1];

    void Open()
    {
        advances = closes = 0;
        memset(this, 0, sizeof(*this));
        *(int*)station = 89;
        buildings[0] = (U64)station;
        BYTE* world = image + WORLD_RVA;
        *(U64**)(world + 0x11B08) = buildings;
        *(U64**)(world + 0x11B10) = buildings + 1;
        *(int*)(world + kWorldCount[2]) = 0;
        *(U64**)(station + CASE_LIST) = rows;
        *(U64**)(station + CASE_LIST + 8) = rows + 3;
        *(U64*)(owner + OWNER_BUILDING) = (U64)city;
        *(U64*)(city + BUILDING_RECORD) = (U64)stats;
        for (int i = 0; i < 3; ++i) {
            rows[i] = (U64)cases[i];
            *(unsigned*)(cases[i] + CASE_TYPE) = 7;
            *(unsigned*)(cases[i] + CASE_KIND) = 2;
            *(U64*)(cases[i] + CASE_OWNER) = (U64)owner;
        }
    }

    CrimeMsg Click()
    {
        BYTE frame[0x158] = {};
        submitted = 0;
        Capture(rows[1], (U64)(image + WORLD_RVA), (U64)(station + CASE_LIST), (U64)frame);
        CHECK(submitted == 1 && frame[0x150] && !advances && !closes);
        return sent;
    }

    int Count() { return (int)(*(U64**)(station + CASE_LIST + 8) - rows); }

    void CheckStats(int n)
    {
        CHECK(*(int*)(image + WORLD_RVA + kWorldCount[2]) == n);
        CHECK(*(int*)(stats + kRecordCount[2]) == n);
        CHECK(advances == n && closes == n);
    }
};

int main()
{
    ModHost mod = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&mod);
    static Peer a, b;
    a.Open();
    auto first = a.Click();
    b.Open();
    auto second = b.Click();
    for (Peer* p : { &a, &b }) {
        p->Open();
        CHECK(CrimeCancel_ApplyCommand(&first, sizeof(first)));
        p->CheckStats(1);
        CHECK(!CrimeCancel_ApplyCommand(&second, sizeof(second)));
        printf("Two clicks on the middle case: %d cases left, %d closed\n", p->Count(), closes);
        CHECK(p->Count() == 2 && p->rows[0] == (U64)p->cases[0] && p->rows[1] == (U64)p->cases[2]);
        p->CheckStats(1);
    }

    b.Open();
    ++*(unsigned*)(b.cases[1] + CASE_KIND);
    CHECK(!CrimeCancel_ApplyCommand(&first, sizeof(first)));
    --*(unsigned*)(b.cases[1] + CASE_KIND);
    ++*(unsigned*)(b.cases[1] + CASE_TYPE);
    CHECK(!CrimeCancel_ApplyCommand(&first, sizeof(first)));
    --*(unsigned*)(b.cases[1] + CASE_TYPE);
    inArea = false;
    CHECK(!CrimeCancel_ApplyCommand(&first, sizeof(first)));
    inArea = true;
    ++*(int*)b.station;
    CHECK(!CrimeCancel_ApplyCommand(&first, sizeof(first)));
    --*(int*)b.station;
    --*(U64*)(b.station + CASE_LIST + 8); // partial pointer at the end
    CHECK(!CrimeCancel_ApplyCommand(&first, sizeof(first)));
    b.CheckStats(0);
    return failures != 0;
}

// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\building_signs.cpp lockstep\world_refs.cpp
// building_signs.exe
// Exercise the actual interface snapshot, rollback and command on two buildings.
#define NOMINMAX
#include "../lockstep/building_switches.cpp"

static_assert(sizeof(SwitchMsg) == 744);
static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<SwitchMsg> sent;
static bool allowed = true;
void Logf(const char*, ...) {}
bool Host_LowHeapPointer(U64) { return false; }
bool BuildingSettings_OwnsBuildingWord(const BYTE*, unsigned) { return false; }
bool BuildingSettings_OwnsSlotWord(const BYTE*, unsigned, unsigned, unsigned) { return false; }
bool Commands_Capturing() { return true; }
bool Commands_TakeUi() { return true; }
bool Commands_BuildingInArea(U64) { return allowed; }
U64 Commands_ApplyEpoch() { return 1; }
unsigned Determinism_WorldLoads() { return 1; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_BUILDING_SWITCH || size != sizeof(SwitchMsg)) abort();
    SwitchMsg m;
    memcpy(&m, data, size);
    sent.push_back(m);
}

void World_Money(double* rub, double* usd) { *rub = *usd = 0; }
U64 Determinism_StepCount() { return 1; }
bool Determinism_WorldLoading() { return false; }
bool SafeReadStr(const void*, char*, size_t) { return false; }

alignas(8) static BYTE image[0xA55000];
alignas(8) static BYTE local[BUILDING_BYTES], peer[BUILDING_BYTES];
static BYTE* objects[1];
static int refreshes;
static const wchar_t* expected;

static wchar_t* Letters(BYTE* b) { return (wchar_t*)(b + 0x3DE); }
static constexpr unsigned queueAt = 0x13000;
static U64 pending[2];
static void OnPush(U64 address, const U64* value)
{
    CHECK(address == (U64)(World() + queueAt));
    const U64 building = *value;
    U64* v = (U64*)address;
    if (!v[0]) {
        v[0] = v[1] = (U64)pending;
        v[2] = (U64)(pending + 2);
    }
    CHECK(v[1] < v[2]);
    if (v[1] < v[2]) {
        *(U64*)v[1] = building;
        v[1] += 8;
    }
    ++refreshes;
    CHECK(building == (U64)objects[0]);
    CHECK(expected && wcsncmp(Letters(objects[0]), expected, 36) == 0);
}

static void Start(const wchar_t* initial)
{
    for (BYTE* b : { local, peer }) {
        memset(b, 0, BUILDING_BYTES);
        *(unsigned*)b = 17;
        // The first and last aligned words each contain two unrelated bytes.
        *(unsigned short*)(b + 0x3DC) = b == local ? 0x0101 : 0x0202;
        *(unsigned short*)(b + 0x426) = b == local ? 0x0303 : 0x0404;
        Letters(b)[35] = L'!'; // old data beyond the terminator
        memcpy(Letters(b), initial, (wcslen(initial) + 1) * sizeof(wchar_t));
    }
}

static SwitchMsg Edit(BYTE* b, const wchar_t* text)
{
    objects[0] = b;
    sent.clear();
    BYTE before[BUILDING_BYTES];
    memcpy(before, b, sizeof(before));
    BuildingSwitches_Before(false);
    // A short edit writes only up to its terminator.
    memcpy(Letters(b), text, (wcslen(text) + 1) * sizeof(wchar_t));
    BuildingSwitches_After(false);
    CHECK(!memcmp(before, b, sizeof(before)));
    CHECK(sent.size() == 1);
    return sent.empty() ? SwitchMsg{} : sent.front();
}

static void Replay(const SwitchMsg& m, const wchar_t* text)
{
    expected = text;
    for (BYTE* b : { local, peer }) {
        objects[0] = b;
        int previous = refreshes;
        memset(World() + queueAt, 0, 24);
        CHECK(BuildingSwitches_ApplyCommand(&m, sizeof(m)));
        CHECK(pending[0] == (U64)b);
        // When the local edit is still queued, or two commands arrive
        // together, only one render request per building is necessary.
        CHECK(BuildingSwitches_ApplyCommand(&m, sizeof(m)));
        CHECK(refreshes == previous + 1);
        CHECK(wcsncmp(Letters(b), text, 36) == 0);
        CHECK(*(unsigned short*)(b + 0x3DC) == (b == local ? 0x0101 : 0x0202));
        CHECK(*(unsigned short*)(b + 0x426) == (b == local ? 0x0303 : 0x0404));
    }
    expected = nullptr;
}

static void Rejected(const SwitchMsg& m)
{
    objects[0] = peer;
    BYTE before[BUILDING_BYTES];
    memcpy(before, peer, sizeof(before));
    int previous = refreshes;
    CHECK(!BuildingSwitches_ApplyCommand(&m, sizeof(m)));
    CHECK(!memcmp(before, peer, sizeof(before)) && previous == refreshes);
}

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&host);
    BuildingSwitches_Bind(&host);
    CHECK(!g_signQueue.push);
    g_signQueue = {queueAt, OnPush};
    *(BYTE***)(World() + BUILDINGS_OFFSET) = objects;
    *(BYTE***)(World() + BUILDINGS_OFFSET + 8) = objects + 1;
    image[ENTER_RVA] = 1;

    // The high half of the eight bytes at +3E0 is 0x00000413, like a heap address.
    Start(L"");
    const wchar_t* brief = L"\u0410\u0411\u0412\u0413";
    Replay(Edit(local, brief), brief);

    Start(L"A");
    wchar_t longest[36] = {};
    for (int i = 0; i < 35; ++i) longest[i] = wchar_t(0x410 + i % 32);
    Replay(Edit(peer, longest), longest);
    Replay(Edit(local, brief), brief);
    Replay(Edit(peer, L""), L"");

    // Two players changed different middle words before either command ran.
    Start(L"ABCDEFGHIJK");
    SwitchMsg first = Edit(local, L"ABXDEFGHIJK");
    SwitchMsg last = Edit(peer, L"ABCDEFGHYJK");
    ++*(unsigned*)peer; // list position reused
    Rejected(first);
    --*(unsigned*)peer;
    allowed = false;
    Rejected(first);
    allowed = true;
    SwitchMsg bad = first;
    bad.count = 0;
    Rejected(bad);
    bad.count = 37;
    Rejected(bad);
    bad = first;
    bad.shape = 1;
    Rejected(bad);
    bad = first;
    memset(bad.words, 1, sizeof(bad.words)); // no terminator
    Rejected(bad);
    bad = first;
    memset(bad.words, 0, sizeof(bad.words)); // premature terminator
    Rejected(bad);
    bad = first;
    bad.kind = KIND_BUILDING;
    bad.count = 2;
    bad.words[0] = {0x3dc, 0, 1};
    bad.words[1] = {0x3e0, 0, 1};
    Rejected(bad);
    Replay(first, L"ABXDEFGHIJK");
    Replay(last, L"ABCDEFGHYJK");

    // Only adjacent flags changed. The peer already has a different sign,
    // including a terminator at +424 where the sender has stale data.
    Start(L"A");
    memcpy(Letters(peer), longest, sizeof(longest));
    peer[0x3DC] = local[0x3DC];
    peer[0x426] = local[0x426];
    sent.clear();
    objects[0] = local;
    int previous = refreshes;
    BuildingSwitches_Before(false);
    local[0x3DC] ^= 1;
    local[0x426] ^= 1;
    BuildingSwitches_After(false);
    CHECK(local[0x3DC] == 1 && local[0x426] == 3);
    CHECK(!sent.empty());
    objects[0] = peer;
    for (const auto& m : sent) CHECK(BuildingSwitches_ApplyCommand(&m, sizeof(m)));
    CHECK(peer[0x3DC] == 0 && peer[0x426] == 2);
    CHECK(refreshes == previous);
    CHECK(!memcmp(Letters(peer), longest, sizeof(longest)));
    // A replacement must keep both its ID and its own text even if the UI
    // was comparing the old occupant of that address.
    for (bool removed : {false, true}) {
        Start(L"OLD");
        objects[0] = local;
        sent.clear();
        BuildingSwitches_Before(false);
        if (removed) objects[0] = nullptr;
        else ++*(unsigned*)local;
        wcscpy_s(Letters(local), 36, L"NEW");
        BuildingSwitches_After(false);
        CHECK(sent.empty() && *(unsigned*)local == (removed ? 17u : 18u));
        CHECK(wcscmp(Letters(local), L"NEW") == 0);
    }

    // If a build has no known queue, or it is inconsistent, no push.
    U64* v = (U64*)(World() + queueAt);
    previous = refreshes;
    CHECK(!BuildingSign::Request({}, World(), (U64)local));
    v[0] = v[2] = (U64)pending;
    v[1] = (U64)(pending + 1);
    CHECK(!BuildingSign::Request(g_signQueue, World(), (U64)local));
    CHECK(refreshes == previous);
    return failures != 0;
}

// SPDX-License-Identifier: GPL-3.0-only
// In an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\unlimited_wallets.cpp /link /OPT:REF
// unlimited_wallets.exe
// Drive the actual wallet scopes with an in-memory world and no game.
#define NOMINMAX
#include "../lockstep/wallets.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
alignas(8) static BYTE image[WORLD_RVA + WORLD_LOANS + 16];
static int mode = SESSION_MODE_REPUBLICS, hostHalf;
static bool host;
int SaveSync_GetGameMode() { return mode; }
int SaveSync_GetGameVariant() { return SESSION_REPUBLICS_EQUAL; }
int SaveSync_GetHostSide() { return hostHalf; }
bool SaveSync_IsHostRole() { return host; }
void Logf(const char*, ...) {}
void ModSave_Put(const char*, const char*) {}
bool ModSave_Get(const char*, char*, size_t) { abort(); }
void ModSave_Add(const char*, ModSaveWriteFn, ModSaveReadFn) { abort(); }
bool Commands_VehicleSide(U64, U64*, float*) { abort(); }
BYTE* AllocNear(BYTE*, SIZE_T) { abort(); }
bool InstallInlineHook(void*, void*, void**, const BYTE*, size_t, const char*) { abort(); }

struct Balances {
    double rub0, usd0, rub1, usd1;
    bool operator==(const Balances&) const = default;
};

static Balances Read()
{
    Balances b = {};
    CHECK(Wallets_Read(&b.rub0, &b.usd0, &b.rub1, &b.usd1));
    return b;
}

static void Start(bool unlimited, bool isHost, const Balances& b)
{
    host = isHost;
    image[WORLD_RVA + WORLD_UNLIMITED] = unlimited;
    g_loaded[0] = { b.rub0, b.usd0 };
    g_loaded[1] = { b.rub1, b.usd1 };
    g_loadedFound = true;
    Wallets_AfterLoad(true);
}

static Balances Run(const Balances& b, bool isHost, int tools)
{
    Start(true, isHost, b);
    Wallets_SimBegin();
    // ToolEnter and ToolLeave suspend the tick on the drawing PC only.
    for (int i = 0; i < tools; ++i) {
        Wallets_SimEnd();
        Wallets_SimBegin();
    }
    Wallets_SimEnd();
    return Read();
}

int main()
{
    g_exeBase = image;
    const Balances pinned = { 1e8, 1e8, 1e8, 1e8 };
    const Balances uneven = { 70, 30, 40, 10 };
    for (hostHalf = 0; hostHalf < 2; ++hostHalf) {
        auto idle = Run(pinned, true, 0);
        auto drawing = Run(pinned, false, 1);
        printf("host side %d, idle %.0f, drawing %.0f\n", hostHalf, idle.rub0, drawing.rub0);
        CHECK(idle == drawing && idle == pinned);
        CHECK(Run(pinned, true, 40) == pinned);
        auto first = Run(uneven, false, 0);
        CHECK((first == Balances{70, 30, 70, 30}));
        CHECK(first == Run(uneven, true, 3));
        CHECK(first == Run(first, false, 2));
    }

    // Late resets the two currencies. Building transitions and saving
    // during that same tick must preserve the reset.
    hostHalf = 0;
    Start(true, false, uneven);
    Wallets_SimBegin();
    Rubles() = Dollars() = 1e8;
    for (int i = 0; i < 12; ++i) {
        int outer = ScopeBegin(1);
        int inner = ScopeBegin(0);
        ScopeEnd(inner);
        ScopeEnd(outer);
    }
    WriteSection();
    CHECK(Rubles() == 1e8 && Dollars() == 1e8);
    Wallets_SimEnd();
    CHECK(Read() == pinned);

    // Limited mode still splits unowned costs and bills the building's side.
    Start(false, false, uneven);
    Wallets_SimBegin();
    CHECK(Rubles() == 110 && Dollars() == 40);
    Rubles() -= 10;
    int owner = ScopeBegin(1);
    Dollars() -= 3;
    ScopeEnd(owner);
    Wallets_SimEnd();
    CHECK((Read() == Balances{65, 30, 35, 7}));
    CHECK(Rubles() == 35 && Dollars() == 7);
    mode = SESSION_MODE_COOP;
    Start(true, true, pinned);
    Wallets_SimBegin();
    Wallets_SimEnd();
    CHECK(!Wallets_On() && Rubles() == 35 && Dollars() == 7);
    return failures != 0;
}

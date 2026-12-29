// SPDX-License-Identifier: GPL-3.0-only
// In an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\wallet_rehost.cpp /link /OPT:REF
// wallet_rehost.exe
// Round-trip the wallet save callbacks with an in-memory world and section.
#define NOMINMAX
#include "../lockstep/wallets.cpp"
#include <map>
#include <string>

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
alignas(8) static BYTE image[WORLD_RVA + WORLD_LOANS + 16];
static int hostHalf;
static bool host;
static std::map<std::string, std::string> section;
int SaveSync_GetGameMode() { return SESSION_MODE_REPUBLICS; }
int SaveSync_GetGameVariant() { return SESSION_REPUBLICS_EAST_WEST; }
int SaveSync_GetHostSide() { return hostHalf; }
bool SaveSync_IsHostRole() { return host; }
void Logf(const char*, ...) {}
void ModSave_Put(const char* key, const char* value) { section[key] = value; }
bool ModSave_Get(const char* key, char* out, size_t size)
{
    auto it = section.find(key);
    return it != section.end() && strcpy_s(out, size, it->second.c_str()) == 0;
}
void ModSave_Add(const char*, ModSaveWriteFn, ModSaveReadFn) { abort(); }
bool Commands_VehicleSide(U64, U64*, float*) { abort(); }
BYTE* AllocNear(BYTE*, SIZE_T) { abort(); }
bool InstallInlineHook(void*, void*, void**, const BYTE*, size_t, const char*) { abort(); }

static void Rehost(int firstHost, bool wasHost, int nextHost)
{
    host = wasHost;
    hostHalf = firstHost;
    int local = wasHost ? firstHost : 1 - firstHost;
    Account expected[2] = {{1000, 200}, {200, 1000}};
    Rubles() = 1000;
    Dollars() = 200;
    ReadSection(false);
    Wallets_AfterLoad(true);
    CHECK(Rubles() == expected[local].rub && Dollars() == expected[local].usd);
    Wallets_SessionEnd();
    CHECK(!Wallets_On());

    // This PC keeps playing alone. Starting a host changes the next role
    // and side before RunHostJoin saves the world for everyone to load.
    Rubles() -= 32.5;
    Dollars() += 4;
    expected[local].rub -= 32.5;
    expected[local].usd += 4;
    host = true;
    hostHalf = nextHost;
    section.clear();
    WriteSection();
    ReadSection(true);
    Wallets_AfterLoad(true);
    Account actual[2] = {};
    CHECK(Wallets_Read(&actual[0].rub, &actual[0].usd, &actual[1].rub, &actual[1].usd));
    printf("former %s, side %d -> %d: %.1f/%.1f and %.1f/%.1f\n", wasHost ? "host" : "guest", local, nextHost,
           actual[0].rub, actual[0].usd, actual[1].rub, actual[1].usd);
    for (int i = 0; i != 2; ++i)
        CHECK(actual[i].rub == expected[i].rub && actual[i].usd == expected[i].usd);
    CHECK(Rubles() == expected[nextHost].rub && Dollars() == expected[nextHost].usd);

    // A separate solo load has no known account for the visible balances.
    Wallets_SessionEnd();
    ReadSection(true);
    Wallets_AfterLoad(false);
    Rubles() = Dollars() = 42;
    auto saved = section;
    section.clear();
    WriteSection();
    CHECK(section == saved);
}

// A save can run between the disconnect and the end of a tick or command.
static void DisconnectDuring(bool tick)
{
    host = true;
    hostHalf = 0;
    Rubles() = 1000;
    Dollars() = 200;
    ReadSection(false);
    Wallets_AfterLoad(true);
    if (tick) Wallets_SimBegin();
    else Wallets_CommandBegin(1);
    Wallets_SessionEnd();
    hostHalf = 1;
    section.clear();
    WriteSection();
    double rub0, usd0, rub1, usd1;
    CHECK(GetMoney("half0_rub", &rub0) && rub0 == 1000);
    CHECK(GetMoney("half0_usd", &usd0) && usd0 == 200);
    CHECK(GetMoney("half1_rub", &rub1) && rub1 == 200);
    CHECK(GetMoney("half1_usd", &usd1) && usd1 == 1000);
    if (tick) Wallets_SimEnd();
    else Wallets_CommandEnd();
    CHECK(Rubles() == 1000 && Dollars() == 200);
}

int main()
{
    g_exeBase = image;
    DisconnectDuring(true);
    DisconnectDuring(false);
    for (int first = 0; first != 2; ++first)
        for (int next = 0; next != 2; ++next) {
            Rehost(first, true, next);
            Rehost(first, false, next);
        }
    return failures != 0;
}

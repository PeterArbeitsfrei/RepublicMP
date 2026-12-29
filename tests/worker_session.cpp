// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\worker_session.cpp /link /OPT:REF
// worker_session.exe
// Use the production worker slots and readers without a game or UI.
#define NOMINMAX
#include "../lockstep/world_workers.cpp"

static int failures, player, submissions;
static bool republics, host, capturing;
static WorkersMsg last;
static_assert(sizeof(WorkersMsg) == 12);
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)

void Logf(const char*, ...) {}
BYTE* AllocNear(BYTE*, SIZE_T) { return nullptr; }
bool SaveSync_IsHostRole() { return host; }
int Commands_ApplyingPlayer() { return player; }
bool Commands_PerPlayer() { return republics; }
bool Commands_Capturing() { return capturing; }
void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_WORKERS || size != sizeof(last)) abort();
    memcpy(&last, data, size);
    ++submissions;
}

static __int64 Limit(int who)
{
    player = who;
    return WorkersAt(0); // no native widget outside the shared world
}

static void Apply(int who, int workers)
{
    player = who;
    WorkersMsg m{MAGIC, 1, workers};
    CHECK(WorldWorkers_ApplyCommand(&m, sizeof(m)));
}

int main()
{
    alignas(8) static BYTE image[WORLD_RVA + WIDGET_OFFSET + 8];
    g_exeBase = image;
    host = republics = capturing = true;
    WorkersMsg save{MAGIC, 1, 5};
    WorldWorkers_SetActive(true);
    Collect(save);
    Apply(1, 50);
    CHECK(Limit(0) == 5 && Limit(1) == 50 && Limit(-1) == 5);
    Collect({MAGIC, 1, 9}); // still pending at disconnect
    CHECK(submissions == 1 && last.workers == 9);
    WorldWorkers_SetActive(false);
    CHECK(Limit(0) == kSkip && Limit(1) == kSkip);
    Hold(1, {MAGIC, 1, 50}); // a last frame can finish after disconnect
    CHECK(Limit(1) == kSkip);

    // The old host and a fresh guest load the same save. Both builders
    // must read 5 for the guest, even if the host's field never changed.
    WorldWorkers_SetActive(true);
    CHECK(Limit(1) == kSkip);
    Collect(save);
    CHECK(Limit(0) == 5 && Limit(1) == 5 && submissions == 1);
    Collect({MAGIC, 1, 9});
    CHECK(submissions == 2 && last.workers == 9);
    host = false;
    WorldWorkers_SetActive(true); // reload without an intervening idle frame
    Collect(save);
    CHECK(Limit(0) == 5 && Limit(1) == 5 && submissions == 2);

    // Co-op uses one shared slot. Zero is a valid limit.
    republics = false;
    WorldWorkers_SetActive(true);
    Collect({MAGIC, 1, 0});
    CHECK(Limit(0) == 0 && Limit(1) == 0);
    Apply(1, 17);
    CHECK(Limit(0) == 17 && Limit(1) == 17);
    WorldWorkers_SetActive(false);
    CHECK(Limit(0) == kSkip);

    // A probe replay has no local capture, but its last ordered edit
    // must still be available on later frames of that run.
    capturing = false;
    WorldWorkers_SetActive(true);
    CHECK(Limit(0) == kSkip);
    Apply(0, 12);
    WorldWorkers_Collect();
    CHECK(Limit(0) == 12);
    WorldWorkers_SetActive(false);
    CHECK(Limit(0) == kSkip && submissions == 2);
    if (!failures) puts("Construction worker session checks passed.");
    return failures != 0;
}

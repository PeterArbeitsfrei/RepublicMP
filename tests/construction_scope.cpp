// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /std:c++20 /EHsc /Icore tests\construction_scope.cpp
// construction_scope.exe
#define NOMINMAX
#include "../world/view_list_scope.cpp"

void Logf(const char*, ...) {}
const NetCategoryInfo* Networks_GetCategoryInfo(int category)
{
    static NetCategoryInfo info = { "road", 0, true };
    return category == 0 ? &info : nullptr;
}

#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)
alignas(8) static BYTE image[WORLD_THIS_RVA + 8], renderer[RENDERER_LOCK_OFFSET + sizeof(CRITICAL_SECTION)];
alignas(8) static BYTE network[NET_SECOND_OFFSET + 24];

int main()
{
    auto& attempt = g_constructionReplay;
    g_exeBase = image;
    auto& display = *(__int64*)(image + RENDERER_RVA);
    auto& roads = *(__int64*)(image + WORLD_THIS_RVA);
    auto* lock = (CRITICAL_SECTION*)(renderer + RENDERER_LOCK_OFFSET);
    InitializeCriticalSection(lock);

    // A missing renderer must not let any later piece of this attempt through.
    attempt.BeginAttempt();
    CHECK(!ViewListScope_Begin(0, 0, 1, 1));
    display = (__int64)renderer;
    CHECK(!ViewListScope_Begin(0, 0, 1, 1));
    CHECK(attempt.Finish(100) == ConstructionReplay::Retry);
    CHECK(!g_rendererLock && !g_depth);

    // An invalid committed vector is detected before calling the allocator.
    roads = (__int64)network;
    *(__int64*)(network + NET_WHOLE_OFFSET + 8) = 1;
    attempt.BeginAttempt();
    CHECK(!ViewListScope_Begin(0, 0, 1, 1));
    CHECK(attempt.Finish(200) == ConstructionReplay::Retry);
    CHECK(!g_rendererLock && !g_depth && !g_netCount && !lock->RecursionCount);

    // The next frame can prepare the same command. Nested scopes share one lock.
    roads = 0;
    attempt.BeginAttempt();
    CHECK(ViewListScope_Begin(0, 0, 1, 1));
    CHECK(ViewListScope_Begin(1, 1, 2, 2));
    ViewListScope_End();
    CHECK(g_depth == 1 && lock->RecursionCount == 1);
    ViewListScope_End();
    CHECK(!g_rendererLock && !g_depth && !lock->RecursionCount);
    CHECK(attempt.Finish(300) == ConstructionReplay::Done);

    // A failure on a later piece must not restart a partly applied action.
    attempt.BeginAttempt();
    CHECK(ViewListScope_Begin(0, 0, 1, 1));
    ViewListScope_End();
    display = 0;
    CHECK(!ViewListScope_Begin(0, 0, 1, 1));
    CHECK(attempt.Finish(400) == ConstructionReplay::Resync);

    attempt = {};
    for (unsigned ms : { 0u, 4999u, 5000u }) {
        attempt.BeginAttempt();
        CHECK(!ViewListScope_Begin(0, 0, 1, 1));
        CHECK(attempt.Finish(ms) == (ms < 5000 ? ConstructionReplay::Retry : ConstructionReplay::Resync));
    }
    DeleteCriticalSection(lock);
    puts("Shared view retry, cleanup and recovery checks passed.");
}

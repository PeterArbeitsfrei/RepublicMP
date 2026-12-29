// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt at the repository root:
// cl /nologo /std:c++20 /EHsc /Icore tests\research_assignment.cpp lockstep\world_refs.cpp
// research_assignment.exe
// Exercise the actual research handlers with two worlds and two laboratories.
#define NOMINMAX
#include "../lockstep/research.cpp"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
static std::vector<ResearchMsg> submitted;
static U64 epoch, denied;
static unsigned generation;
static bool loading;
alignas(8) static BYTE image[0xA55000];

void Logf(const char*, ...) {}
bool Commands_TakeUi() { return true; }
bool Commands_BuildingInArea(U64 b) { return !b || b != denied; }
U64 Commands_ApplyEpoch() { return epoch; }
unsigned Determinism_WorldLoads() { return generation; }
bool Determinism_WorldLoading() { return loading; }
void Commands_Submit(int kind, const void* data, size_t n)
{
    if (kind != LS_CMD_RESEARCH || n != sizeof(ResearchMsg)) abort();
    submitted.push_back(*(const ResearchMsg*)data);
}

struct Map {
    unsigned id[2] = {13, 24};
    U64 labs[2] = {(U64)&id[0], (U64)&id[1]};
    alignas(8) BYTE project[ENTRY_BYTES] = {};
    U64& Assigned() { return *(U64*)(project + ENTRY_BUILDING); }
    void Select()
    {
        BYTE* world = image + WORLD_RVA;
        *(U64**)(world + 0x11B08) = labs;
        *(U64**)(world + 0x11B10) = labs + 2;
        *(BYTE**)(world + LIST_OFFSET) = project;
        *(BYTE**)(world + LIST_OFFSET + 8) = project + ENTRY_BYTES;
    }
    ResearchMsg Edit(U64 chosen)
    {
        Select();
        submitted.clear();
        U64 previous = Assigned();
        Research_Before(false);
        Assigned() = chosen;
        Research_After(false);
        CHECK(submitted.size() == 1 && Assigned() == previous);
        return submitted.empty() ? ResearchMsg{} : submitted.front();
    }
};

static bool Replay(const ResearchMsg& msg) { return Research_ApplyCommand(&msg, sizeof(msg)); }

int main()
{
    ModHost host = { nullptr, image, sizeof(image), nullptr };
    WorldRefs_Bind(&host);
    Research_Bind(&host);
    image[PRESS_RVA] = 1;
    Map a, b;
    ResearchMsg start = a.Edit(a.labs[0]);
    for (Map* p : { &a, &b }) {
        p->Select();
        CHECK(Replay(start) && p->Assigned() == p->labs[0]);
    }

    // Both players suspended the same project. A new lab started it in between.
    ResearchMsg first = a.Edit(0), late = b.Edit(0);
    for (Map* p : { &a, &b }) {
        p->Select();
        CHECK(Replay(first) && !p->Assigned());
    }
    ResearchMsg next = a.Edit(a.labs[1]);
    for (Map* p : { &a, &b }) {
        p->Select();
        CHECK(Replay(next) && p->Assigned() == p->labs[1]);
        CHECK(!Replay(late) && p->Assigned() == p->labs[1]);
    }

    a.Assigned() = a.labs[1];
    ResearchMsg stop = a.Edit(0);
    denied = a.labs[1];
    CHECK(!Replay(stop) && a.Assigned() == a.labs[1]);
    denied = 0;
    CHECK(Replay(stop) && !a.Assigned());

    // A new world has a research list of the same length at a different address.
    submitted.clear();
    a.Assigned() = a.labs[0];
    Research_Before(false);
    ++generation;
    b.Select();
    b.Assigned() = b.labs[1];
    Research_After(false);
    CHECK(submitted.empty() && b.Assigned() == b.labs[1]);

    for (int when = 0; when < 3; ++when) {
        submitted.clear();
        b.Assigned() = b.labs[1];
        loading = when == 0;
        Research_Before(false);
        b.Assigned() = 0;
        if (when == 1) loading = true;
        if (when == 2) ++epoch;
        Research_After(false);
        CHECK(submitted.empty() && !b.Assigned());
        loading = false;
    }
    printf("research assignment: %d failures\n", failures);
    return failures != 0;
}

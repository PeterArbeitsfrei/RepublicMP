// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt in the project root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\factory_directions.cpp /link /OPT:REF
// factory_directions.exe
// Exercise the real factory tool's capture, rollback and command playback.
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include "../world/networks.cpp"

void Logf(const char*, ...) {}
bool InstallInlineHook(void*, void*, void**, const BYTE*, size_t, const char*) { return false; }
bool Commands_TakeLocal() { return false; }
bool Commands_TakeUi() { return false; }
bool BuildModes_ReadUi(BuildMode&) { return false; }
bool Commands_Applying() { return false; }
bool Commands_PointInArea(const float*, bool) { return false; }
bool ViewListScope_Begin(float, float, float, float) { return false; }
void ViewListScope_End() {}
RoadCommitFn g_origRoadCommit = nullptr;

static int failures;
#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); ++failures; } } while (0)
alignas(8) static BYTE image[0xA55000], manager[0x300];
struct Connection {
    alignas(8) BYTE edge[0x1C0], start[0x80], end[0x80];
    void Init(float x, int direction, bool reverse = false)
    {
        *(float*)(start + NODE_POS_OFFSET) = x;
        *(float*)(end + NODE_POS_OFFSET) = x + 10.f;
        *(__int64*)(edge + SEG_NODE0_OFFSET) = (__int64)(reverse ? end : start);
        *(__int64*)(edge + SEG_NODE1_OFFSET) = (__int64)(reverse ? start : end);
        Dir() = direction;
    }
    int& Dir() { return *(int*)(edge + SEG_DIRECTION_OFFSET); }
};
static std::vector<NetDirectionMsg> sent;
static Connection* changed;
static int before;

void Commands_Submit(int kind, const void* data, size_t size)
{
    if (kind != LS_CMD_DIRECTION || size != sizeof(NetDirectionMsg)) abort();
    CHECK(changed->Dir() == before); // already rolled back before queuing
    sent.push_back(*(const NetDirectionMsg*)data);
}

static void Show(__int64* edges, int n)
{
    *(__int64**)(manager + MGR_SEGMENTS_BEGIN_OFFSET) = edges;
    *(__int64**)(manager + MGR_SEGMENTS_END_OFFSET) = edges + n;
}

static void Click(Connection& c, int direction)
{
    sent.clear();
    changed = &c;
    before = c.Dir();
    Networks_LockstepDirectionsBaseline();
    c.Dir() = direction;
    Networks_LockstepDirectionsDetect();
    CHECK(c.Dir() == before);
}

int main()
{
    g_exe = (HMODULE)image;
    g_exeBase = image;
    *(__int64*)(GetWorldThisPtr() + g_categories[NET_CATEGORY_FACTORYCONN].managerOffset) = (__int64)manager;
    Connection a = {}, b = {}, peer = {};
    __int64 edges[] = { (__int64)a.edge, (__int64)b.edge };
    __int64 remote[] = { (__int64)peer.edge };

    // Coincident endpoints and equal point counts. A lookup cannot tell
    // them apart. Roll back the clicked edge only, in either list order.
    for (bool reverse : {false, true}) {
        a.Init(1.f, 1);
        b.Init(1.f, 0, reverse);
        Show(edges, 2);
        Click(b, 2);
        CHECK(sent.empty() && a.Dir() == 1 && b.Dir() == 0);
        std::swap(edges[0], edges[1]);
    }

    // A nearby connection inside the tool's snap radius is a different edge.
    a.Init(1.2f, 1);
    b.Init(1.f, 0);
    Click(b, 2);
    CHECK(sent.size() == 1 && a.Dir() == 1 && b.Dir() == 0);
    if (sent.size() == 1) {
        auto command = sent.front();
        CHECK(Networks_ApplyCommandDirection(command) && a.Dir() == 1 && b.Dir() == 2);
        peer.Init(1.f, 0, true);
        Show(remote, 1);
        CHECK(Networks_ApplyCommandDirection(command) && peer.Dir() == 1);
        command.direction = 0;
        CHECK(Networks_ApplyCommandDirection(command) && peer.Dir() == 0);
        // A second player added an indistinguishable edge before playback.
        a.Init(1.f, 1);
        b.Init(1.f, 2);
        Show(edges, 2);
        CHECK(!Networks_ApplyCommandDirection(command) && a.Dir() == 1 && b.Dir() == 2);
        std::swap(edges[0], edges[1]);
        CHECK(!Networks_ApplyCommandDirection(command) && a.Dir() == 1 && b.Dir() == 2);
    }

    // A new connection at a reused address has no previous direction here.
    a.Init(5.f, 1);
    Show(edges, 2);
    sent.clear();
    Networks_LockstepDirectionsBaseline();
    a.Init(6.f, 2);
    Networks_LockstepDirectionsDetect();
    CHECK(sent.empty() && a.Dir() == 2);

    // Two players edit distinct parallel connections on the same baseline.
    // Exchange the edits, then reverse the list order for the second world.
    a.Init(1.2f, 0);
    b.Init(1.f, 0);
    Click(a, 1);
    CHECK(sent.size() == 1);
    if (sent.size() == 1) {
        const auto first = sent.front();
        Click(b, 2);
        CHECK(sent.size() == 1);
        if (sent.size() == 1) {
            for (int i = 0; i < 2; ++i) {
                a.Dir() = b.Dir() = 0;
                std::swap(edges[0], edges[1]);
                CHECK(Networks_ApplyCommandDirection(first));
                CHECK(Networks_ApplyCommandDirection(sent.front()));
                CHECK(a.Dir() == 1 && b.Dir() == 2);
            }
        }
    }

    // A large map still has to carry the last connection in both directions.
    static Connection many[4097];
    static __int64 list[4097];
    for (int i = 0; i < 4097; ++i) {
        many[i].Init(float(i), 0);
        list[i] = (__int64)many[i].edge;
    }
    Show(list, 4097);
    Click(many[4096], 1);
    CHECK(sent.size() == 1);
    if (sent.size() == 1) {
        CHECK(Networks_ApplyCommandDirection(sent[0]) && many[4096].Dir() == 1);
        CHECK(many[4095].Dir() == 0);
        peer.Init(4096.f, 0);
        Show(remote, 1);
        CHECK(Networks_ApplyCommandDirection(sent[0]) && peer.Dir() == 1);
    }
    if (failures) return 1;
    puts("Factory connection directions passed.");
}

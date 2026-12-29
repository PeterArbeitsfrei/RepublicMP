// SPDX-License-Identifier: GPL-3.0-only
// From an x64 Native Tools prompt in the project root:
// cl /nologo /std:c++20 /EHsc /Gy /Icore tests\demolition_lookup.cpp /link /OPT:REF
// demolition_lookup.exe
// Exercise the production resolver and stop before any game call.
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include "../world/networks.cpp"

static int attempts, failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("line %d failed: %s\n", __LINE__, #x); } } while (0)
alignas(8) static BYTE image[0xA55000], network[0x800];
static const __int64 manager = (__int64)network;
void Logf(const char*, ...) {}
bool InstallInlineHook(void*, void*, void**, const BYTE*, size_t, const char*) { return false; }
bool Commands_TakeLocal() { return false; }
bool Commands_TakeUi() { return false; }
bool BuildModes_ReadUi(BuildMode&) { return false; }
bool Commands_Applying() { return false; }
bool Commands_PointInArea(const float*, bool) { return false; }
void Commands_Submit(int, const void*, size_t) { abort(); }
bool ViewListScope_Begin(float, float, float, float) { ++attempts; return false; }
void ViewListScope_End() { abort(); }
RoadCommitFn g_origRoadCommit = nullptr;

struct Edge {
    alignas(8) BYTE edge[0x100], nodes[2][0x40];
    NetPoint points[3];
    __int64 Addr() { return (__int64)edge; }
    NetPiece Set(float x, float z, bool loop = false)
    {
        NetPiece piece = {};
        piece.rangeStart = -1;
        piece.rangeEnd = piece.segPointCount = 3;
        piece.segStart[0] = x;
        piece.segEnd[0] = loop ? x : x + 20;
        piece.segStart[2] = piece.segEnd[2] = z;
        memcpy(nodes[0] + NODE_POS_OFFSET, piece.segStart, 12);
        memcpy(nodes[1] + NODE_POS_OFFSET, piece.segEnd, 12);
        *(BYTE**)(edge + SEG_NODE0_OFFSET) = nodes[0];
        *(BYTE**)(edge + SEG_NODE1_OFFSET) = nodes[loop ? 0 : 1];
        *(NetPoint**)(edge + SEG_POINTS_BEGIN_OFFSET) = points;
        *(NetPoint**)(edge + SEG_POINTS_END_OFFSET) = points + 3;
        for (int i = 0; i < 3; ++i) {
            points[i].pos[0] = x + (i + 1) * 5;
            points[i].pos[2] = z;
        }
        return piece;
    }
};

int main()
{
    g_exe = (HMODULE)image;
    g_exeBase = image;
    const auto* info = Networks_GetCategoryInfo(NET_CATEGORY_ROAD);
    *(__int64*)(GetWorldThisPtr() + info->managerOffset) = manager;
    // A valid batch reaches ViewListScope_Begin. The guard also keeps the
    // standalone version from entering any game routine after that point.
    *(BYTE*)(GetWorldThisPtr() + TOOL_GUARD1_OFFSET) = 1;
    Edge ordinary = {}, a = {}, b = {}, loop = {}, twin = {};
    __int64 edges[] = { ordinary.Addr(), a.Addr(), b.Addr(), loop.Addr(), twin.Addr() };
    *(__int64**)(manager + MGR_SEGMENTS_BEGIN_OFFSET) = edges;
    auto& end = *(__int64**)(manager + MGR_SEGMENTS_END_OFFSET);
    NetDemolishMsg batch = {};
    batch.category = NET_CATEGORY_ROAD;
    batch.pieceCount = 2;
    batch.pieces[0] = ordinary.Set(50, 60);
    // Review fixture: both named edges have unique endpoints, but a
    // demolition message cannot distinguish their equal edge checks.
    batch.pieces[1] = a.Set(3525, 9300);
    b.Set(3875, 11950);
    bool removed = false;
    end = edges + 2;
    ApplyDemolishPieces(batch, &removed);
    CHECK(attempts == 1 && !removed);
    end = edges + 3;
    CHECK(EdgeCheck(a.Addr()) == EdgeCheck(b.Addr()));
    CHECK(!FindCheckedSegment(manager, EdgeCheck(a.Addr())));
    attempts = 0;
    CHECK(!ApplyDemolishPieces(batch, &removed));
    printf("First-piece attempts with ambiguous second edge: %d\n", attempts);
    CHECK(attempts == 0 && !removed);

    // A named loop has no upgrade direction, but a pair of distinct cut
    // points selects a range on it without an orientation decision.
    NetPiece piece = loop.Set(10, 800, true);
    end = edges + 4;
    const unsigned check = EdgeCheck(loop.Addr());
    CHECK(FindCheckedSegment(manager, check) == loop.Addr());
    CHECK(!CheckPiece(info, piece));
    *(unsigned long long*)(manager + MGR_UPG_SEGMENT_OFFSET) = loop.Addr();
    *(int*)(manager + MGR_UPG_RANGE_START_OFFSET) = 0;
    *(int*)(manager + MGR_UPG_RANGE_END_OFFSET) = 2;
    NetDemolishMsg cut = {};
    cut.category = NET_CATEGORY_ROAD;
    cut.hasRange = 1;
    cut.edgeIndex = 3;
    memcpy(cut.rangeA, loop.points[2].pos, 12);
    memcpy(cut.rangeB, loop.points[0].pos, 12);
    int start, finish, left, right;
    CHECK(AdoptSenderRange(manager, cut, &start, &finish, &left, &right));
    CHECK(left == 0 && right == 2);
    twin.Set(10, 800, true);
    end = edges + 5;
    CHECK(!FindCheckedSegment(manager, check));
    twin.Set(10, 800.0003f, true);
    CHECK(!FindCheckedSegment(manager, check));
    return failures != 0;
}

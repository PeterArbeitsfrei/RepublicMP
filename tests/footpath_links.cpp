// SPDX-License-Identifier: GPL-3.0-only
// From the repo root in an MSVC x64 tools prompt:
// cl /nologo /std:c++20 /EHsc /Gy /O2 /Icore tests\footpath_links.cpp /link /OPT:REF
// footpath_links.exe
// The road lists and hover globals below are local test data. No game needed.
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include "../world/networks.cpp"

// Unrelated tool entry points referenced by networks.cpp.
void Logf(const char*, ...) {}
bool InstallInlineHook(void*, void*, void**, const BYTE*, size_t, const char*) { return false; }
bool Commands_TakeLocal() { return false; }
bool Commands_Applying() { return false; }
bool Commands_PointInArea(const float*, bool) { return false; }
void Commands_Submit(int, const void*, size_t) {}
bool ViewListScope_Begin(float, float, float, float) { return false; }
void ViewListScope_End() {}
RoadCommitFn g_origRoadCommit = nullptr;

#define CHECK(x) do { if (!(x)) { printf("line %d failed: %s\n", __LINE__, #x); return 1; } } while (0)
alignas(8) static BYTE image[0xA55000], roads[0x300], paths[0x800], edges[2][0x30];
struct Node { int unused; float xyz[3]; };

int main()
{
    g_exe = (HMODULE)image;
    g_exeBase = image;
    __int64& roadManager = *(__int64*)(GetWorldThisPtr() + ROAD_NETWORK_OFFSET);
    __int64& hoverEdge = *(__int64*)(image + HOVER_ROAD_EDGE_RVA);
    int& hoverPoint = *(int*)(image + HOVER_ROAD_POINT_RVA);
    __int64& hoverNode = *(__int64*)(image + HOVER_ROAD_NODE_RVA);

    RoadHover hover = {};
    NetRoadLink freeEnd = {};
    CHECK(ResolveRoadLink(freeEnd, "free", hover)); // No road manager needed.
    roadManager = (__int64)roads;
    *(__int64*)(GetWorldThisPtr() + g_categories[NET_CATEGORY_PEDESTRIAN].managerOffset) = (__int64)paths;
    Node a = {0, {0, 1, 2}}, b = {0, {10, 1, 2}}, junction = {0, {5, 1, 2}}, twin = junction;
    NetPoint points[3] = {};
    __int64 edgeList[] = { (__int64)edges[0], 0 };
    __int64 nodeList[] = { (__int64)&junction, 0 };
    *(__int64**)(roads + MGR_SEGMENTS_BEGIN_OFFSET) = edgeList;
    *(__int64**)(roads + MGR_SEGMENTS_END_OFFSET) = edgeList + 2;
    *(__int64**)(roads + NET_NODES_OFFSET) = nodeList;
    *(__int64**)(roads + NET_NODES_OFFSET + 8) = nodeList + 2;
    for (auto& edge : edges) {
        *(__int64*)(edge + SEG_NODE0_OFFSET) = (__int64)&a;
        *(__int64*)(edge + SEG_NODE1_OFFSET) = (__int64)&b;
        *(NetPoint**)(edge + SEG_POINTS_BEGIN_OFFSET) = points;
        *(NetPoint**)(edge + SEG_POINTS_END_OFFSET) = points + 3;
    }

    NetRoadLink crossing;
    ReadLink(edgeList[0], 2, nodeList[0], crossing);
    CHECK(crossing.hasEdge && crossing.hasNode && crossing.edgePoints == 3);
    CHECK(ResolveRoadLink(crossing, "start", hover));
    SetRoadHover(hover);
    CHECK(hoverEdge == edgeList[0] && hoverPoint == 2 && hoverNode == nodeList[0]);
    CHECK(ResolveRoadLink(freeEnd, "end", hover));
    SetRoadHover(hover);
    CHECK(!hoverEdge && !hoverPoint && !hoverNode);

    NetRoadLink edgeOnly = crossing, nodeOnly = crossing;
    edgeOnly.hasNode = nodeOnly.hasEdge = 0;
    CHECK(ResolveRoadLink(edgeOnly, "start", hover) && hover.edge && !hover.node);
    CHECK(ResolveRoadLink(nodeOnly, "end", hover) && !hover.edge && hover.node);
    NetRoadLink bad = crossing;
    bad.pointIndex = -1;
    CHECK(!ResolveRoadLink(bad, "start", hover));
    bad.pointIndex = bad.edgePoints;
    CHECK(!ResolveRoadLink(bad, "start", hover));

    // Split road, lost junction, and a second match in either list order.
    *(NetPoint**)(edges[0] + SEG_POINTS_END_OFFSET) = points + 2;
    CHECK(!ResolveRoadLink(crossing, "start", hover));
    *(NetPoint**)(edges[0] + SEG_POINTS_END_OFFSET) = points + 3;
    nodeList[0] = 0;
    CHECK(!ResolveRoadLink(crossing, "end", hover));
    for (int i = 0; i < 2; ++i) {
        nodeList[i] = (__int64)&junction;
        nodeList[1-i] = (__int64)&twin;
        CHECK(!ResolveRoadLink(crossing, "end", hover));
        nodeList[1-i] = 0;
        edgeList[i] = (__int64)edges[0];
        edgeList[1-i] = (__int64)edges[1];
        CHECK(!ResolveRoadLink(crossing, "start", hover));
        edgeList[1-i] = 0;
    }
    CHECK(ResolveRoadLink(crossing, "start", hover));

    // Even a valid start must leave the local preview alone if another
    // command just removed the end's junction.
    NetSegment seg = {};
    seg.category = NET_CATEGORY_PEDESTRIAN;
    seg.startLink = edgeOnly;
    seg.endLink = crossing;
    nodeList[1] = 0;
    hoverEdge = 123;
    hoverPoint = 456;
    hoverNode = 789;
    bool accepted = true;
    CHECK(!ApplySegmentImplInner(seg, &accepted) && !accepted);
    CHECK(hoverEdge == 123 && hoverPoint == 456 && hoverNode == 789);
    roadManager = 0;
    CHECK(!ResolveRoadLink(edgeOnly, "start", hover));
    CHECK(!ResolveRoadLink(nodeOnly, "end", hover));
    puts("Footpath road links passed");
    return 0;
}

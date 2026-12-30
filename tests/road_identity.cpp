// SPDX-License-Identifier: GPL-3.0-only
// From the repo root in a VS developer prompt:
// cl /nologo /std:c++20 /W4 /EHsc tests\road_identity.cpp && road_identity.exe
#include "../world/road_identity.h"
#include <stdio.h>

static int failures;
static void Check(bool ok, const char* what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

struct Point { float pos[3]; };
struct Piece { int segPointCount, rangeStart, rangeEnd; };

int main()
{
    using namespace RoadIdentity;
    const float a[] = { 0, 25, 0 }, b[] = { 20, 25, 0 };
    const float drift[] = { 20, 25.0001f, 0 }, bridge[] = { 20, 29, 0 };
    const Point path[] = { {{4, 25, 3}}, {{10, 25, 0}}, {{16, 25, -3}} };
    Point here[] = { path[0], path[1], path[2] };
    Check(SamePath(Forward, path, 3, here, 3), "exact duplicate");
    here[0].pos[2] = 1;
    Check(!SamePath(Forward, path, 3, here, 3), "different bend, same middle");
    here[0] = path[0];
    here[1].pos[1] = 28;
    Check(!SamePath(Forward, path, 3, here, 3), "overpass, same XZ");
    const Point back[] = { path[2], path[1], path[0] };
    Check(SamePath(Reverse, path, 3, back, 3), "reversed route");
    Check(!SamePath(Forward, path, 3, back, 3), "wrong orientation");
    Check(!SamePath(Forward, path, 2, here, 3), "different point counts");
    Check(SamePath(Forward, path, 0, here, 0), "span without interior points");
    Check(!SamePath(None, path, 0, here, 0), "different ends without interior points");
    Check(SamePath(Both, path, 3, back, 3), "loop in reverse");

    Check(Order(a, b, a, drift) == Forward, "height drift on cancel");
    Check(Order(a, b, drift, a) == Reverse, "reversed ends with height drift");
    Check(Order(a, b, a, bridge) == None, "different heights at one end");
    for (int first = 0; first < 2; ++first) {
        Match m = {};
        const float* ends[] = { drift, bridge };
        bool ok = true;
        for (int j = 0; j < 2; ++j) {
            int i = first ^ j;
            if (!m.Add(i + 1, Order(a, b, ends[i], a))) ok = false;
        }
        Check(ok && m.edge == 1 && m.reversed, "unique road, either list order");
        Check(!m.Add(3, Order(a, b, a, b)), "ambiguous road, even with one exact match");
    }
    Match loop = {};
    Check(!loop.Add(1, Order(a, a, a, a)), "loop direction unknown for upgrade");

    // The sender's first road is second here. Its check still has to match
    // exactly once, even when the old index is now outside the list.
    const unsigned checks[] = { 0, 37, 53, 37 };
    auto edgeCheck = [&](int id) { return checks[id]; };
    const int sender[] = { 1, 2 }, local[] = { 2, 1 }, ambiguous[] = { 1, 3 };
    Check(FindChecked(sender, sender + 2, 37, edgeCheck) == 1, "sender's road");
    Check(FindChecked(local, local + 2, 37, edgeCheck) == 1, "same demolition after reordering");
    Check(FindChecked(local, local + 1, 53, edgeCheck) == 2, "old index past end of list");
    Check(!FindChecked(local, local + 1, 37, edgeCheck), "stale check cannot select the replacement");
    Check(!FindChecked(ambiguous, ambiguous + 2, 37, edgeCheck), "two roads with the same check");
    Check(!FindChecked(local, local + 2, 0, edgeCheck), "missing check");

    Piece pieces[] = { { 3, -1, 3 }, { 4, -1, 4 }, { 5, -1, 5 } };
    int targets[] = { 1, 0, 3 };
    int changes = 0;
    auto find = [&](int i) { return targets[i]; };
    auto change = [&](int) { ++changes; return true; };
    Check(ApplyBatch(pieces, 3, find, change) == 0 && changes == 0, "missing second road prevents first removal");
    targets[1] = 1;
    Check(ApplyBatch(pieces, 3, find, change) == 0 && changes == 0, "same road twice");
    targets[1] = 2;
    Check(ApplyBatch(pieces, 4, find, change) == 0 && changes == 0, "overlong batch");
    pieces[2].rangeEnd = 6;
    Check(ApplyBatch(pieces, 3, find, change) == 0 && changes == 0, "bad final range");
    pieces[2].rangeEnd = 5;
    Check(ApplyBatch(pieces, 3, find, change) == 3 && changes == 3, "all three roads");
    changes = 0;
    auto interrupted = [&](int i) { ++changes; return i != 1; };
    Check(ApplyBatch(pieces, 3, find, interrupted) == 1 && changes == 2, "stop and report a partial removal");
    if (!failures) puts("Road identity tests passed.");
    return failures ? 1 : 0;
}

// SPDX-License-Identifier: GPL-3.0-only
// What the network commands can identify without consulting the local camera.
#pragma once

#include <math.h>
#include <stddef.h>

namespace RoadIdentity {

// A committed position can differ in the last bits (a height off by 0.0001 m).
// The tool's much wider snapping distance would also match a neighbouring road.
inline bool SamePoint(const float* a, const float* b)
{
    return fabsf(a[0] - b[0]) < 0.001f && fabsf(a[1] - b[1]) < 0.001f && fabsf(a[2] - b[2]) < 0.001f;
}

enum Orientation { None = 0, Forward = 1, Reverse = 2, Both = 3 };

inline int Order(const float* a, const float* b, const float* hereA, const float* hereB)
{
    int order = 0;
    if (SamePoint(a, hereA) && SamePoint(b, hereB)) order |= Forward;
    if (SamePoint(a, hereB) && SamePoint(b, hereA)) order |= Reverse;
    return order;
}

// A new segment carries the whole route. The extra words on a point describe
// the direction and running length, so only compare positions.
template<class Point>
bool SamePath(int order, const Point* want, int count, const Point* here, int hereCount)
{
    if (count != hereCount || count < 0 || (count && (!want || !here))) return false;
    for (int i = 0; i < count && order; ++i) {
        if ((order & Forward) && !SamePoint(want[i].pos, here[i].pos)) order &= ~Forward;
        if ((order & Reverse) && !SamePoint(want[i].pos, here[count - 1 - i].pos)) order &= ~Reverse;
    }
    return order != None;
}

// Upgrade and cancel commands do not carry the route. A second match makes
// the command ambiguous even if the first was at the sender's index.
struct Match {
    unsigned long long edge;
    bool reversed;

    bool Add(unsigned long long candidate, int order)
    {
        if (!order) return true;
        if (edge || order == Both) return false;
        edge = candidate;
        reversed = order == Reverse;
        return true;
    }
};

// A demolition carries a check of the two nodes and the point count.
// Another command may have moved the edge since the click.
template<class Edge, class Check>
Edge FindChecked(const Edge* begin, const Edge* end, unsigned expected, Check check)
{
    if (!expected || !begin || !end) return 0;
    Edge found = 0;
    for (const Edge* it = begin; it < end; ++it) {
        if (!*it || check(*it) != expected) continue;
        if (found) return 0;
        found = *it;
    }
    return found;
}

// Resolve the whole message before the first commit. A commit can rebuild
// the network, so the individual tools look up their segments again.
template<class Piece, size_t N, class Find, class Apply>
int ApplyBatch(const Piece (&pieces)[N], int count, Find find, Apply apply)
{
    if (count <= 0 || (size_t)count > N) return 0;
    unsigned long long targets[N];
    for (int i = 0; i < count; ++i) {
        const Piece& p = pieces[i];
        if (p.segPointCount < 0 || p.rangeStart < -1 || p.rangeEnd > p.segPointCount || p.rangeStart >= p.rangeEnd)
            return 0;
        targets[i] = find(i);
        if (!targets[i]) return 0;
        for (int j = 0; j < i; ++j)
            if (targets[i] == targets[j]) return 0;
    }
    int done = 0;
    while (done < count && apply(done)) ++done;
    return done;
}

} // namespace RoadIdentity

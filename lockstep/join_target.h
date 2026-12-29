// SPDX-License-Identifier: GPL-3.0-only
// The node picked with join_hub_all, resolved again at the tick boundary.
#pragma once

struct JoinTarget {
    int index = -1;
    float distanceSq = 1.0e30f;
    const char* refusal = nullptr;
};

// Previews can change the list order. Even an exact match at the sender's
// index needs the same check for a second node as a match off by 0.0001 m.
template<class Position, class TwoEdges>
JoinTarget FindJoinTarget(const float point[3], unsigned count, Position position, TwoEdges twoEdges)
{
    const float sameNode = 0.01f, otherNode = 0.5f;
    JoinTarget result;
    float second = 1.0e30f;
    int closest = -1;
    for (unsigned i = 0; i < count; ++i) {
        const float* p = position(i);
        if (!p) continue;
        float dx = p[0] - point[0], dy = p[1] - point[1], dz = p[2] - point[2];
        float d = dx * dx + dy * dy + dz * dz;
        if (d < result.distanceSq) {
            second = result.distanceSq;
            result.distanceSq = d;
            closest = (int)i;
        } else if (d < second) {
            second = d;
        }
    }
    if (closest < 0 || result.distanceSq > sameNode * sameNode) return result;
    if (second <= otherNode * otherNode) result.refusal = "two nodes are near that position here";
    else if (!twoEdges(closest)) result.refusal = "the node no longer has two edges here";
    else result.index = closest;
    return result;
}

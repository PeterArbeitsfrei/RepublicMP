// SPDX-License-Identifier: GPL-3.0-only
// From the repo root in a VS developer prompt:
// cl /nologo /std:c++20 /EHsc /W4 tests\merge_tools.cpp && merge_tools.exe
#include "../lockstep/join_target.h"
#include <stdio.h>

struct Node {
    float pos[3];
    unsigned edges;
};

static int failures;

static void Check(bool ok, const char* what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

int main()
{
    const float click[3] = { 12, 20, 2 };
    Node a = { { 12, 20, 2 }, 2 }, b = { { 12, 20, 2 }, 2 }, c = { { 24, 20, 2 }, 2 };
    Node* nodes[] = { &a, &b, &c };
    auto pick = [&]() -> Node* {
        JoinTarget target = FindJoinTarget(click, 3,
            [&](unsigned i) { return nodes[i] ? nodes[i]->pos : nullptr; },
            [&](unsigned i) { return nodes[i]->edges == 2; });
        return target.index < 0 ? nullptr : nodes[target.index];
    };

    Check(!pick(), "two identical positions, one at the sender's index");
    nodes[0] = &c;
    nodes[2] = &a;
    Check(!pick(), "two identical positions after a reorder");
    b.pos[0] = 12.4f;
    Check(!pick(), "nearby second node with an exact first match");
    a.pos[1] = 20.0001f;
    Check(!pick(), "same nearby node with a small height difference");
    nodes[1] = nullptr;
    Check(pick() == &a, "unique node after a reorder and a small height difference");
    a.pos[1] = 20.02f;
    Check(!pick(), "no node at the click");
    a.pos[1] = 20;
    Check(pick() == &a, "unique exact node");
    a.edges = 3;
    Check(!pick(), "another player added a branch");
    a.edges = 1;
    Check(!pick(), "another player removed one of the edges");
    if (!failures) puts("Join target tests passed.");
    return failures ? 1 : 0;
}

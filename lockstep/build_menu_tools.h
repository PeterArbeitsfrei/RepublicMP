// SPDX-License-Identifier: GPL-3.0-only
// Identity of a brush or hover tool in the local build menu. Both callers
// guard access to the game's arrays while capturing and replaying.
#pragma once
#include "host.h"

namespace BuildMenuTools {
using Address = unsigned __int64;
constexpr unsigned rowsOffset = 0xD280, stride = 0x2D0;

inline bool Bounds(const BYTE* world, Address& begin, Address& end)
{
    begin = *(const Address*)(world + rowsOffset);
    end = *(const Address*)(world + rowsOffset + 8);
    return begin && end > begin && (end - begin) % stride == 0 &&
           (end - begin) / stride <= 100000; // as in Workshop_Content
}

template<size_t N>
inline int Capture(const BYTE* world, Address selected, char (&name)[N])
{
    Address begin, end;
    if (!Bounds(world, begin, end) || selected < begin || selected >= end || (selected - begin) % stride) return -1;
    size_t n = strnlen((const char*)selected, N);
    if (!n || n == N) return -1; // A truncated prefix could name a different tool.
    memset(name, 0, N);
    memcpy(name, (const void*)selected, n);
    return (int)((selected - begin) / stride);
}

template<size_t N>
inline Address Resolve(const BYTE* world, int index, const char (&name)[N])
{
    Address begin, end;
    if (index < 0 || !name[0] || !Bounds(world, begin, end)) return 0;
    if ((Address)index < (end - begin) / stride) {
        Address row = begin + (Address)index * stride;
        if (!strncmp((const char*)row, name, N)) return row;
    }
    // Workshop and DLC differences can move a tool, even beyond the other
    // PC's row count. Only a unique, exact name can replace a failed index.
    Address found = 0;
    for (Address row = begin; row < end; row += stride) {
        if (strncmp((const char*)row, name, N)) continue;
        if (found) return 0;
        found = row;
    }
    return found;
}
} // namespace BuildMenuTools

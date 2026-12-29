// SPDX-License-Identifier: GPL-3.0-only
// Candidate lists for the building and vehicle interface comparisons.
#pragma once
#include "world_refs.h"
#include <algorithm>
#include <vector>

namespace SwitchTargets {
enum class Kind { Buildings, Vehicles };
using CopyFn = bool (*)(void*, const void*, size_t);

// Keep the full snapshot on ordinary maps. Beyond that budget, only copy
// objects a window can edit, without trusting a window's object type or
// letting the local window order determine the order of commands.
inline bool Collect(BYTE* world, unsigned offset, Kind kind, CopyFn copy, std::vector<U64>& list)
{
    constexpr size_t fullLimit = 16384;
    constexpr size_t maxObjects = 1000000; // as in cargo_settings and source_slots
    constexpr unsigned windows = 0xCAC0, toolBuilding = 0xD298;
    constexpr unsigned objectAt = 0x240, kindAt = 0x248, parentAt = 0x5C8;
    constexpr unsigned picker = 0xD, vehicleWindow = 1;
    U64 v[2] = {};
    if (!copy(v, world + offset, sizeof(v)) || !v[0] || v[1] < v[0] ||
        (v[1] - v[0]) % 8 || (v[1] - v[0]) / 8 > maxObjects) return false;
    size_t n = (size_t)((v[1] - v[0]) / 8);
    if (n <= fullLimit) {
        list.resize(n);
        return !n || copy(list.data(), (const void*)v[0], n * 8);
    }

    std::vector<U64> shown;
    auto watch = [&](const void* field) {
        U64 object = 0;
        if (copy(&object, field, sizeof(object)) && object) shown.push_back(object);
    };
    if (kind == Kind::Buildings) watch(world + toolBuilding);
    U64 w[2] = {};
    if (copy(w, world + windows, sizeof(w)) && w[0] && w[1] >= w[0] &&
        (w[1] - w[0]) % 8 == 0 && (w[1] - w[0]) / 8 <= 4096) {
        for (U64 at = w[0]; at < w[1]; at += 8) {
            U64 win = 0;
            if (!copy(&win, (const void*)at, 8)) continue;
            // A picker can outlive its parent's entry in the open-window list.
            for (int depth = 0; win && depth < 2; ++depth) {
                unsigned type = 0;
                if (!copy(&type, (const void*)(win + kindAt), 4)) break;
                if (kind == Kind::Buildings || type == vehicleWindow) watch((const void*)(win + objectAt));
                if (depth || type != picker || !copy(&win, (const void*)(win + parentAt), 8)) break;
            }
        }
    }
    if (shown.empty()) return true;
    std::sort(shown.begin(), shown.end());
    U64 block[256];
    for (size_t first = 0; first < n; first += 256) {
        size_t count = n - first < 256 ? n - first : 256;
        if (!copy(block, (const void*)(v[0] + first * 8), count * 8)) return false;
        for (size_t i = 0; i < count; i++)
            if (block[i] && std::binary_search(shown.begin(), shown.end(), block[i])) list.push_back(block[i]);
    }
    return true;
}
} // namespace SwitchTargets

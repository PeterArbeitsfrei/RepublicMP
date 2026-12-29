// SPDX-License-Identifier: GPL-3.0-only
// A finished building has its own 3D lettering. The sign editor copies
// 36 UTF-16 units at +3de, terminates at +424 and appends the building
// to a world vector. The renderer consumes that vector even for a removal.
// Use the editor's own queue and vector<T*>::push_back, never the city's
// label cache or any of the sender's presentation state.
#pragma once
#include "host.h"

namespace BuildingSign {
constexpr unsigned at = 0x3DE;
constexpr unsigned chars = 36;
constexpr unsigned bytes = chars * sizeof(wchar_t);

using Push = void (*)(unsigned __int64, const unsigned __int64*);
struct Queue {
    unsigned offset;
    Push push;
};

static unsigned Read32(const BYTE* p)
{
    unsigned value;
    memcpy(&value, p, 4);
    return value;
}

// The queue and push addresses move between game builds. Only accept a
// unique editor sequence in the window code, including the field, length,
// terminator, world-relative destination, argument and checked push target.
// No code or import is changed. A mismatch leaves text sync available.
static Queue FindEditor(const BYTE* exe, size_t size)
{
    // Same vector operation checked by office_selection.cpp.
    static const BYTE push[] = { 0x48, 0x89, 0x5c, 0x24, 8, 0x57, 0x48, 0x83,
                                 0xec, 0x20, 0x48, 0x8b, 0x41, 8, 0x48, 0x8b };
    Queue result = {};
    const size_t end = size < 0x8B0000 ? size : 0x8B0000;
    for (size_t i = 0x700000; i + 57 <= end; ++i) {
        const BYTE* p = exe + i;
        // lea rcx,[building+3de]; save building on the stack; source in r8;
        // mov edx,36; call [copy]; lea rcx,[world+queue].
        if (p[0] != 0x48 || p[1] != 0x8d || p[2] != 0x8b || Read32(p + 3) != at ||
            Read32(p + 7) != 0x249c8948 || p[15] != 0x4c || p[16] != 0x8b || p[17] != 0xc5 ||
            p[18] != 0xba || Read32(p + 19) != chars || p[23] != 0xff || p[24] != 0x15 ||
            p[29] != 0x48 || p[30] != 0x8d || p[31] != 0x8e) continue;
        unsigned queue = Read32(p + 32);
        // word [building+424] = 0; lea rdx,[same stack slot]; call push.
        if (queue < 0x12000 || queue > 0x15000 || queue % 8 ||
            Read32(p + 36) != 0xb3894466 || Read32(p + 40) != at + bytes - 2 ||
            Read32(p + 44) != 0x24948d48 || Read32(p + 48) != Read32(p + 11) || p[52] != 0xe8) continue;
        long long target = (long long)i + 57 + (int)Read32(p + 53);
        if (target < 0x1000 || target + sizeof(push) > end ||
            memcmp(exe + target, push, sizeof(push)) != 0) continue;
        if (result.push) return {};
        result = {queue, (Push)(exe + target)};
    }
    return result;
}

static Queue Resolve(const BYTE* exe, size_t size)
{
    __try {
        return FindEditor(exe, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return {};
    }
}

static bool Request(const Queue& q, BYTE* world, unsigned __int64 building)
{
    if (!q.push) return false;
    __try {
        // The editor may already have queued it locally, as may another
        // command at this boundary. The renderer reads the final text.
        const auto* v = (const unsigned __int64*)(world + q.offset);
        if ((!v[0] && v[2]) || v[0] > v[1] || v[1] > v[2] ||
            (v[0] | v[1] | v[2]) % 8 || (v[2] - v[0]) / 8 > 1000000) return false;
        for (auto p = v[0]; p < v[1]; p += 8)
            if (*(const unsigned __int64*)p == building) return true;
        q.push((unsigned __int64)v, &building);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
} // namespace BuildingSign

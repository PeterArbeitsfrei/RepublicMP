// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "../lockstep/lockstep_net.h"

// The comparison that first failed owns the deadline. The monitor can miss
// both recovery and a new failure between polls, so never reuse a poll time.
struct ResyncTimer {
    ULONGLONG since = 0;
    const char* message;
    ULONGLONG remainingMs = 0;
    bool due = false;

    explicit ResyncTimer(int seconds)
    {
        // Take the report last. A recovery during the clock read cancels
        // this check, and a newer report can start after the sampled time.
        ULONGLONG now = GetTickCount64();
        message = LockstepNet_Desync(&since);
        if (!message[0] || seconds < 0) return;
        ULONGLONG elapsed = now >= since ? now - since : 0;
        ULONGLONG delay = (ULONGLONG)seconds * 1000;
        due = elapsed >= delay;
        remainingMs = due ? 1 : delay - elapsed; // zero in the UI means no countdown
    }

    bool ShouldResync(bool requested) const { return requested || due; }
};

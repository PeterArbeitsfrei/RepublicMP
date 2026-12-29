// SPDX-License-Identifier: GPL-3.0-only
// One attempt may open several scopes (a multi-piece upgrade or demolition).
// Once one opened, the engine may already have changed the world. Never
// replay a prefix twice. Keep the timer across attempts at the same command.
#pragma once

struct ConstructionReplay {
    enum Result { Done, Retry, Resync };
    static constexpr unsigned long long MaxWaitMs = 5000;

    void BeginAttempt() { opened = failed = false; }
    void Opened() { opened = true; }
    bool Fail() { failed = true; return false; }
    bool Failed() const { return failed; }

    Result Finish(unsigned long long now)
    {
        if (!failed) {
            waiting = false;
            return Done;
        }
        if (!waiting) {
            waiting = true;
            since = now;
        }
        return opened || now - since >= MaxWaitMs ? Resync : Retry;
    }

private:
    bool opened = false, failed = false, waiting = false;
    unsigned long long since = 0;
};

// WdRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>

namespace WdRule {
    constexpr std::int64_t kSilentMs = 2000;
    constexpr std::int64_t kDumpMs   = 5000;
    struct In {
        std::int64_t now{ 0 };
        std::int64_t hb{ 0 };
        std::int64_t pausedSeen{ 0 };
        std::int64_t drawn{ 0 };
        bool         drawnOn{ false };
    };
    struct Out {
        std::int64_t alive{ 0 };
        std::int64_t silent{ 0 };
        std::int64_t gameSilent{ 0 };
        bool         worldStill{ false };
    };
    inline Out Decide(const In& a)
    {
        Out o;
        const std::int64_t game = a.hb > a.pausedSeen ? a.hb : a.pausedSeen;
        o.gameSilent = a.now - game;
        o.alive      = game;
        if (a.drawnOn && a.drawn > o.alive) o.alive = a.drawn;
        o.silent     = a.now - o.alive;
        o.worldStill = a.drawnOn && o.gameSilent >= kSilentMs && o.silent < kSilentMs;
        return o;
    }
}

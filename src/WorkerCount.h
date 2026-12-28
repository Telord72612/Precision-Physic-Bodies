// WorkerCount.h - how many worker threads PPB uses
#pragma once

#include <string>

namespace WorkerCount {
    inline constexpr int kMost = 6, kUnread = 3, kCap = 32;
    struct Cpu {
        int cores{ 0 };
        int fast{ 0 };
        int kinds{ 0 };
    };
    constexpr int Counted(const Cpu& c) { return c.cores; }
    constexpr int Automatic(const Cpu& c)
    {
        const int n = Counted(c);
        if (n < 1) return kUnread;
        const int h = n / 2;
        return h < 1 ? 1 : (h > kMost ? kMost : h);
    }
    constexpr bool Asked(float a_key) { return a_key >= 0.5f; }
    constexpr int  Of(float a_key, const Cpu& c)
    {
        if (!Asked(a_key)) return Automatic(c);
        return a_key >= static_cast<float>(kCap) ? kCap : static_cast<int>(a_key + 0.5f);
    }

    inline std::string Why(float a_key, const Cpu& c)
    {
        const std::string n = std::to_string(Of(a_key, c));
        if (Asked(a_key)) return n + " (as asked: sbPrivThreads / iThreads)";
        if (Counted(c) < 1) return n + " (PPB chooses: the cores could not be counted)";
        return n + " (PPB chooses: half of the " + std::to_string(Counted(c)) + " physical cores, at most " + std::to_string(kMost) + ")";
    }
}
